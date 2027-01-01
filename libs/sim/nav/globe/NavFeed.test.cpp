#include "NavFeed.h"

#include "NavOutlines.h"

#include "../NavInputBuilder.h"

#include <globe/Frame.h>
#include <globe/PathQuery.h>
#include <world/globe/ChunksNear.h>
#include <world/globe/GroundTestWorld.h>

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace geometry::globe;
using nav::globe::NavFeed;
using nav::globe::NavFeedBudget;
using nav::globe::Obstacle;
using nav::globe::ObstacleKey;
using world::HoldKind;
using world::globe::ChunkGround;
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

	// A wall 0.2 m thick, east and west.
	NavOutline wallAt(const Frame& frame, const glm::dvec2& west, double length, std::int64_t segment) {
		NavOutline wall{.ring = {}, .blocked = true, .provenanceId = segment};
		for (const glm::dvec2 corner : {glm::dvec2(0.0), glm::dvec2(length, 0.0), glm::dvec2(length, 0.2), glm::dvec2(0.0, 0.2)}) {
			wall.ring.push_back(frame.toPlace(west + corner));
		}
		return wall;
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
		std::set<ChunkName>					unplaced;
		std::map<ChunkName, ChunkGround>	known; // made beforehand
		int									outlinesMade = 0;

		ChunkLoader loader{
			chunks,
			[this](ChunkName name) {
				if (const auto found = known.find(name); found != known.end()) {
					return found->second;
				}
				// Only its water matters to nav.
				if (deep.empty() && waded.empty()) {
					const world::globe::MeshWindow points = chunks->window(name);
					return ChunkGround{.name = name, .points = points, .amounts = {}, .biomes = {points, points, {world::Biome::Ocean}}};
				}
				return world::globe::makeChunkGround({.chunks = *chunks, .planet = biomes, .water = deep, .name = name, .wadedWater = waded}
				);
			},
			4
		};
		NavFeed		  feed{{
				  .loader = loader,
				  .obstaclesNear =
				  [this](const Place& middle, double meters, std::vector<ObstacleKey>& out) {
					  for (const Obstacle& each : placed) {
						  if (groundDistanceMeters(planet, middle, each.key.place) <= meters) {
							  out.push_back(each.key);
						  }
					  }
				  },
				  .outlineOf =
				  [this](const ObstacleKey& key) {
					  ++outlinesMade;
					  return std::ranges::find(placed, key, &Obstacle::key)->outline;
				  },
				  .isPlaced = [this](ChunkName name) { return !unplaced.contains(name); },
				  .obstacleReachMeters = [] { return kObstacleReach; },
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
			PatchEdits edits = feed.gather(mesh, budget);
			land(edits);
			return edits;
		}

		void land(const PatchEdits& edits) {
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

	struct RoundPole {
		Planet planet;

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

		// Round the pole that far from it. A post stands at the pole and others beside the way.
		void expectTrueLap(double meters) const {
			SCOPED_TRACE(meters);
			constexpr int kLegs = 64;
			Walk		  walk(planet, onCircle(meters, 0.0));
			walk.placed.push_back(postAt(planet, pole(), 1.0));
			for (int leg = 0; leg < kLegs && meters >= 100.0; leg += 3) {
				walk.placed.push_back(postAt(planet, onCircle(meters + 4.0, static_cast<double>(leg) / kLegs), 0.4));
			}
			walk.settle();
			for (int leg = 1; leg <= kLegs; ++leg) {
				ASSERT_NO_FATAL_FAILURE(walk.walkTo(onCircle(meters, static_cast<double>(leg) / kLegs), meters < 100.0 ? 0.1 : 2.0));
			}
			EXPECT_NEAR(walk.walked / lapOf(meters), 1.0, 0.001);
			EXPECT_LT(groundDistanceMeters(planet, walk.at.place, onCircle(meters, 0.0)), 0.01);
			EXPECT_EQ(walk.stops, 0);
			walk.expectSameAsWhole();
		}
	};

	class NavFeedTests : public ::testing::TestWithParam<std::int64_t>, public RoundPole {
	  protected:
		NavFeedTests()
			: RoundPole{Planet(GetParam())} {}
	};

	// What is the same on any planet.
	class NavFeedRuleTests : public ::testing::Test, public RoundPole {
	  protected:
		Place start = onCircle(500.0, 0.0);
		Frame frame{planet, start};
		Walk  walk{planet, start};

		NavFeedRuleTests()
			: RoundPole{Planet(637'100'000)} {}

		Place spot(double east, double south = 0.0) const { return frame.toPlace(glm::dvec2(east, south)); }

		// Stands him there with the chunks he needs.
		void stand(const Place& place) {
			walk.at = {.place = place};
			walk.loader.move(walk.hold, walk.ask());
			walk.loader.finish();
			walk.loader.update();
			walk.feed.move(1, place, kSight);
		}

		static std::size_t groundsIn(const PatchEdits& edits) {
			return static_cast<std::size_t>(std::ranges::count(edits.adds, false, &NavOutline::blocked));
		}
	};

} // namespace

INSTANTIATE_TEST_SUITE_P(Planets, NavFeedTests, ::testing::Values(637'100'000, 6'371'000'000), nameOf);

TEST_F(NavFeedRuleTests, ALapRoundThePoleIsAsLongAsItIs) {
	expectTrueLap(4.0);
	expectTrueLap(100.0);
}

// Over the top, where the way round the post at the pole adds under half a metre, and over longitude 180.
TEST_P(NavFeedTests, AStraightWalkIsAsLongAsItIs) {
	const Place beside = placeAtLatitudeLongitude(planet, 60.0, 180.0);
	const Frame there(planet, beside);
	struct Way {
		Place  from;
		Place  to;
		double longerMeters;
	};
	const std::array<Way, 2> ways = {
		{{.from = onCircle(120.0, 0.1), .to = onCircle(120.0, 0.6), .longerMeters = 0.5},
		 {.from = there.toPlace(glm::dvec2(-60.0, 20.0)), .to = there.toPlace(glm::dvec2(60.0, -20.0)), .longerMeters = 0.05}}
	};
	for (const auto& [from, to, longerMeters] : ways) {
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
		EXPECT_NEAR(walk.walked, straight, longerMeters);
		EXPECT_EQ(walk.stops, 0);
		const PathResult back = walk.routeTo(from);
		ASSERT_TRUE(back.reachable);
		EXPECT_NEAR(back.cost / 1000.0, straight, longerMeters);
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

TEST_F(NavFeedRuleTests, GoingAwayAndComingBackChangesNothing) {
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

	// Of a chunk that is gone, it waits until that is made again.
	walk.known.emplace(name, *after);
	walk.deep.clear();
	stand(onCircle(5000.0, 0.0));
	walk.settle();
	walk.feed.renewWater(name);
	EXPECT_FALSE(walk.feed.hasWork());
	stand(start);
	EXPECT_TRUE(walk.feed.hasWork());
	EXPECT_FALSE(walk.patch().removes.empty());
	EXPECT_EQ(fixedEdges(walk.mesh), all);
}

TEST_F(NavFeedRuleTests, OnlyAMoverMakesMesh) {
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

TEST_F(NavFeedRuleTests, ATickTakesNoMoreThanItsBudget) {
	walk.settle();
	constexpr std::size_t kPosts = 250;
	constexpr std::size_t kMost = NavFeedBudget{}.obstacles;
	static_assert(kPosts > 3 * kMost && kPosts < 4 * kMost);
	for (int i = 0; i < static_cast<int>(kPosts); ++i) {
		walk.placed.push_back(postAt(planet, spot(48.0 + 0.5 * (i % 15), (0.6 * (i / 15)) - 4.8), 0.2));
	}
	// Far enough for new ground, and not so far that he can't wait for it.
	walk.at = {.place = spot(9.0)};
	std::size_t total = 0;
	int			ticks = 0;
	do {
		const PatchEdits edits = walk.tick();
		const auto		 posts = static_cast<std::size_t>(std::ranges::count(edits.adds, true, &NavOutline::blocked));
		EXPECT_LE(posts, kMost);
		EXPECT_EQ(edits.adds.size() > posts, posts + total == kPosts);
		total += posts;
		++ticks;
	} while (walk.feed.hasWork());
	EXPECT_EQ(total, kPosts);
	EXPECT_EQ(ticks, 4);
	EXPECT_EQ(walk.outlinesMade, static_cast<int>(kPosts) + 3); // one that didn't fit in each of three ticks

	// They go as they came, and one that moves leaves its old place in the same patch.
	const auto moved = postAt(planet, spot(5.0, 5.0), 0.3);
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

// He sees 30 m of the 46 m that are meshed round where he stood, which leaves him 16.
TEST_F(NavFeedRuleTests, AStepEndsWhereHeWouldSeePastTheMesh) {
	walk.settle();
	const auto share = [&](double from, double to) {
		return walk.feed.shareOfStep(1, spot(from), spot(to));
	};
	EXPECT_NEAR(share(0.0, 32.0), 0.5, 0.001);
	EXPECT_NEAR(share(8.0, 24.0), 0.5, 0.001);
	EXPECT_EQ(share(20.0, 21.0), 0.0);
	EXPECT_EQ(share(21.0, 20.0), 1.0);
}

TEST_F(NavFeedRuleTests, WhatAMoverCantWaitForGoesFirst) {
	walk.settle();
	for (int i = 0; i < 40; ++i) {
		walk.placed.push_back(postAt(planet, spot(54.0, 0.5 * i - 10.0), 0.2));
	}
	const NavFeedBudget none{.grounds = 0, .obstacles = 1, .removals = 0};
	stand(spot(5.0));
	EXPECT_TRUE(walk.patch(none).adds.empty());
	stand(spot(13.0));
	EXPECT_EQ(walk.patch(none).adds.size(), 41U);
	EXPECT_EQ(walk.feed.shareOfStep(1, spot(13.0), spot(28.0)), 1.0);
	// The one before it comes after it, and he isn't sent back to that.
	walk.patch();
	EXPECT_FALSE(walk.feed.hasWork());
	EXPECT_EQ(walk.feed.shareOfStep(1, spot(13.0), spot(28.0)), 1.0);
}

// A wall 40 m long with a gap of 1 m in its middle that a door fills.
TEST_F(NavFeedRuleTests, WallsGoInAtOnceAndStayWhoeverHasThem) {
	walk.settle();
	const auto		 bare = fixedEdges(walk.mesh);
	const NavOutline west = wallAt(frame, {-20.0, 5.0}, 19.5, 11);
	const NavOutline east = wallAt(frame, {0.5, 5.0}, 19.5, 12);
	NavOutline		 doorway = wallAt(frame, {-0.5, 5.0}, 1.0, 11);
	doorway.openingId = 7;
	const DoorPortal	door{.openingId = 7, .a = spot(-0.5, 5.1), .b = spot(0.5, 5.1), .clearWidthMm = 900};
	const std::array	straight{spot(0.0), spot(0.0, 10.0)};
	const std::array	beside{spot(0.0), spot(10.0, 4.0)};
	const NavFeedBudget none{.grounds = 0, .obstacles = 0, .removals = 0};
	EXPECT_FALSE(walk.feed.hasWork());

	std::uint64_t generation = walk.feed.generation();
	const auto	  isNewGeneration = [&] {
		   return std::exchange(generation, walk.feed.generation()) != generation;
	};
	walk.feed.takeLandedBoxes();
	walk.feed.putStructure(1, {.walls = {west, east}, .doors = {}});
	EXPECT_TRUE(walk.feed.hasWork());
	EXPECT_EQ(walk.patch(none).adds.size(), 2U);
	EXPECT_TRUE(isNewGeneration());
	EXPECT_TRUE(walk.feed.staysOpen(straight, 0.3));
	EXPECT_FALSE(walk.feed.staysOpen(straight, 0.6));
	EXPECT_TRUE(walk.feed.staysOpen(beside, 0.3));
	EXPECT_FALSE(walk.feed.staysOpen(beside, 1.1));
	const std::vector<SpaceBox> boxes = walk.feed.takeLandedBoxes();
	EXPECT_TRUE(std::ranges::any_of(boxes, [&](const SpaceBox& box) { return box.meets(boxRound(planet, west.ring)); }));
	EXPECT_TRUE(walk.feed.takeLandedBoxes().empty());
	EXPECT_NEAR(walk.routeTo(straight[1]).cost, 10'000.0, 2.0);

	// The doorway is closed until there is a door.
	NavOutline shut = doorway;
	shut.openingId = geometry::nav::kNoOpening;
	walk.feed.putStructure(1, {.walls = {west, east, shut}, .doors = {}});
	EXPECT_EQ(walk.patch(none).adds.size(), 1U);
	EXPECT_TRUE(isNewGeneration());
	EXPECT_FALSE(walk.feed.staysOpen(straight, 0.3));
	EXPECT_GT(walk.routeTo(straight[1]).cost, 40'000.0);
	walk.feed.putStructure(1, {.walls = {west, east, doorway}, .doors = {door}});
	const PatchEdits opened = walk.patch(none);
	EXPECT_EQ(opened.adds.size() + opened.removes.size() + opened.doorAdds.size(), 3U);
	EXPECT_TRUE(isNewGeneration());
	EXPECT_NEAR(walk.routeTo(straight[1]).cost, 10'000.0, 2.0);

	// Whoever went by it may not fit a narrower one.
	DoorPortal narrow = door;
	narrow.clearWidthMm = 500;
	for (const DoorPortal& next : {narrow, door}) {
		walk.feed.putStructure(1, {.walls = {west, east, doorway}, .doors = {next}});
		const PatchEdits changed = walk.patch(none);
		EXPECT_TRUE(changed.adds.empty() && changed.removes.empty());
		EXPECT_EQ(changed.doorAdds.size() + changed.doorRemoves.size(), 2U);
		EXPECT_TRUE(isNewGeneration());
		EXPECT_FALSE(walk.feed.staysOpen(straight, 0.3));
		EXPECT_TRUE(walk.feed.staysOpen(beside, 0.3));
	}

	// It becomes two, which changes nothing, and then the one with the door goes.
	walk.feed.putStructure(1, {.walls = {east}, .doors = {}});
	walk.feed.putStructure(2, {.walls = {doorway, west}, .doors = {door}});
	const PatchEdits parted = walk.patch(none);
	EXPECT_TRUE(parted.adds.empty() && parted.removes.empty() && parted.doorAdds.empty() && parted.doorRemoves.empty());
	EXPECT_FALSE(isNewGeneration());
	walk.feed.takeStructure(2);
	const PatchEdits gone = walk.patch(none);
	EXPECT_EQ(gone.removes.size(), 2U);
	EXPECT_EQ(gone.doorRemoves.size(), 1U);
	EXPECT_TRUE(isNewGeneration());
	walk.feed.takeStructure(1);
	walk.patch(none);
	EXPECT_EQ(fixedEdges(walk.mesh), bare);
	EXPECT_FALSE(walk.feed.hasWork());

	// Of what stands about, only what comes onto ground can close a way.
	walk.feed.put(postAt(planet, spot(0.0, 5.0), 0.3));
	walk.patch();
	EXPECT_TRUE(isNewGeneration());
	EXPECT_FALSE(walk.feed.staysOpen(straight, 0.3));
	walk.feed.take(postAt(planet, spot(0.0, 5.0), 0.3).key);
	EXPECT_EQ(walk.patch().removes.size(), 1U);
	EXPECT_FALSE(isNewGeneration());
}

TEST_F(NavFeedRuleTests, HeldGroundWaitsUnlessNobodyCanWaitForIt) {
	const NavFeedBudget held{.holdGrounds = true};
	stand(start);
	EXPECT_FALSE(walk.feed.isServed(start));
	EXPECT_EQ(groundsIn(walk.patch(held)), 1U);
	EXPECT_TRUE(walk.feed.isServed(spot(kSight)));
	EXPECT_FALSE(walk.feed.isServed(spot(60.0)));
	stand(spot(5.0));
	EXPECT_TRUE(walk.patch(held).adds.empty());
	EXPECT_TRUE(walk.feed.hasWork());
	stand(spot(13.0));
	EXPECT_EQ(groundsIn(walk.patch(held)), 1U);

	// Whoever waits for ground that won't come is told.
	stand(spot(40.0));
	const std::uint64_t awaited = walk.feed.awaitedGroundEpoch();
	const std::uint64_t generation = walk.feed.generation();
	EXPECT_TRUE(walk.feed.isComing(spot(80.0)));
	walk.loader.move(walk.hold, {.kind = HoldKind::Mover, .outline = {onCircle(5000.0, 0.0)}, .takeMeters = 60.0, .keepMeters = 60.0});
	walk.loader.finish();
	walk.loader.update();
	walk.feed.move(1, onCircle(5000.0, 0.0), kSight);
	walk.feed.gather(walk.mesh, {.grounds = 0});
	EXPECT_EQ(walk.feed.generation(), generation);
	EXPECT_GT(walk.feed.awaitedGroundEpoch(), awaited);
}

TEST_F(NavFeedRuleTests, GroundLeftBehindIsGivenUp) {
	walk.settle();
	stand(spot(100.0));
	EXPECT_TRUE(walk.feed.isComing(spot(100.0)));
	stand(onCircle(5000.0, 0.0));
	EXPECT_EQ(groundsIn(walk.patch()), 1U);
	walk.at = {.place = spot(100.0)};
	walk.loader.hold(walk.ask()); // somebody else's
	walk.loader.finish();
	EXPECT_FALSE(walk.feed.isComing(spot(100.0)));
	EXPECT_TRUE(walk.patch().adds.empty());
}

TEST_F(NavFeedRuleTests, OneRemovedAndAddedAgainStartsAfresh) {
	walk.settle();
	stand(spot(5.0));
	const PatchEdits edits = walk.feed.gather(walk.mesh);
	ASSERT_EQ(groundsIn(edits), 1U);
	walk.feed.remove(1);
	const Place there = onCircle(5500.0, 0.0);
	stand(there);
	walk.land(edits);
	EXPECT_EQ(walk.feed.shareOfStep(1, there, onCircle(5499.0, 0.0)), 0.0);
	EXPECT_EQ(groundsIn(walk.patch()), 1U);
	EXPECT_EQ(walk.feed.shareOfStep(1, there, onCircle(5499.0, 0.0)), 1.0);
	EXPECT_EQ(walk.feed.shareOfStep(1, there, onCircle(5501.0, 0.0)), 1.0);
}

TEST_F(NavFeedRuleTests, GroundWaitsForAllThatStandsOnIt) {
	const auto chunksWithin = [&](const Place& place, double meters) {
		std::vector<ChunkName> out;
		for (const world::globe::ChunkNear& chunk : chunksNear(*walk.chunks, std::span(&place, 1), meters)) {
			out.push_back(chunk.name);
		}
		return out;
	};
	// Where the ground stops short of a chunk whose things could reach onto it.
	const double reach = nav::globe::reachOfGroundRound(kSight + NavFeed::kSightBufferMeters);
	double		 south = 0.0;
	while (chunksWithin(spot(0.0, south), reach).size() == chunksWithin(spot(0.0, south), reach + kObstacleReach).size()) {
		south += 1.0;
	}
	const Place place = spot(0.0, south);
	const auto	needed = chunksWithin(place, reach + kObstacleReach);
	const auto	under = chunksWithin(place, reach);
	const auto	beside = std::ranges::find_if(needed, [&](ChunkName name) { return std::ranges::find(under, name) == under.end(); });
	stand(place);
	for (const ChunkName name : {under.front(), *beside}) {
		walk.unplaced = {name};
		EXPECT_FALSE(walk.feed.hasWork());
		EXPECT_TRUE(walk.patch().adds.empty());
	}
	walk.unplaced.clear();
	EXPECT_EQ(groundsIn(walk.patch()), 1U);
}

TEST_F(NavFeedRuleTests, WhatReachesOntoGroundFromOutsideIsIn) {
	const double past = nav::globe::reachOfGroundRound(kSight + NavFeed::kSightBufferMeters) + 2.0;
	walk.placed = {postAt(planet, spot(past), 2.9), postAt(planet, spot(-past), 1.0)};
	walk.settle();
	EXPECT_TRUE(walk.feed.isIn(walk.placed[0].key));
	EXPECT_FALSE(walk.feed.isIn(walk.placed[1].key));
}

TEST_F(NavFeedRuleTests, ALandingIsGroundTheOnce) {
	walk.loader.release(walk.hold);
	walk.loader.hold({.kind = HoldKind::View, .outline = {start}, .takeMeters = 100.0, .keepMeters = 100.0});
	walk.loader.finish();
	walk.feed.land(start, 40.0);
	EXPECT_EQ(groundsIn(walk.patch({.grounds = 0, .obstacles = 0, .removals = 0})), 1U);
	EXPECT_GE(walk.mesh.locate(spot(39.0)), 0);
	EXPECT_FALSE(walk.feed.hasWork());
	EXPECT_TRUE(walk.patch().adds.empty());
}

// Movers come, go, and jump between a river at the pole and a spot 3 km off, things come and go, and patches are out for a
// while. All that is in the mesh at the end is what is there.
TEST_F(NavFeedRuleTests, WhateverHappensItIsTheMeshBuiltWhole) {
	struct Goer {
		NavFeed::MoverId	id = 0;
		Place				place{0, 0, 0};
		ChunkLoader::HoldId hold = 0;
	};
	const std::array<Place, 2> sites = {pole(), onCircle(3000.0, 0.3)};
	const auto				   river =
		world::globe::test_support::makeRiver({.planet = planet, .middle = onCircle(10.0, 0.1), .lengthMeters = 60.0, .widthMeters = 3.0});
	std::map<ChunkName, ChunkGround> wet;
	for (std::int32_t number = 0; number < walk.chunks->chunksIn(walk.chunks->lastBand()); ++number) {
		const ChunkName name{.band = walk.chunks->lastBand(), .number = number};
		wet.emplace(name, world::globe::makeChunkGround({.chunks = *walk.chunks, .planet = walk.biomes, .water = river, .name = name}));
	}

	for (std::uint32_t seed = 0; seed < 5; ++seed) {
		SCOPED_TRACE(seed);
		std::mt19937 random(seed);
		const auto	 upTo = [&](std::uint32_t count) {
			  return random() % count;
		};
		const auto anywhere = [&] {
			// In braces, so that every compiler rolls them in this order.
			const glm::dvec2 way{static_cast<double>(upTo(8000)) / 100.0 - 40.0, static_cast<double>(upTo(8000)) / 100.0 - 40.0};
			return Frame(planet, sites[upTo(2)]).toPlace(way);
		};
		const auto post = [&](const Place& place) {
			return postAt(planet, place, 0.2 + 0.1 * upTo(15));
		};
		Walk world(planet, sites[0]);
		world.loader.release(world.hold);
		world.known = wet;
		for (int i = 0; i < 40; ++i) {
			world.placed.push_back(post(anywhere()));
		}

		// Of two structures that pass walls to each other.
		std::array<nav::globe::StructureOutlines, 2> structures;
		std::vector<Goer>							 goers;
		std::vector<NavOutline>						 grounds;
		std::optional<PatchEdits>					 out;
		const auto									 askOf = [&](const Goer& goer) {
			  world.at = {.place = goer.place};
			  return world.ask();
		};
		const auto add = [&](NavFeed::MoverId id) {
			Goer goer{.id = id, .place = anywhere()};
			goer.hold = world.loader.hold(askOf(goer));
			goers.push_back(goer);
		};
		const auto land = [&] {
			world.land(*out);
			std::ranges::copy_if(out->adds, std::back_inserter(grounds), [](const NavOutline& outline) { return !outline.blocked; });
			out.reset();
		};
		add(1);
		add(2);
		for (int ticks = 0; ticks < 80; ++ticks) {
			const std::uint32_t what = upTo(12);
			const std::size_t	who = upTo(static_cast<std::uint32_t>(goers.size()));
			const std::size_t	which = upTo(static_cast<std::uint32_t>(world.placed.size()));
			if (what == 0 && goers.size() < 4) {
				add(100 + static_cast<NavFeed::MoverId>(ticks));
			} else if (what == 1) {
				const Goer gone = goers[who];
				goers.erase(goers.begin() + static_cast<std::ptrdiff_t>(who));
				world.loader.release(gone.hold);
				world.feed.remove(gone.id);
				if (goers.empty() || upTo(2) == 0) {
					add(gone.id);
				}
			} else if (what == 2) {
				goers[who].place = anywhere();
			} else if (what == 3) {
				world.placed.push_back(post(anywhere()));
				world.feed.put(world.placed.back());
			} else if (what == 4 && world.placed.size() > 1) {
				world.feed.take(world.placed[which].key);
				world.placed.erase(world.placed.begin() + static_cast<std::ptrdiff_t>(which));
			} else if (what == 5) {
				world.placed[which] = post(world.placed[which].key.place);
				world.feed.put(world.placed[which]);
			} else if (what == 6) {
				world.feed.renewWater({.band = world.chunks->lastBand(), .number = static_cast<std::int32_t>(upTo(3))});
			}
			if (what >= 7 && what <= 9) {
				auto& walls = structures[upTo(2)].walls;
				if (what == 7) {
					walls.push_back(wallAt(Frame(planet, anywhere()), {}, 1.0 + upTo(12), 1000 + ticks));
				} else if (!walls.empty()) {
					if (what == 8) {
						(&walls == &structures[0].walls ? structures[1] : structures[0]).walls.push_back(walls.back());
					}
					walls.pop_back();
				}
				for (std::size_t each = 0; each < structures.size(); ++each) {
					world.feed.putStructure(each, structures[each]);
				}
			}
			for (Goer& goer : goers) {
				const Frame here(planet, goer.place);
				const auto	step = glm::dvec2{static_cast<double>(upTo(5)) - 2.0, static_cast<double>(upTo(5)) - 2.0};
				goer.place = here.toPlace(step * world.feed.shareOfStep(goer.id, goer.place, here.toPlace(step)));
				world.loader.move(goer.hold, askOf(goer));
				world.feed.move(goer.id, goer.place, kSight);
			}
			if (upTo(3) == 0) {
				world.loader.finish();
			}
			if (out) {
				if (upTo(3) == 0) {
					land();
				}
			} else {
				out = world.feed.gather(world.mesh, {.grounds = upTo(2), .obstacles = upTo(8), .removals = upTo(3)});
			}
		}

		world.loader.finish();
		for (int turn = 0; turn < 20 && (out || world.feed.hasWork()); ++turn) {
			if (out) {
				land();
			} else {
				out = world.feed.gather(world.mesh, NavFeedBudget::unlimited());
			}
		}
		ASSERT_FALSE(out || world.feed.hasWork());
		for (const Goer& goer : goers) {
			const Frame here(planet, goer.place);
			EXPECT_EQ(world.feed.shareOfStep(goer.id, goer.place, here.toPlace(glm::dvec2(1.0, 0.0))), 1.0);
		}
		PatchableMesh whole(planet);
		PatchEdits	  all{.adds = std::move(grounds), .removes = {}, .moves = {}};
		for (const Obstacle& each : world.placed) {
			all.adds.push_back(each.outline);
		}
		for (const auto& each : structures) {
			all.adds.insert(all.adds.end(), each.walls.begin(), each.walls.end());
		}
		for (const auto& [name, ground] : wet) {
			nav::globe::appendChunkWater(ground, all.adds);
		}
		whole.applyPatch(all);
		EXPECT_EQ(world.mesh.validate(), "");
		EXPECT_EQ(fixedEdges(world.mesh), fixedEdges(whole));
	}
}
