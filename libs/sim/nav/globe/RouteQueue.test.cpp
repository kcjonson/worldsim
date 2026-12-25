#include "RouteQueue.h"

#include "GroundNear.h"
#include "StructureOutlines.h"

#include "../NavInputBuilder.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/SnapGuidesDetail.h>
#include <construction/StructureFrame.h>
#include <globe/Frame.h>
#include <nav/FlatNavMesh.h>
#include <predicates/Predicates.h>
#include <test-support/RepoRoot.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <random>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

using assets::ConstructionRegistry;
using construction::ConstructionWorld;
using construction::FoundationState;
using geometry::Ring;
using geometry::Vec2i64;
using geometry::globe::Frame;
using geometry::globe::Place;
using geometry::globe::Planet;
using geometry::nav::BeliefFilter;
using geometry::nav::NavInputPolygon;
using nav::RouteOutcome;
using nav::RouteTicket;

namespace {

	namespace flat = geometry::nav;
	namespace round = geometry::globe;
	using Known = std::unordered_set<std::uint64_t>;

	constexpr std::int64_t kSide = 60000; // of the ground they walk

	struct Spot {
		const char* name;
		double		latitude;
	};
	constexpr std::array<Spot, 4> kSpots{{{"equator", 0.0}, {"60 degrees", 60.0}, {"51 km from a pole", 89.5413}, {"over a pole", 90.0}}};

	Ring boxRing(const Vec2i64& low, const Vec2i64& high) {
		return {low, {high.x, low.y}, high, {low.x, high.y}};
	}

	NavInputPolygon solid(const Vec2i64& low, const Vec2i64& high, std::int64_t tag) {
		return {.ring = boxRing(low, high), .blocked = true, .provenanceId = tag};
	}

	// A foundation, walled all round but for the sides left out, with a door in the middle of the first wall.
	struct House {
		Vec2i64 low;
		Vec2i64 high;
		double	insetMillimeters = -1.0; // of its walls' centre lines from its edges; under none, against the edges
		int		openSide = -1;			 // from the top, counter-clockwise
	};

	// As in the game: at the edge, in from the edge, and two that touch with one room between them.
	const std::array<House, 4> kHouses{
		{{.low = {8000, 8000}, .high = {14000, 13000}},
		 {.low = {30000, 8000}, .high = {38000, 14000}, .insetMillimeters = 1000.0},
		 {.low = {12000, 36000}, .high = {16000, 40000}, .openSide = 3},
		 {.low = {16000, 36000}, .high = {20000, 40000}, .openSide = 1}}
	};

	struct Walls {
		std::vector<NavInputPolygon>  polygons;
		std::vector<flat::DoorPortal> doors;
	};

	// The houses' walls and those doors of theirs that are built.
	Walls wallsWith(const std::array<bool, kHouses.size()>& isDoorBuilt) {
		ConstructionWorld  world;
		const std::int64_t half = ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard")->halfThicknessMm;
		for (std::size_t at = 0; at < kHouses.size(); ++at) {
			const House& house = kHouses[at];
			const auto	 inset =
				  house.insetMillimeters < 0.0 ? half + construction::snap_guides::kFlushInsetSafetyMm : std::llround(house.insetMillimeters);
			const construction::CommitResult foundation =
				world.commitFoundation(construction::test::landingFrame(), boxRing(house.low, house.high), "Wood");
			EXPECT_TRUE(foundation.ok());
			world.setState(foundation.id, FoundationState::Built);
			const Ring corners = boxRing(house.low + Vec2i64{inset, inset}, house.high - Vec2i64{inset, inset});
			for (int side = 0; side < 4; ++side) {
				if (side == house.openSide) {
					continue;
				}
				const auto wall = world.commitSegment(
					construction::test::landingFrame(),
					corners[static_cast<std::size_t>(side)],
					corners[static_cast<std::size_t>((side + 1) % 4)],
					"Wood",
					"Standard",
					foundation.id,
					world.version()
				);
				EXPECT_TRUE(wall.ok());
				world.setSegmentState(wall.id, FoundationState::Built);
				if (side == 0) {
					const auto door = world.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
					EXPECT_NE(door, construction::kInvalidOpening);
					if (isDoorBuilt[at]) {
						world.setOpeningState(door, FoundationState::Built);
					}
				}
			}
		}
		const auto structure = construction::piecesInReach(world, construction::test::landingFrame());
		Walls	   out;
		nav::extractWalls(world, structure, ConstructionRegistry::Get(), out.polygons, out.doors);
		nav::appendSeamClosures(world, structure, out.polygons);
		return out;
	}

