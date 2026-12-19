// The translation gate for movement, physics, and collision (docs/technical/world-coordinates.md section 10,
// section 13 step 3): one scenario on flat synthetic ground, shifted by whole chunks near and far on the
// landing-laid sheet and across the small wrapping sheet's seam, gives bit-identical positions measured from its
// shifted origin. Two movers walk past each other, one rounds the free end of a built wall, one skirts a placed
// obstacle. Nav, which has not moved to points, is left out of the movers' world: their routes are laid out here
// as points, and a NavigationSystem in a world of its own answers only which placed obstacles are in its mesh.

#include "CollisionSystem.h"
#include <construction/ConstructionPoints.test.h>
#include "MovementSystem.h"
#include "NavigationSystem.h"
#include "PhysicsSystem.h"
#include "PlacedNothing.test.h"
#include "PlacedObstacleCollisionSystem.h"
#include "TimeSystem.h"
#include "WallCollisionSystem.h"

#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"

#include <ecs/EntityPosition.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>
#include <vision/SightPoints.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace ecs {
	namespace {

		constexpr const char* kTreeDefName = "Test_TranslationGateRect";
		// Padded by nav's 50 mm, the box's corners are half a metre out: exact floats 3,000 km out too, where nav
		// still builds the ring from play-frame floats (world-coordinates.md 13, step 11).
		constexpr float		  kTreeHalfExtent = 0.45F;
		constexpr float		  kTickSeconds = 0.05F;
		constexpr int		  kTicks = 160;

		// The scenario, in metres from its origin, a chunk's south-west corner. It reaches west of that corner,
		// so it lies across a chunk edge, and across the seam meridian when the origin is in column 0.
		constexpr glm::vec2 kPasserWest{-10.0F, 0.0F};
		constexpr glm::vec2 kPasserEast{1.0F, 0.0F};
		constexpr float		kPassLane = 0.1F; // each heads for the other's start, this far to its north
		constexpr glm::vec2 kWallSouth{2.0F, -3.0F};
		constexpr glm::vec2 kWallNorth{2.0F, 3.0F};
		const std::vector<glm::vec2> kRoundTheWall{{0.0F, 2.5F}, {2.0F, 3.25F}, {4.0F, 2.5F}}; // cuts the wall's free end
		constexpr glm::vec2			 kTree{8.0F, 0.0F};
		// Down onto the tree's padded box from the north, then east along a line through its top.
		const std::vector<glm::vec2> kPastTheTree{{8.0F, 1.5F}, {8.0F, 0.4F}, {10.0F, 0.4F}};
		// A route asked of nav straight through the tree.
		constexpr glm::vec2 kRouteWest{5.0F, 0.0F};
		constexpr glm::vec2 kRouteEast{11.0F, 0.0F};

		// Where each mover was after every tick, as bits of its offset from the origin.
		struct Trace {
			std::vector<std::uint64_t> bits;
			std::vector<glm::dvec2>	   roundTheWall;
			std::vector<glm::dvec2>	   pastTheTree;
			double					   closestPass = 1.0e9;
			// The route nav answers past the tree, as bits of its waypoints' offsets from the origin.
			std::vector<std::uint64_t> route;
		};

		geometry::Vec2i64 playFrameMillimeters(world::WorldPoint point) {
			const glm::dvec2 meters = world::offsetExact(world::WorldPoint{}, point);
			return {std::llround(meters.x * 1000.0), std::llround(meters.y * 1000.0)};
		}

		// Placement holds play-frame floats: the tree's position there must be its point exactly, or a shift moves it.
		glm::vec2 exactPlayFrame(world::WorldPoint point) {
			const glm::vec2 meters = playFrameMeters(point);
			EXPECT_EQ(playFramePoint(meters), point) << "the scenario's placed obstacle isn't on the float lattice there";
			return meters;
		}

		Trace runScenario(world::ChunkCoordinate originChunk) {
			const world::test::TestPoints at{world::test::origin(originChunk)};
			const auto					  point = [&](glm::vec2 meters) { return at(meters.x, meters.y); };
			const glm::vec2				  playOrigin = playFrameMeters(at(0.0, 0.0));
			const world::ChunkCoordinate  playChunk = vision::chunkOf(ecs::playFramePoint(playOrigin));

			// The tree, placed in its play-frame chunk, and the nav mesh round it, in a world of nav's own.
			assets::AssetRegistry&	   registry = assets::AssetRegistry::Get();
			assets::PlacementExecutor executor(registry);
			const glm::vec2			   treeAt = exactPlayFrame(point(kTree));
			{
				assets::SpatialIndex index;
				assets::PlacedEntity tree;
				tree.defName = kTreeDefName;
				tree.point = playFramePoint(treeAt);
				index.insert(tree);
				assets::AsyncChunkPlacementResult result;
				result.coord = vision::chunkOf(ecs::playFramePoint(treeAt));
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
			}
			placeNothingElsewhere(executor, nullptr, {world::Sheet::Main, playChunk.column() - 2, playChunk.row() - 2}, {world::Sheet::Main, playChunk.column() + 2, playChunk.row() + 2});
			world::ChunkManager chunks(std::make_unique<world::SyntheticWorldSampler>(7, world::SyntheticMap{}));
			chunks.setLoadRadius(1);
			chunks.setUnloadRadius(2);
			chunks.update(ecs::playFramePoint(glm::vec2(treeAt.x, treeAt.y)));
			chunks.finishPendingGeneration();

			World navWorld;
			navWorld.registerSystem<TimeSystem>(testPlanetClock());
			auto& nav = navWorld.registerSystem<NavigationSystem>();
			const EntityID meshAround = navWorld.createEntity();
			setPosition(navWorld, meshAround, point(kTree + glm::vec2{0.1F, 0.05F}));
			navWorld.addComponent<AgentRadius>(meshAround, AgentRadius{});
			nav.setChunkManager(&chunks);
			nav.setPlacementData(&executor, nullptr);
			nav.finishPendingBuilds();
			EXPECT_FALSE(nav.isValidPosition(treeAt + glm::vec2{0.0F, 0.1F})) << "the tree is in nav's mesh";

			Trace trace;
			const nav::RouteTicket ticket = nav.requestRoute(point(kRouteWest), std::array{point(kRouteEast)}, AgentRadius{}.radiusMeters);
			std::optional<NavigationSystem::RouteAnswer> answer;
			for (int i = 0; i < 600 && !answer.has_value(); ++i) {
				answer = nav.takeRouteAnswer(ticket);
				if (!answer.has_value()) {
					nav.update(kTickSeconds);
					nav.endTick();
				}
			}
			EXPECT_TRUE(answer.has_value() && answer->outcome == nav::RouteOutcome::Routed) << "no route past the tree";
			if (answer.has_value()) {
				for (const world::WorldPoint waypoint : answer->waypoints) {
					const glm::dvec2 offset = world::offsetExact(at(0.0, 0.0), waypoint);
					trace.route.push_back(std::bit_cast<std::uint64_t>(offset.x));
					trace.route.push_back(std::bit_cast<std::uint64_t>(offset.y));
				}
			}

			// The wall, built in construction's play-frame millimetres.
			construction::ConstructionWorld construction;
			const construction::SegmentCommitResult wall = construction.commitSegment(
				construction::test::at(playFrameMillimeters(point(kWallSouth))), construction::test::at(playFrameMillimeters(point(kWallNorth))), "Wood", "Standard",
				construction::kInvalidFoundation, construction.version()
			);
			EXPECT_TRUE(wall.ok());
			for (const construction::SegmentId id : wall.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}

			World world;
			world.registerSystem<TimeSystem>(testPlanetClock());
			world.registerSystem<MovementSystem>();
			world.registerSystem<PhysicsSystem>();
			world.registerSystem<CollisionSystem>();
			world.registerSystem<WallCollisionSystem>().setConstructionWorld(&construction);
			auto& placed = world.registerSystem<PlacedObstacleCollisionSystem>();
			placed.setPlacementData(&executor);
			placed.setDetailSource(&nav);

			const auto spawn = [&](glm::vec2 start, glm::vec2 goal) {
				const EntityID mover = world.createEntity();
				setPosition(world, mover, point(start));
				world.addComponent<Velocity>(mover, Velocity{});
				world.addComponent<MovementTarget>(mover, MovementTarget{.target = point(goal), .speed = 2.0F, .active = true});
				world.addComponent<AgentRadius>(mover, AgentRadius{});
				return mover;
			};
			const auto routed = [&](const std::vector<glm::vec2>& route) {
				const EntityID mover = spawn(route.front(), route.back());
				NavPath		   path;
				for (const glm::vec2 waypoint : route) {
					path.waypoints.push_back(point(waypoint));
				}
				path.current = 1;
				path.valid = true;
				world.addComponent<NavPath>(mover, path);
				return mover;
			};
			const EntityID west = spawn(kPasserWest, kPasserEast + glm::vec2{0.0F, kPassLane});
			const EntityID east = spawn(kPasserEast, kPasserWest + glm::vec2{0.0F, kPassLane});
			const EntityID wallRounder = routed(kRoundTheWall);
			const EntityID treeSkirter = routed(kPastTheTree);

			const auto offsetOf = [&](EntityID mover) { return world::offsetExact(at(0.0, 0.0), world.getComponent<Location>(mover)->point); };
			for (int tick = 0; tick < kTicks; ++tick) {
				world.update(kTickSeconds);
				for (const EntityID mover : {west, east, wallRounder, treeSkirter}) {
					const glm::dvec2 offset = offsetOf(mover);
					trace.bits.push_back(std::bit_cast<std::uint64_t>(offset.x));
					trace.bits.push_back(std::bit_cast<std::uint64_t>(offset.y));
				}
				trace.roundTheWall.push_back(offsetOf(wallRounder));
				trace.pastTheTree.push_back(offsetOf(treeSkirter));
				trace.closestPass = std::min(trace.closestPass, glm::length(offsetOf(east) - offsetOf(west)));
			}
			return trace;
		}

		class MovementTranslationGateTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::ConstructionRegistry::Get().clear();
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
				assets::AssetDefinition tree;
				tree.defName = kTreeDefName;
				tree.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {kTreeHalfExtent, kTreeHalfExtent}});
				assets::AssetRegistry::Get().registerTestDefinition(tree);
			}
			void TearDown() override {
				assets::AssetRegistry::Get().clearDefinitions();
				assets::ConstructionRegistry::Get().clear();
			}
		};

	} // namespace

	TEST_F(MovementTranslationGateTest, WholeChunkShiftsGiveTheSamePositions) {
		Trace base;
		{
			// The landing-laid sheet the sim tests run on.
			SCOPED_TRACE("landing-laid sheet, by the landing");
			base = runScenario({world::Sheet::Main, 3, 2});
		}

		// The scenario did what it is here for: the passers kept their radii apart, the wall's free end and the
		// tree's padded box each pushed their mover off its route.
		EXPECT_GE(base.closestPass, 0.55) << "the passers walked through each other";
		const auto highest = [](const std::vector<glm::dvec2>& offsets) {
			double most = -1.0e9;
			for (const glm::dvec2 offset : offsets) {
				most = std::max(most, offset.y);
			}
			return most;
		};
		EXPECT_GT(highest(base.roundTheWall), 3.29) << "the wall's end didn't push its mover clear";
		double lowestOverTheTree = 1.0e9;
		for (const glm::dvec2 offset : base.pastTheTree) {
			if (std::abs(offset.x - static_cast<double>(kTree.x)) < 0.45) {
				lowestOverTheTree = std::min(lowestOverTheTree, offset.y);
			}
		}
		EXPECT_GT(lowestOverTheTree, 0.499) << "the tree didn't keep its mover out of its box";
		EXPECT_LT(lowestOverTheTree, 0.51) << "the mover never reached the tree's box";
		EXPECT_GT(base.pastTheTree.back().x, 9.8) << "the mover didn't get past the tree";
		EXPECT_GE(base.route.size(), 6U) << "the route didn't turn round the tree";

		const auto expectSame = [&](const char* where, world::ChunkCoordinate origin) {
			SCOPED_TRACE(where);
			const Trace shifted = runScenario(origin);
			EXPECT_EQ(shifted.bits, base.bits);
			EXPECT_EQ(shifted.route, base.route);
		};
		expectSame("landing-laid sheet, a few chunks over", {world::Sheet::Main, 8, -2});
		expectSame("landing-laid sheet, 3,000 km east and 1,000 km south", {world::Sheet::Main, 6003, -1998});

		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		expectSame("small wrapping sheet", {world::Sheet::Main, 5, 3});
		expectSame("small wrapping sheet, astride the seam meridian", {world::Sheet::Main, 0, -2});
		// The tree in the last column, which the play frame numbers -1: placement files it there, the grid's sweeps
		// ask for it by its wrapped column.
		expectSame("small wrapping sheet, the tree west of the seam", {world::Sheet::Main, world::test::kSmallSheetColumns - 1, -2});
	}

} // namespace ecs
