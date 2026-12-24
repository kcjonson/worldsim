#include "NavFeed.h"

#include "NavOutlines.h"

#include "../NavInputBuilder.h"

#include <globe/Frame.h>
#include <globe/PathQuery.h>
#include <world/globe/GroundTestWorld.h>

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <string>
#include <tuple>
#include <vector>

using namespace geometry::globe;
using nav::globe::NavFeed;
using nav::globe::NavFeedBudget;
using nav::globe::Obstacle;
using world::HoldKind;
using world::globe::ChunkLoader;
using world::globe::ChunkName;
using world::globe::GroundChunks;

namespace {

	constexpr double	   kSight = 30.0; // a colonist's
	constexpr std::int64_t kRadiusMillimeters = 300;
	constexpr double	   kObstacleReach = 3.0;

	Obstacle postAt(const Planet& planet, const Place& place, double radius) {
		const Frame frame(planet, place);
		Obstacle out{.key = {.place = place, .kind = 1}, .outline = {.ring = {}, .blocked = true, .provenanceId = nav::kProvenancePlaced}};
		for (int i = 0; i < 8; ++i) {
			const double turn = i * std::numbers::pi / 4.0;
			out.outline.ring.push_back(frame.toPlace(glm::dvec2(std::cos(turn), std::sin(turn)) * radius));
		}
		return out;
	}

