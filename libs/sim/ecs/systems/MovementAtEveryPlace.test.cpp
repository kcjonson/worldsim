// One scene of movement, physics, and collision plays the same at every test place. Two movers walk past each other, one
// rounds the free end of a built wall, one skirts a placed obstacle. Their routes are laid out here as points, and a
// NavigationSystem in a world of its own answers a route past the tree and which placed obstacles are in its mesh.

#include "CollisionSystem.h"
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
#include <ecs/PlaceRounding.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/MadeUpGround.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace ecs {
	namespace {

		constexpr const char* kTreeDefName = "Test_SceneRect";
		// Padded by nav's 50 mm, the box's corners are half a metre out.
		constexpr float		  kTreeHalfExtent = 0.45F;
		constexpr float		  kTickSeconds = 0.05F;
		constexpr int		  kTicks = 160;

		// The scene, in metres from its origin, which is the tree's middle: its box lies square to north there, and near a pole
		// north a few metres off is another way.
		constexpr glm::vec2 kPasserWest{-18.0F, 0.0F};
		constexpr glm::vec2 kPasserEast{-7.0F, 0.0F};
		constexpr float		kPassLane = 0.4F; // each heads for the other's start, this far to his right of it
		constexpr glm::vec2 kWallNorth{-6.0F, -3.0F};
		constexpr glm::vec2 kWallSouth{-6.0F, 3.0F};
		const std::vector<glm::vec2> kRoundTheWall{{-8.0F, 2.5F}, {-6.0F, 3.25F}, {-4.0F, 2.5F}}; // cuts the wall's free end
		constexpr glm::vec2			 kTree{0.0F, 0.0F};
		// Onto the tree's padded box from the south, then east along a line through its south side.
		const std::vector<glm::vec2> kPastTheTree{{0.0F, 1.5F}, {0.0F, 0.4F}, {2.0F, 0.4F}};
		// A route asked of nav through the tree, shorter by its south.
		constexpr glm::vec2 kRouteWest{-3.0F, 0.1F};
		constexpr glm::vec2 kRouteEast{3.0F, 0.1F};

		// Where each mover was after every tick, in metres from the origin.
		struct Trace {
			std::vector<glm::dvec2>	   positions;
			std::vector<glm::dvec2>	   roundTheWall;
			std::vector<glm::dvec2>	   pastTheTree;
			double					   closestPass = 1.0e9;
			std::vector<glm::dvec2>	   route; // nav's answer past the tree
		};

		Trace playScene(const world::test::TestPlace& place) {
			const world::test::TestPoints at{world::test::pointAt(place)};
			const auto					  point = [&](glm::vec2 meters) { return at(meters.x, meters.y); };

			// The tree, placed in its chunk, and the nav mesh round it, in a world of nav's own.
			assets::AssetRegistry&	   registry = assets::AssetRegistry::Get();
			assets::PlacementExecutor executor(registry);
			{
				assets::SpatialIndex index;
				assets::PlacedEntity tree;
				tree.defName = kTreeDefName;
				tree.offset = assets::ChunkOffset::of(point(kTree));
				index.insert(tree);
				assets::AsyncChunkPlacementResult result{};
				result.coord = point(kTree).chunk();
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
			}
			placeNothingElsewhere(executor, world::test::chunksAround(at.origin.chunk(), 2));
			world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
			ground.stand(at.origin.place(), 150.0);
			placeEveryChunk(ground.keeper());

			World navWorld;
			navWorld.registerSystem<TimeSystem>(testPlanetClock());
			auto& nav = navWorld.registerSystem<NavigationSystem>();
			const EntityID meshAround = navWorld.createEntity();
			setPosition(navWorld, meshAround, point(kTree + glm::vec2{0.1F, 0.05F}));
			navWorld.addComponent<AgentRadius>(meshAround, AgentRadius{});
			nav.setGround(&ground.keeper());
			nav.setPlacementData(&executor);
			nav.finishPendingBuilds();
			EXPECT_FALSE(nav.isValidPosition(point(kTree + glm::vec2{0.0F, 0.1F}))) << "the tree is in nav's mesh";

			Trace trace;
			const nav::RouteTicket ticket = nav.requestRoute(point(kRouteWest), std::array{point(kRouteEast)}, AgentRadius{}.radiusMeters);
			std::optional<NavigationSystem::RouteAnswer> answer;
			const auto									 giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(60);
			while (!answer.has_value() && std::chrono::steady_clock::now() < giveUp) {
				answer = nav.takeRouteAnswer(ticket);
				if (!answer.has_value()) {
					nav.update(kTickSeconds);
					nav.endTick();
				}
			}
			EXPECT_TRUE(answer.has_value() && answer->outcome == nav::RouteOutcome::Routed) << "no route past the tree";
			if (answer.has_value()) {
				for (const world::WorldPoint waypoint : answer->waypoints) {
					trace.route.push_back(world::offsetExact(at.origin, waypoint));
				}
			}

			// The wall, its ends on whole millimetres.
			const world::Frame				wallFrame = world::Frame::at(at.origin);
			const auto						wholeMillimeter = [&](glm::vec2 meters) { return wallFrame.millimeters(point(meters)); };
			construction::ConstructionWorld construction;
			const construction::SegmentCommitResult wall = construction.commitSegment(
				wallFrame, wholeMillimeter(kWallNorth), wholeMillimeter(kWallSouth), "Wood", "Standard",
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
			const EntityID east = spawn(kPasserEast, kPasserWest - glm::vec2{0.0F, kPassLane});
			const EntityID wallRounder = routed(kRoundTheWall);
			const EntityID treeSkirter = routed(kPastTheTree);

			const auto offsetOf = [&](EntityID mover) { return world::offsetExact(at.origin, world.getComponent<Location>(mover)->point); };
			for (int tick = 0; tick < kTicks; ++tick) {
				world.update(kTickSeconds);
				for (const EntityID mover : {west, east, wallRounder, treeSkirter}) {
					trace.positions.push_back(offsetOf(mover));
				}
				trace.roundTheWall.push_back(offsetOf(wallRounder));
				trace.pastTheTree.push_back(offsetOf(treeSkirter));
				trace.closestPass = std::min(trace.closestPass, glm::length(offsetOf(east) - offsetOf(west)));
			}
			return trace;
		}

		class MovementAtEveryPlace : public ::testing::Test {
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

	TEST_F(MovementAtEveryPlace, TheSameSceneMovesTheSame) {
		const Trace base = playScene(world::test::kTestPlaces.front());

		// The scene did what it is here for: the passers kept their radii apart, the wall's free end and the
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
		EXPECT_GT(base.pastTheTree.back().x, 1.8) << "the mover didn't get past the tree";
		EXPECT_GE(base.route.size(), 3U) << "the route didn't turn round the tree";

		const auto farthestApart = [](const std::vector<glm::dvec2>& these, const std::vector<glm::dvec2>& those) {
			double most = 0.0;
			for (std::size_t index = 0; index < std::min(these.size(), those.size()); ++index) {
				most = std::max(most, glm::distance(these[index], those[index]));
			}
			return most;
		};
		// A mover's place follows from his own, his waypoint's, and that of what he slides along, each on its own whole
		// millimetres at each place.
		constexpr double kSlidingMeters = 3.0 * test::kPlaceRoundingMeters;
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place.name);
			const Trace there = &place == &world::test::kTestPlaces.front() ? base : playScene(place);
			ASSERT_EQ(there.positions.size(), base.positions.size());
			ASSERT_EQ(there.route.size(), base.route.size());
			EXPECT_LE(farthestApart(there.positions, base.positions), kSlidingMeters);
			EXPECT_LE(farthestApart(there.route, base.route), test::kPlaceRoundingMeters);
		}
	}

} // namespace ecs