	// By triangle, a number for the ground that can be walked from there with every wall open; under none for no ground.
	std::vector<int> connectedGround(const flat::NavMesh& mesh) {
		std::vector<int> out(mesh.triangles.size(), -1);
		int				 count = 0;
		for (std::size_t first = 0; first < out.size(); ++first) {
			if (out[first] >= 0 || !flat::terrainTraversable(mesh.triangles[first])) {
				continue;
			}
			std::vector<std::size_t> next{first};
			out[first] = count;
			while (!next.empty()) {
				const std::size_t at = next.back();
				next.pop_back();
				for (const std::int32_t neighbor : mesh.triangles[at].neighbor) {
					const auto beside = static_cast<std::size_t>(neighbor);
					if (neighbor >= 0 && out[beside] < 0 && flat::terrainTraversable(mesh.triangles[beside])) {
						out[beside] = count;
						next.push_back(beside);
					}
				}
			}
			++count;
		}
		return out;
	}

	// The same ground on a flat mesh, built anew at every change, and on the planet, patched.
	struct Site {
		Frame				   frame; // of the ground's low corner
		flat::NavMesh		   flatMesh;
		std::vector<int>	   flatConnected;
		std::map<int, Walls>   flatParts; // by the change they came in
		int					   changes = 0;
		round::PatchableMesh   roundMesh;
		nav::globe::RouteQueue roundQueue;

		struct Ids {
			int						  change = -1;
			std::vector<flat::RingId> roundRings;
			std::vector<flat::DoorId> roundDoors;
		};

		Site(const Planet& planet, const Place& middle)
			: frame(planet, Frame(planet, middle).toPlace(Vec2i64{-kSide / 2, -kSide / 2})),
			  roundMesh(planet) {}

		Place on(const Vec2i64& at) const { return frame.toPlace(at); }

		Ids change(const Walls& adds, const Ids& removes) {
			const nav::globe::StructureOutlines outlines = nav::globe::outlinesOf(frame, adds.polygons, adds.doors);
			const round::PatchReport			roundReport = roundMesh.applyPatch(
				   {.adds = outlines.walls, .removes = removes.roundRings, .doorAdds = outlines.doors, .doorRemoves = removes.roundDoors}
			   );
			roundQueue.note(roundReport);
			roundQueue.note(roundMesh.refreshWidths());
			EXPECT_EQ(roundReport.refused, 0);

			flatParts.erase(removes.change);
			flatParts[changes] = adds;
			flat::NavMeshInput input;
			for (const auto& [change, part] : flatParts) {
				input.polygons.insert(input.polygons.end(), part.polygons.begin(), part.polygons.end());
				input.doors.insert(input.doors.end(), part.doors.begin(), part.doors.end());
			}
			flatMesh = flat::buildNavMesh(input);
			flatConnected = connectedGround(flatMesh);
			return {changes++, roundReport.added, roundReport.doorsAdded};
		}

		void tick() {
			if (roundQueue.admit()) {
				roundQueue.runSlice(roundMesh.view());
			}
		}
	};

	struct Ask {
		Vec2i64				 start;
		std::vector<Vec2i64> goals;
		std::int64_t		 radius = 300;
		BeliefFilter		 belief;
	};