	// What a mesh holds that mustn't depend on how it grew: its fixed edges, with what is on each side.
	using FixedEdge = std::tuple<Place, Place, std::int64_t, bool, std::int64_t, bool>;
	std::vector<FixedEdge> fixedEdges(const PatchableMesh& mesh) {
		std::vector<FixedEdge> edges;
		const auto			   side = [&](std::int32_t triangle) {
			return triangle < 0
								   ? std::pair<std::int64_t, bool>{0, false}
								   : std::pair{mesh.triangles()[static_cast<std::size_t>(triangle)].faceBlocker, nav::globe::isInFord(mesh, triangle)};
		};
		for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(mesh.triangles().size()); ++triangle) {
			if (!mesh.triangleLive(triangle)) {
				continue;
			}
			const auto& at = mesh.triangles()[static_cast<std::size_t>(triangle)];
			for (std::size_t edge = 0; edge < 3; ++edge) {
				if (!mesh.edgeSources(triangle, static_cast<int>(edge)).empty()) {
					const auto [blocker, ford] = side(triangle);
					const auto [otherBlocker, otherFord] = side(at.neighbor[edge]);
					edges.emplace_back(
						mesh.vertices()[at.v[edge]], mesh.vertices()[at.v[(edge + 1) % 3]], blocker, ford, otherBlocker, otherFord
					);
				}
			}
		}
		std::ranges::sort(edges);
		return edges;
	}

	// A colonist and the ground made for him as he walks, on dry grass but for what water a test lays.
	struct Walk {
		Planet								planet;
		std::shared_ptr<const GroundChunks> chunks = std::make_shared<GroundChunks>(planet);
		worldgen::globe::PlanetBiomes		biomes{world::globe::test_support::makeUniform(planet, worldgen::Biome::TemperateGrassland)};
		std::vector<GroundPatch>			deep;
		std::vector<GroundPatch>			waded;
		std::vector<Obstacle>				placed;

		ChunkLoader loader{
			chunks,
			[this](ChunkName name) {
				return world::globe::makeChunkGround(
					{.chunks = *chunks, .planet = biomes, .water = deep, .name = name, .wadedWater = waded}
				);
			},
			4
		};
		NavFeed		  feed{{
				  .loader = loader,
				  .obstaclesNear =
				  [this](const Place& middle, double meters, std::vector<Obstacle>& out) {
					  std::ranges::copy_if(placed, std::back_inserter(out), [&](const Obstacle& each) {
						  return groundDistanceMeters(planet, middle, each.key.place) <= meters;
					  });
				  },
				  .isPlaced = [](ChunkName) { return true; },
				  .obstacleReachMeters = kObstacleReach,
		  }};
		PatchableMesh mesh{planet};

		MoverPosition								at;
		ChunkLoader::HoldId							hold;
		std::map<geometry::nav::RingId, NavOutline> inMesh;
		int											patches = 0;
		double										walked = 0.0;
		double										waitsSince = 0.0;
		int											stops = 0;

		Walk(const Planet& planet, const Place& start)
			: planet(planet),
			  at{.place = start},
			  hold(loader.hold(ask())) {}

		world::globe::GroundAsk ask() const {
			const auto range = static_cast<float>(feed.holdMeters(kSight));
			return {
				.kind = HoldKind::Mover,
				.outline = {at.place},
				.takeMeters = world::moverNearRange(range),
				.keepMeters = world::moverFarRange(range)
			};
		}

		void settle() {
			loader.move(hold, ask());
			loader.finish();
			tick();
			while (feed.hasWork()) {
				tick();
			}
		}

		PatchEdits tick(const NavFeedBudget& budget = {}) {
			loader.move(hold, ask());
			// The workers are given 10 s of a colonist's walk for whatever is in hand, and no more.
			if (walked - waitsSince >= 20.0) {
				waitsSince = walked;
				loader.finish();
			}
			loader.update();
			feed.move(1, at.place, kSight);
			return patch(budget);
		}

		PatchEdits patch(const NavFeedBudget& budget = {}) {
			PatchEdits		  edits = feed.gather(mesh, budget);
			const PatchReport report = mesh.applyPatch(edits);
			feed.landed(report);
			EXPECT_EQ(report.refused, 0);
			for (const auto ring : edits.removes) {
				EXPECT_EQ(inMesh.erase(ring), 1U);
			}
			for (std::size_t i = 0; i < edits.adds.size(); ++i) {
				inMesh.emplace(report.added[i], edits.adds[i]);
			}
			patches += edits.adds.empty() && edits.removes.empty() ? 0 : 1;
			return edits;
		}

		PathResult routeTo(const Place& goal) {
			mesh.refreshWidths();
			return pathThrough(mesh.view(), at.place, goal, kRadiusMillimeters);
		}

		// By the route there, a stride at a time.
		void walkTo(const Place& goal, double stride) {
			const PathResult route = routeTo(goal);
			ASSERT_TRUE(route.reachable) << walked << " m on";
			for (std::size_t corner = 1; corner < route.points.size(); ++corner) {
				for (double left = groundDistanceMeters(planet, at.place, route.points[corner]); left > 0.002;
					 left = groundDistanceMeters(planet, at.place, route.points[corner])) {
					const Place before = at.place;
					const auto	way = groundDirection(Frame(planet, before), route.points[corner]);
					const auto	next = moved(planet, at, way * std::min(left, stride));
					stops += feed.shareOfStep(1, before, next.place) < 1.0 ? 1 : 0;
					at = next;
					walked += groundDistanceMeters(planet, before, at.place);
					tick();
				}
			}
		}

		// One mesh of all that is in this one, put in at once and in another order.
		void expectSameAsWhole() const {
			PatchableMesh whole(planet);
			PatchEdits	  edits;
			for (auto each = inMesh.rbegin(); each != inMesh.rend(); ++each) {
				edits.adds.push_back(each->second);
			}
			whole.applyPatch(edits);
			EXPECT_EQ(mesh.validate(), "");
			EXPECT_EQ(fixedEdges(mesh), fixedEdges(whole));
		}
	};

	std::string nameOf(const ::testing::TestParamInfo<std::int64_t>& info) {
		return std::to_string(info.param / 1'000'000) + "km";
	}

	class NavFeedTests : public ::testing::TestWithParam<std::int64_t> {
	  protected:
		Planet planet{GetParam()};

		Place pole() const { return {0, 0, planet.radiusMillimeters()}; }

		// On a circle round the north pole, `meters` from it along the ground.
		Place onCircle(double meters, double turns) const {
			const double angle = meters * 1000.0 / static_cast<double>(planet.radiusMillimeters());
			return placeAtLatitudeLongitude(planet, 90.0 - angle * 180.0 / std::numbers::pi, 360.0 * turns);
		}
		double lapOf(double meters) const {
			const double radius = static_cast<double>(planet.radiusMillimeters()) / 1000.0;
			return 2.0 * std::numbers::pi * radius * std::sin(meters / radius);
		}

		// Round the pole that far from it, or a share of the way round, over longitude 180. A post stands at the pole and
		// others beside the way.
		void expectTrueLap(double meters, double share = 1.0) const {
			SCOPED_TRACE(meters);
			const double lap = share * lapOf(meters);
			const auto	 turnsAt = [share](double done) {
				  return 0.5 + (done - 0.5) * share;
			};
			Walk walk(planet, onCircle(meters, turnsAt(0.0)));
			walk.placed.push_back(postAt(planet, pole(), 1.0));
			const int legs = std::max(64, static_cast<int>(lap / 15.0));
			for (int leg = 0; leg < legs && meters >= 100.0; leg += 3) {
				walk.placed.push_back(postAt(planet, onCircle(meters + 4.0, turnsAt(static_cast<double>(leg) / legs)), 0.4));
			}
			walk.settle();
			for (int leg = 1; leg <= legs; ++leg) {
				ASSERT_NO_FATAL_FAILURE(
					walk.walkTo(onCircle(meters, turnsAt(static_cast<double>(leg) / legs)), meters < 100.0 ? 0.1 : 1.0)
				);
			}
			EXPECT_NEAR(walk.walked / lap, 1.0, 0.001);
			EXPECT_LT(groundDistanceMeters(planet, walk.at.place, onCircle(meters, turnsAt(1.0))), 0.01);
			EXPECT_EQ(walk.stops, 0);
			walk.expectSameAsWhole();
		}
	};

} // namespace