	// Of the walk to the nearest goal; under none where there is no way.
	double flatMetersOf(const flat::NavMesh& mesh, const Ask& ask) {
		if (ask.goals.empty()) {
			return -1.0;
		}
		flat::SearchState search({.start = ask.start, .goals = ask.goals, .agentRadiusMm = ask.radius, .belief = flat::copyBelief(ask.belief)});
		return search.step(flat::navView(mesh), flat::kRunToEnd) == flat::SearchProgress::Found ? search.result().cost / 1000.0 : -1.0;
	}

	class GlobeRouteQueue : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			const auto folder = test_support::repoRoot() / "assets" / "config" / "construction";
			ASSERT_TRUE(ConstructionRegistry::Get().load(folder.string()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		Planet planet{6'371'000'000};
	};

} // namespace

// The queue's answers beside a search of a flat mesh run to its end, from place to place on the same ground: houses with
// doors that are built and taken down, a pond, a stream with a ford, posts that come and go, movers of three sizes, and half
// of them knowing only some of the walls and doors.
TEST_F(GlobeRouteQueue, TheFlatMeshsRoutes) {
	int	   compared = 0;
	int	   unreachable = 0;
	int	   restarted = 0;
	int	   apart = 0;
	int	   beside = 0;
	double flatMeters = 0.0;
	double roundMeters = 0.0;
	for (std::size_t spot = 0; spot < kSpots.size(); ++spot) {
		SCOPED_TRACE(kSpots[spot].name);
		std::mt19937 random(static_cast<std::uint32_t>(spot));
		const auto	 upTo = [&random](std::int64_t count) {
			  return static_cast<std::int64_t>(random() % static_cast<std::uint32_t>(count));
		};
		const auto anywhere = [&] {
			const std::int64_t x = upTo(kSide);
			return Vec2i64{x, upTo(kSide)};
		};
		Site site(planet, geometry::globe::placeAtLatitudeLongitude(planet, kSpots[spot].latitude, 33.0));

		Walls ground;
		ground.polygons.push_back({.ring = boxRing({0, 0}, {kSide, kSide}), .provenanceId = nav::kProvenanceBorder});
		ground.polygons.push_back(
			{.ring = {{44000, 6000}, {52000, 9000}, {50000, 16000}, {43000, 14000}}, .blocked = true, .provenanceId = nav::kProvenanceWater}
		);
		ground.polygons.push_back(solid({0, 24000}, {27000, 26000}, nav::kProvenanceWater));
		ground.polygons.push_back(solid({30000, 24000}, {kSide, 26000}, nav::kProvenanceWater));
		ground.polygons.push_back({.ring = boxRing({27000, 24000}, {30000, 26000}), .provenanceId = nav::kProvenanceFord, .coverOnly = true}
		);
		site.change(ground, {});

		std::array<bool, kHouses.size()> isDoorBuilt{true, true, true, false};
		Walls							 walls = wallsWith(isDoorBuilt);
		ASSERT_EQ(walls.doors.size(), 3U);
		Site::Ids			  wallIds = site.change(walls, {});
		std::deque<Site::Ids> posts;
		const auto			  changePosts = [&] {
			   Walls more;
			   for (int i = 0; i < 12; ++i) {
				   const Vec2i64	  low = anywhere();
				   const std::int64_t size = 200 + upTo(1500);
				   more.polygons.push_back(solid(low, low + Vec2i64{size, size}, nav::kProvenancePlaced));
			   }
			   Site::Ids old;
			   if (posts.size() == 5) {
				   old = posts.front();
				   posts.pop_front();
			   }
			   posts.push_back(site.change(more, old));
		};
		for (int i = 0; i < 5; ++i) {
			changePosts();
		}

		for (int batch = 0; batch < 20; ++batch) {
			Known knownWalls;
			Known knownDoors;
			for (const NavInputPolygon& wall : walls.polygons) {
				if (wall.provenanceId > 0 && upTo(3) > 0) {
					knownWalls.insert(static_cast<std::uint64_t>(wall.provenanceId));
				}
			}
			for (const flat::DoorPortal& door : walls.doors) {
				if (upTo(2) == 0) {
					knownDoors.insert(static_cast<std::uint64_t>(door.openingId));
				}
			}
			std::vector<Ask>		 asks;
			std::vector<Ask>		 flatAsks;
			std::vector<RouteTicket> tickets;
			for (int i = 0; i < 100; ++i) {
				Ask ask{
					.start = anywhere(),
					.goals = {},
					.radius = std::array<std::int64_t, 3>{150, 300, 500}[static_cast<std::size_t>(upTo(3))]
				};
				for (std::int64_t goals = 1 + upTo(3); goals > 0; --goals) {
					ask.goals.push_back(anywhere());
				}
				// Into a house or out of it.
				if (upTo(3) == 0) {
					const House& house = kHouses[static_cast<std::size_t>(upTo(kHouses.size()))];
					ask.start = {(house.low.x + house.high.x) / 2, (house.low.y + house.high.y) / 2};
				}
				if (upTo(2) == 0) {
					ask.belief = {&knownWalls, &knownDoors};
				}
				Ask				   flatAsk{.start = ask.start, .goals = {}, .radius = ask.radius, .belief = ask.belief};
				std::vector<Place> goals;
				// The queue looks only for goals the labels say can be reached when it is asked.
				const std::int32_t from = flat::standingTriangle(flat::navView(site.flatMesh), ask.start, ask.belief);
				for (const Vec2i64& goal : ask.goals) {
					const std::int32_t to = flat::standingTriangle(flat::navView(site.flatMesh), goal, ask.belief);
					if (from >= 0 && to >= 0 &&
						site.flatConnected[static_cast<std::size_t>(from)] == site.flatConnected[static_cast<std::size_t>(to)]) {
						flatAsk.goals.push_back(goal);
					}
					goals.push_back(site.on(goal));
				}
				tickets.push_back(site.roundQueue.request(
					site.roundMesh,
					{.start = site.on(ask.start), .goals = goals, .radiusMillimeters = ask.radius, .belief = ask.belief},
					[](const Place&) { return false; }
				));
				asks.push_back(std::move(ask));
				flatAsks.push_back(std::move(flatAsk));
			}

			std::vector<std::array<double, 2>> meters(asks.size()); // under none where there is no way
			std::size_t						   left = asks.size();
			for (int tick = 0; left > 0; ++tick) {
				ASSERT_LT(tick, 500);
				site.tick();
				// While some are searched for and others have an answer that isn't out yet.
				if (tick == 0) {
					if (batch % 2 == 0) {
						changePosts();
					} else {
						isDoorBuilt[static_cast<std::size_t>(upTo(kHouses.size()))] ^= true;
						walls = wallsWith(isDoorBuilt);
						wallIds = site.change(walls, wallIds);
					}
					for (std::size_t at = 0; at < flatAsks.size(); ++at) {
						meters[at][0] = flatMetersOf(site.flatMesh, flatAsks[at]);
					}
				}
				for (std::size_t at = 0; at < asks.size(); ++at) {
					if (const auto answer = site.roundQueue.take(tickets[at])) {
						const bool isRouted = answer->outcome == RouteOutcome::Routed;
						meters[at][1] = isRouted ? answer->lengthMeters : -1.0;
						restarted += answer->restarts > 0 ? 1 : 0;
						if (isRouted) {
							EXPECT_EQ(answer->waypoints.front(), site.on(asks[at].start));
							EXPECT_EQ(answer->waypoints.back(), site.on(asks[at].goals[static_cast<std::size_t>(answer->goalIndex)]));
						}
						--left;
					}
				}
			}
			for (std::size_t at = 0; at < asks.size(); ++at) {
				const auto& [plain, globe] = meters[at];
				++compared;
				const bool isApart = (plain < 0.0) != (globe < 0.0) || std::abs(plain - globe) > 0.001 * std::max(1.0, plain);
				// A millimetre or two inside something solid, a place is on its edge for all the round mesh can tell.
				const auto standsApart = [&](const Vec2i64& end) {
					return flat::standingTriangle(flat::navView(site.flatMesh), end, asks[at].belief) < 0 &&
						   round::standingTriangle(site.roundMesh.view(), site.on(end), asks[at].belief) >= 0;
				};
				if (isApart && (standsApart(asks[at].start) || std::ranges::any_of(asks[at].goals, standsApart))) {
					++beside;
					continue;
				}
				ASSERT_EQ(plain < 0.0, globe < 0.0);
				apart += isApart ? 1 : 0;
				flatMeters += std::max(plain, 0.0);
				roundMeters += std::max(globe, 0.0);
				unreachable += globe < 0.0 ? 1 : 0;
			}
		}
		EXPECT_EQ(site.roundQueue.stats().outstanding, 0U);
	}
	EXPECT_EQ(compared, 8000);
	EXPECT_LT(beside, 10);
	EXPECT_GT(unreachable, 500);
	EXPECT_GT(restarted, 5000);
	// Where four corners are all but on a circle the two are cut otherwise, and a search finds another way about as good.
	EXPECT_LT(apart, 40);
	EXPECT_NEAR(roundMeters / flatMeters, 1.0, 0.0001);
}

// A field of posts with a bar through it, from just below which to just above is a long search.
TEST_F(GlobeRouteQueue, ALongSearchGoesOnOverTicks) {
	constexpr double	 kField = 160.0;
	const Frame			 frame(planet, geometry::globe::placeAtLatitudeLongitude(planet, 60.0, 0.0));
	round::PatchableMesh mesh(planet);
	const auto			 box = [&frame](double west, double north, double east, double south, bool isBlocked) {
		  return round::NavOutline{
					  .ring =
						  {frame.toPlace(glm::dvec2(west, north)),
				   frame.toPlace(glm::dvec2(east, north)),
				   frame.toPlace(glm::dvec2(east, south)),
				   frame.toPlace(glm::dvec2(west, south))},
					  .blocked = isBlocked,
					  .provenanceId = isBlocked ? nav::kProvenancePlaced : nav::kProvenanceBorder
		  };
	};
	round::PatchEdits edits;
	edits.adds.push_back(box(0.0, 0.0, kField, kField, false));
	edits.adds.push_back(box(10.0, 80.0, kField, 80.5, true));
	for (int column = 0; column < 98; ++column) {
		for (int row = 0; row < 98; ++row) {
			const double x = 1.0 + 1.6 * column;
			const double y = 1.0 + 1.6 * row;
			if (y < 79.0 || y > 81.0) {
				edits.adds.push_back(box(x, y, x + 0.4 + 0.05 * ((column + row) % 5), y + 0.5, true));
			}
		}
	}
	const auto report = mesh.applyPatch(edits);
	mesh.refreshWidths();
	const auto nobody = [](const Place&) {
		return false;
	};
	const auto place = [&frame](double x, double y) {
		return frame.toPlace(glm::dvec2(x, y));
	};
	nav::globe::RouteQueue queue;
	const auto			   ask = [&](double x) {
		const std::array<Place, 1> goal{place(x, 81.2)};
		return queue.request(mesh, {.start = place(x, 79.6), .goals = goal, .radiusMillimeters = 150}, nobody);
	};
	std::vector<RouteTicket> tickets;
	for (int i = 0; i < 5; ++i) {
		tickets.push_back(ask(90.0 + 10.0 * i));
	}
	const RouteTicket cancelled = ask(145.0);

	int							  ticks = 0;
	std::map<RouteTicket, double> meters;
	std::map<RouteTicket, int>	  answeredAt;
	std::set<RouteTicket>		  ended;
	std::set<RouteTicket>		  readers; // since the last change
	std::uint64_t				  restarts = 0;
	RouteTicket					  newcomer = nav::kNoRouteTicket;
	RouteTicket					  lastTurn = nav::kNoRouteTicket;
	while (meters.size() < 6) {
		ASSERT_LT(++ticks, 1000);
		if (ticks == 3) {
			queue.cancel(cancelled);
			newcomer =
				queue.request(mesh, {.start = place(3.0, 2.3), .goals = std::array{place(5.0, 2.3)}, .radiusMillimeters = 150}, nobody);
			tickets.push_back(newcomer);
		}
		ASSERT_TRUE(queue.admit() || meters.size() + 1 >= tickets.size());
		for (const RouteTicket ticket : tickets) {
			if (const auto answer = queue.take(ticket)) {
				EXPECT_EQ(answer->outcome, RouteOutcome::Routed);
				EXPECT_EQ(answer->epochs.labels, mesh.components().epoch());
				EXPECT_EQ(answer->epochs.patches, mesh.epoch());
				meters[ticket] = answer->lengthMeters;
				answeredAt[ticket] = ticks;
			}
		}
		EXPECT_EQ(queue.holdsGrounds(), ticks > 1 && meters.size() < tickets.size());
		if (ticks == 2 || ticks == 4) {
			// What was read has changed: it starts again, and once more after it has read some more.
			queue.note(report);
			restarts += static_cast<std::uint64_t>(std::ranges::count_if(readers, [&](RouteTicket ticket) {
				return ticket != cancelled && !meters.contains(ticket);
			}));
			readers.clear();
			ended.clear();
		}
		queue.runSlice(mesh.view());
		std::uint32_t spent = 0;
		for (const nav::RouteTurn& turn : queue.lastSlice()) {
			EXPECT_NE(turn.ticket, ticks >= 3 ? cancelled : nav::kNoRouteTicket);
			EXPECT_LE(turn.spent, nav::kRouteQuantum);
			spent += turn.spent;
			readers.insert(turn.ticket);
		}
		EXPECT_LE(spent, nav::kRouteWorkPerSlice);
		if (ticks == 3) {
			EXPECT_EQ(queue.lastSlice().front().ticket, newcomer);
		}
		// Once all have had one, turns go round, from one slice to the next too.
		if (ticks > 3) {
			for (const nav::RouteTurn& turn : queue.lastSlice()) {
				const auto isWaiting = [&](RouteTicket ticket) {
					return ticket != newcomer && !meters.contains(ticket) && !ended.contains(ticket);
				};
				auto next = std::ranges::find_if(tickets, [&](RouteTicket ticket) { return ticket > lastTurn && isWaiting(ticket); });
				if (next == tickets.end()) {
					next = std::ranges::find_if(tickets, isWaiting);
				}
				ASSERT_NE(next, tickets.end());
				EXPECT_EQ(turn.ticket, *next) << "tick " << ticks;
				lastTurn = turn.ticket;
				if (turn.ended) {
					ended.insert(turn.ticket);
				}
			}
		} else if (!queue.lastSlice().empty()) {
			lastTurn = queue.lastSlice().back().ticket;
		}
	}
	EXPECT_EQ(answeredAt[newcomer], 4);
	EXPECT_GT(answeredAt[tickets[0]], 5);
	EXPECT_GT(restarts, 5U);
	EXPECT_EQ(queue.stats().restarts, restarts);
	EXPECT_GT(meters[tickets[4]], 200.0);
	EXPECT_FALSE(queue.take(cancelled));

	// Nor is one that starts again given longer to hold ground back.
	const RouteTicket endless = ask(90.0);
	queue.admit();
	queue.runSlice(mesh.view());
	std::uint64_t held = 0;
	for (std::uint64_t tick = 0; tick < nav::globe::RouteQueue::kMostHeldTicks + 5; ++tick) {
		if (tick == 100) {
			queue.note(report);
		}
		queue.admit();
		held += queue.holdsGrounds() ? 1 : 0;
	}
	EXPECT_EQ(held, nav::globe::RouteQueue::kMostHeldTicks);
	EXPECT_FALSE(queue.holdsGrounds());
	queue.cancel(endless);

	// Beyond the ground there is: worth waiting for only if more is coming.
	const std::array<Place, 1> beyond{place(200.0, 20.0)};
	const nav::globe::RouteAsk far{.start = place(3.0, 2.3), .goals = beyond, .radiusMillimeters = 150};
	const RouteTicket		   waits = queue.request(mesh, far, [&](const Place& at) { return at == beyond[0]; });
	const RouteTicket		   never = queue.request(mesh, far, nobody);
	const auto				   waited = queue.take(waits);
	EXPECT_EQ(waited->outcome, RouteOutcome::AwaitingMesh);
	EXPECT_EQ(waited->epochs.labels, mesh.components().epoch());
	EXPECT_EQ(waited->epochs.patches, mesh.epoch());
	EXPECT_FALSE(queue.isLive(waits));
	for (std::uint64_t tick = 0; tick < nav::globe::RouteQueue::kUntakenTicks; ++tick) {
		EXPECT_TRUE(queue.isLive(never));
		queue.admit();
	}
	EXPECT_FALSE(queue.isLive(never));
	EXPECT_EQ(queue.stats().dropped, 1U);

	// So for a start there, and for a goal there when a search finds that he is too wide for the way to the other.
	const std::array<Place, 2> oneBeyond{place(5.0, 2.3), beyond[0]};
	for (const bool isBeyondComing : {true, false}) {
		const auto isComing = [&](const Place& at) {
			return isBeyondComing && at == beyond[0];
		};
		const RouteOutcome expected = isBeyondComing ? RouteOutcome::AwaitingMesh : RouteOutcome::NoKnownWay;
		const RouteTicket  from = queue.request(mesh, {.start = beyond[0], .goals = oneBeyond, .radiusMillimeters = 150}, isComing);
		EXPECT_EQ(queue.take(from)->outcome, expected);
		const RouteTicket wide = queue.request(mesh, {.start = place(3.0, 2.3), .goals = oneBeyond, .radiusMillimeters = 700}, isComing);
		EXPECT_FALSE(queue.take(wide));
		queue.admit();
		queue.runSlice(mesh.view());
		queue.admit();
		const auto searched = queue.take(wide);
		ASSERT_TRUE(searched);
		EXPECT_EQ(searched->outcome, expected);
		EXPECT_GT(searched->expansions, 0);
	}
}

// The ground as it would be with a post or a house gone, and what of it is near a place.
TEST_F(GlobeRouteQueue, TheGroundUnderAHouse) {
	for (const Spot& spot : kSpots) {
		SCOPED_TRACE(spot.name);
		Site  site(planet, geometry::globe::placeAtLatitudeLongitude(planet, spot.latitude, 33.0));
		Walls ground;
		ground.polygons.push_back({.ring = boxRing({0, 0}, {kSide, kSide}), .provenanceId = nav::kProvenanceBorder});
		ground.polygons.push_back(solid({20000, 0}, {21000, 5000}, nav::kProvenanceWater));
		ground.polygons.push_back(solid({24000, 1000}, {25000, 2000}, nav::kProvenancePlaced));
		// Half on the water.
		ground.polygons.push_back(solid({20500, 1000}, {21500, 2000}, nav::kProvenancePlaced));
		site.change(ground, {});
		const Walls		built = wallsWith({true, true, true, true});
		const Site::Ids walls = site.change(built, {});
		// No route tells whether these are there: a portal runs along the middle of its wall, where no triangle has an edge.
		const auto portals = nav::globe::outlinesOf(site.frame, built.polygons, built.doors).doors;
		ASSERT_EQ(portals.size(), kHouses.size());
		for (std::size_t at = 0; at < portals.size(); ++at) {
			EXPECT_EQ(portals[at].openingId, built.doors[at].openingId);
			EXPECT_EQ(portals[at].a, site.on(built.doors[at].a));
			EXPECT_EQ(portals[at].b, site.on(built.doors[at].b));
			EXPECT_EQ(portals[at].clearWidthMm, built.doors[at].clearWidthMm);
		}
		const auto isOpenBeneath = [&](const Vec2i64& at) {
			return flat::truthTraversable(nav::globe::groundBeneath(site.roundMesh, site.roundMesh.locate(site.on(at))));
		};
		EXPECT_TRUE(isOpenBeneath({24500, 1500}));
		EXPECT_TRUE(isOpenBeneath({21300, 1500}));
		EXPECT_FALSE(isOpenBeneath({20700, 1500}));
		EXPECT_FALSE(isOpenBeneath({8100, 10000})) << "a wall";

		// From the middle of the first house, whose walls stand 2.3 m to 2.5 m north of it.
		const std::array<Place, 1> middle{site.on({11000, 10500})};
		const Frame				   here(planet, middle[0]);
		for (const bool isWithoutWalls : {false, true}) {
			const nav::globe::GroundNear near = nav::globe::groundNear(
				site.roundMesh,
				{.frame = site.frame,
				 .lowMeters = glm::dvec2(8.4, 7.9),
				 .highMeters = glm::dvec2(13.6, 13.1),
				 .seeds = middle,
				 .isLeftOut =
					 [&](flat::RingId ring) {
						 return isWithoutWalls && std::ranges::count(walls.roundRings, ring) > 0;
					 }}
			);
			EXPECT_FALSE(near.reachesUnmeshed);
			// Clear of the door in the middle.
			const Vec2i64 inWall{9000, 8100};
			const auto	  holdsIt = [&inWall](const Ring& ring) {
				   EXPECT_GT(geometry::signedAreaSquareMeters(ring), 0.0);
				   return geometry::pointInPolygon(inWall, ring) == geometry::PointInPolygon::Inside;
			};
			EXPECT_EQ(std::ranges::count_if(near.open, holdsIt), isWithoutWalls ? 1 : 0);
			EXPECT_EQ(std::ranges::count_if(near.blocked, holdsIt), isWithoutWalls ? 0 : 1);
			// Whoever stands inside the house sees the wall's inner face on his left as an edge runs.
			const auto isInnerFace = [&](const nav::globe::GroundNear::Edge& edge) {
				const Vec2i64 inside = {9000, 8300};
				return std::abs(edge.first.y - edge.second.y) < 3 && std::abs(edge.first.y - 8202) < 5 &&
					   geometry::orientation(edge.first, edge.second, inside) == geometry::Orientation::CounterClockwise;
			};
			EXPECT_EQ(std::ranges::any_of(near.blockedEdges, isInnerFace), !isWithoutWalls);
		}

		// By the ground's northern edge.
		const std::array<Place, 1>	 byTheEdge{site.on({4000, 1000})};
		const nav::globe::GroundNear atTheEdge = nav::globe::groundNear(
			site.roundMesh,
			{.frame = site.frame,
			 .lowMeters = glm::dvec2(3.0, -1.0),
			 .highMeters = glm::dvec2(5.0, 2.0),
			 .seeds = byTheEdge,
			 .isLeftOut =
				 [](flat::RingId) {
					 return false;
				 }}
		);
		EXPECT_TRUE(atTheEdge.reachesUnmeshed);
		const Vec2i64 beside{4000, 1000};
		EXPECT_TRUE(std::ranges::any_of(atTheEdge.meshEdges, [&](const nav::globe::GroundNear::Edge& edge) {
			return std::abs(edge.first.y) < 3 && std::abs(edge.second.y) < 3 && std::min(edge.first.x, edge.second.x) <= beside.x &&
				   std::max(edge.first.x, edge.second.x) >= beside.x &&
				   geometry::orientation(edge.first, edge.second, beside) == geometry::Orientation::CounterClockwise;
		}));
	}
}