INSTANTIATE_TEST_SUITE_P(Planets, NavFeedTests, ::testing::Values(637'100'000, 6'371'000'000), nameOf);

TEST_P(NavFeedTests, ALapRoundThePoleIsAsLongAsItIs) {
	expectTrueLap(4.0);
	expectTrueLap(100.0);
	expectTrueLap(1500.0, 1.0 / 16.0);
}

// Over the top, where the way round the post at the pole adds under half a metre, and over longitude 180.
TEST_P(NavFeedTests, AStraightWalkIsAsLongAsItIs) {
	const Place									 beside = placeAtLatitudeLongitude(planet, 60.0, 180.0);
	const Frame									 there(planet, beside);
	const std::array<std::pair<Place, Place>, 2> walks = {
		{{onCircle(400.0, 0.1), onCircle(400.0, 0.6)}, {there.toPlace(glm::dvec2(-150.0, 40.0)), there.toPlace(glm::dvec2(150.0, -40.0))}}
	};
	for (const auto& [from, to] : walks) {
		Walk walk(planet, from);
		walk.placed.push_back(postAt(planet, pole(), 1.0));
		walk.settle();
		const double straight = groundDistanceMeters(planet, from, to);
		// As far ahead as he sees, each time from where he is.
		while (groundDistanceMeters(planet, walk.at.place, to) > 25.0) {
			const Frame here(planet, walk.at.place);
			// Never onto the pole.
			double ahead = 25.0;
			while (groundDistanceMeters(planet, here.toPlace(groundDirection(here, to) * ahead), pole()) < 2.0) {
				ahead += 1.0;
			}
			ASSERT_NO_FATAL_FAILURE(walk.walkTo(here.toPlace(groundDirection(here, to) * ahead), 1.0));
		}
		ASSERT_NO_FATAL_FAILURE(walk.walkTo(to, 1.0));
		EXPECT_NEAR(walk.walked / straight, 1.0, 0.001);
		EXPECT_EQ(walk.stops, 0);
		const PathResult back = walk.routeTo(from);
		ASSERT_TRUE(back.reachable);
		EXPECT_NEAR(back.cost / 1000.0 / straight, 1.0, 0.001);
		walk.expectSameAsWhole();
	}
}

// At a corner of a pole's chunks, so that the water goes on over a border.
TEST_P(NavFeedTests, WaterIsWalkedRoundAndAStreamIsWaded) {
	const GroundChunks chunks(planet);
	const auto		   row = chunks.mesh().row(chunks.firstRow(chunks.lastBand()));
	const Place		   corner =
		placeToward(planet, row.spot(chunks.westSide({.band = chunks.lastBand(), .number = 1}).nearestPoint(row.points())));
	const Frame frame(planet, corner);
	const Place from = frame.toPlace(glm::dvec2(3.0, 22.0));
	const Place to = frame.toPlace(glm::dvec2(3.0, -22.0));
	const auto	stream = [&](double width) {
		 return world::globe::test_support::makeRiver(
			 {.planet = planet, .middle = corner, .lengthMeters = 48.0, .widthMeters = width, .heading = 0.0}
		 );
	};
	const auto routeOver = [&](Walk& walk) {
		walk.settle();
		const PathResult route = walk.routeTo(to);
		EXPECT_TRUE(route.reachable);
		walk.expectSameAsWhole();
		return route.cost / 1000.0;
	};
	Walk deep(planet, from);
	deep.deep = stream(1.0);
	EXPECT_GT(routeOver(deep), 55.0);
	EXPECT_GE(deep.loader.heldCount(), 3U);

	Walk shallow(planet, from);
	shallow.waded = stream(1.0);
	EXPECT_NEAR(routeOver(shallow), 44.0, 0.01);
	bool isWaded = false;
	for (double along = -10.0; along <= 10.0; along += 0.25) {
		const std::int32_t triangle = shallow.mesh.locate(frame.toPlace(glm::dvec2(3.0, along)));
		ASSERT_GE(triangle, 0);
		isWaded = isWaded || nav::globe::isInFord(shallow.mesh, triangle);
	}
	EXPECT_TRUE(isWaded);
	ASSERT_NO_FATAL_FAILURE(shallow.walkTo(to, 0.5));
}

TEST_P(NavFeedTests, GoingAwayAndComingBackChangesNothing) {
	const Place start = onCircle(500.0, 0.0);
	Walk		walk(planet, start);
	walk.deep = world::globe::test_support::makeRiver({.planet = planet, .middle = onCircle(515.0, 0.0), .lengthMeters = 200.0});
	walk.placed.push_back(postAt(planet, onCircle(490.0, 0.0), 0.5));
	walk.settle();
	const ChunkName name = walk.chunks->chunkAt(start);
	const auto		before = walk.loader.ground(name);
	const auto		edges = fixedEdges(walk.mesh);
	const auto		made = walk.loader.totalMade();

	walk.at = {.place = onCircle(5000.0, 0.0)};
	walk.settle();
	EXPECT_EQ(walk.loader.ground(name), nullptr);
	EXPECT_GT(fixedEdges(walk.mesh).size(), edges.size());

	walk.at = {.place = start};
	const int patches = walk.patches;
	walk.settle();
	EXPECT_GT(walk.loader.totalMade(), made);
	const auto after = walk.loader.ground(name);
	ASSERT_NE(after, nullptr);
	EXPECT_NE(after, before);
	EXPECT_EQ(after->amounts, before->amounts);
	EXPECT_EQ(after->edges, before->edges);
	EXPECT_EQ(after->water.shores, before->water.shores);
	EXPECT_EQ(walk.patches, patches);

	// The water taken out and put in again.
	const auto all = fixedEdges(walk.mesh);
	walk.feed.renewWater(name);
	EXPECT_FALSE(walk.patch().removes.empty());
	EXPECT_EQ(fixedEdges(walk.mesh), all);
	EXPECT_EQ(walk.mesh.validate(), "");
}

TEST_P(NavFeedTests, OnlyAMoverMakesMesh) {
	const Place start = onCircle(500.0, 0.0);
	Walk		walk(planet, start);
	walk.loader.release(walk.hold);
	const auto camera = walk.loader.hold({.kind = HoldKind::View, .outline = {start}, .takeMeters = 600.0, .keepMeters = 900.0});
	walk.loader.finish();
	walk.loader.update();
	EXPECT_TRUE(walk.patch(NavFeedBudget::unlimited()).adds.empty());
	// Nor does one whose chunks only the camera holds.
	walk.feed.move(1, start, kSight);
	EXPECT_TRUE(walk.patch(NavFeedBudget::unlimited()).adds.empty());
	EXPECT_EQ(walk.feed.shareOfStep(1, start, onCircle(501.0, 0.0)), 0.0);
	walk.loader.release(camera);

	// Once his own hold has them he needn't move for it to come.
	walk.loader.hold(walk.ask());
	walk.loader.finish();
	EXPECT_TRUE(walk.feed.hasWork());
	EXPECT_EQ(walk.patch().adds.size(), 1U);
	EXPECT_EQ(walk.feed.shareOfStep(1, start, onCircle(501.0, 0.0)), 1.0);
}

TEST_P(NavFeedTests, ATickTakesNoMoreThanItsBudget) {
	const Place start = onCircle(500.0, 0.0);
	const Frame frame(planet, start);
	Walk		walk(planet, start);
	walk.settle();
	for (int i = 0; i < 100; ++i) {
		walk.placed.push_back(postAt(planet, frame.toPlace(glm::dvec2(48.0 + 0.8 * (i % 10), i / 10 - 5.0)), 0.2));
	}
	// Far enough for new ground, and not so far that he can't wait for it.
	walk.at = {.place = frame.toPlace(glm::dvec2(9.0, 0.0))};
	std::size_t total = 0;
	int			ticks = 0;
	do {
		const PatchEdits edits = walk.tick();
		const auto		 posts = static_cast<std::size_t>(std::ranges::count(edits.adds, true, &NavOutline::blocked));
		EXPECT_LE(posts, 32U);
		EXPECT_EQ(edits.adds.size() > posts, posts + total == 100U);
		total += posts;
		++ticks;
	} while (walk.feed.hasWork());
	EXPECT_EQ(total, 100U);
	EXPECT_EQ(ticks, 4);

	// They go as they came, and one that moves leaves its old place in the same patch.
	const auto moved = postAt(planet, frame.toPlace(glm::dvec2(5.0, 5.0)), 0.3);
	walk.feed.take(walk.placed.back().key);
	Obstacle turned = walk.placed.front();
	turned.outline.ring = postAt(planet, turned.key.place, 0.5).outline.ring;
	walk.feed.put(turned);
	walk.feed.put(moved);
	const PatchEdits edits = walk.patch();
	EXPECT_EQ(edits.removes.size(), 2U);
	EXPECT_EQ(edits.adds.size(), 2U);
	EXPECT_TRUE(walk.feed.isIn(moved.key));
	EXPECT_FALSE(walk.feed.isIn(walk.placed.back().key));
	walk.expectSameAsWhole();
}
