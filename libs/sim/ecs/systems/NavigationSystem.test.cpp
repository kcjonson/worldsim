#include "NavigationSystem.h"
#include <construction/ConstructionPoints.test.h>

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "CollisionSystem.h"
#include "DoorSystem.h"
#include "MovementSystem.h"
#include "PhysicsSystem.h"
#include "PlayerVisibilitySystem.h"
#include "MeshBand.test.h"
#include "OpenLand.test.h"
#include "PlacedNothing.test.h"
#include "ShippedPriorityConfig.test.h"
#include "PlacedObstacleCollisionSystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"
#include "WallCollisionSystem.h"
#include "WayLook.h"
#include "../ColonyMembership.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/ResourceStack.h"
#include "../components/Packaged.h"
#include "../ShippedConfig.test.h"
#include "../components/Needs.h"
#include "../components/SourceReachMemo.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "../AnimalKeys.test.h"
#include "../components/WildAnimal.h"

#include <ecs/EntityPosition.h>
#include <ecs/NearPlaces.test.h>
#include <ecs/RouteMeters.test.h>
#include <assets/RecipeRegistry.h>

#include "nav/NavInputBuilder.h"
#include "nav/globe/NavFeed.h"
#include "nav/globe/NavOutlines.h"
#include "nav/globe/RouteQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>

#include <globe/Frame.h>
#include <globe/PatchableMesh.h>
#include <globe/PathQuery.h>
#include <predicates/Predicates.h>
#include <visibility/SightClip.h>
#include <vision/SightHeight.h>

#include <world/chunk/HoldKind.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/MadeUpGround.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <ecs/TestPlanetClock.test.h>

using ecs::test::fromLanding;
using ecs::test::isNear;
using ecs::test::kLanding;
using ecs::test::kPlaceRoundingMeters;
using ecs::testing::openLand;

using namespace ecs;
using construction::ConstructionWorld;
using construction::DoorSetting;
using construction::FoundationState;
using construction::kInvalidFoundation;
using construction::kInvalidOpening;
using construction::OpeningId;
using construction::SegmentCommitResult;
using construction::SegmentId;
using assets::AssetDefinition;
using assets::AssetRegistry;
using assets::CollisionShapeType;
using assets::ConstructionRegistry;
using assets::PlacedEntity;
using assets::PlacementExecutor;
using assets::SpatialIndex;
using world::ChunkCoordinate;
using geometry::Vec2i64;
using geometry::globe::PatchableMesh;
using geometry::globe::Place;
using world::globe::GroundKeeper;
using world::globe::GroundScope;
using world::globe::test_support::MadeUpGround;

namespace {

	// Millimetres from the landing.
	Vec2i64 mm(glm::vec2 meters) { return construction::test::landingFrame().millimeters(kLanding + meters); }

	glm::vec2 metersOf(const Place& place) { return world::offset(kLanding, world::WorldPoint(place)); }

	std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	// Build a built wall segment (every created sub-segment marked Built).
	SegmentId buildWall(ConstructionWorld& cw, Vec2i64 a, Vec2i64 b) {
		SegmentCommitResult r = cw.commitSegment(construction::test::landingFrame(), a, b, "Wood", "Standard", kInvalidFoundation, cw.version());
		EXPECT_TRUE(r.ok());
		for (SegmentId id : r.createdSegments) {
			cw.setSegmentState(id, FoundationState::Built);
		}
		return r.id;
	}

	// A 4x3 m room of built walls; the north wall hosts an opening at t=0.5 when
	// requested. Returns the north wall's segment id so callers can mutate it later.
	SegmentId buildRoom(ConstructionWorld& cw, bool withOpening, bool pathableOpening) {
		SegmentId north = buildWall(cw, {0, 0}, {4000, 0});
		buildWall(cw, {4000, 0}, {4000, 3000});
		buildWall(cw, {4000, 3000}, {0, 3000});
		buildWall(cw, {0, 3000}, {0, 0});
		if (withOpening) {
			OpeningId op = cw.addOpening(north, 0.5F, pathableOpening ? "Door" : "Window", "Wood", "Regular");
			EXPECT_NE(op, kInvalidOpening);
			EXPECT_TRUE(cw.setOpeningState(op, FoundationState::Built));
		}
		return north;
	}

	// Ground the nav mesh holds clear: on it, and neither water nor an obstacle in it (what isValidPosition
	// reads), straight from the mesh.
	struct LandedSpawn {
		glm::vec2			   center;
		std::vector<glm::vec2> points;
	};

	LandedSpawn spawnFromLanding(const NavigationSystem::GroupSpawn& spawn) {
		return {world::offset(kLanding, spawn.center), test::metersFromLanding(spawn.points)};
	}

	std::vector<glm::vec2> standsFromLanding(const WorldStandPoints& stands) {
		std::vector<glm::vec2> meters;
		for (std::size_t index = 0; index < stands.size(); ++index) {
			meters.push_back(world::offset(kLanding, stands[index]));
		}
		return meters;
	}

	bool meshClear(const NavigationSystem& sys, glm::vec2 meters) {
		const PatchableMesh& mesh = sys.navMesh();
		const std::int32_t					tri	 = mesh.locate((kLanding + meters).place());
		return tri >= 0 && geometry::nav::terrainTraversable(mesh.triangles()[static_cast<std::size_t>(tri)]);
	}

	// A placed obstacle stands at `meters` in the mesh: on meshed ground, and not clear there. Off the
	// mesh reads false, so ground no mover has meshed never reads as holding one.
	bool obstacleMeshed(const NavigationSystem& sys, glm::vec2 meters) { return sys.inSimArea(kLanding + meters) && !meshClear(sys, meters); }

	// What a mover at `at` sees, the disc of `sight` round him, lies in meshed ground: where he stands
	// and his sight's edge, sampled at four times a limit's sides.
	::testing::AssertionResult sightMeshed(const NavigationSystem& sys, glm::vec2 at, float sight) {
		constexpr std::size_t kSamples = 64;
		if (!sys.inSimArea(kLanding + at)) {
			return ::testing::AssertionFailure() << "he stands off the mesh at (" << at.x << ", " << at.y << ")";
		}
		for (std::size_t k = 0; k < kSamples; ++k) {
			const float		angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(k) / static_cast<float>(kSamples);
			const glm::vec2 seen  = at + sight * glm::vec2{std::cos(angle), std::sin(angle)};
			if (!sys.inSimArea(kLanding + seen)) {
				return ::testing::AssertionFailure() << "from (" << at.x << ", " << at.y << ") he sees (" << seen.x << ", " << seen.y << "), off the mesh";
			}
		}
		return ::testing::AssertionSuccess();
	}

	// A built wall stands at `meters` in the mesh.
	bool wallAt(const NavigationSystem& sys, glm::vec2 meters) {
		const PatchableMesh& mesh = sys.navMesh();
		const std::int32_t					tri	 = mesh.locate((kLanding + meters).place());
		return tri >= 0 && mesh.triangles()[static_cast<std::size_t>(tri)].faceBlocker > 0;
	}

	// The mesh passes its full consistency check.
	void expectMeshValid(const NavigationSystem& sys) {
		EXPECT_EQ(sys.navMesh().validate(), "") << "nav mesh";
	}

	// Settle, then check the mesh.
	void settle(NavigationSystem& sys) {
		sys.finishPendingBuilds();
		expectMeshValid(sys);
	}

	// One budgeted tick of the world (the update, then the job its endTick hands over), then check
	// both meshes.
	void step(World& world, const NavigationSystem& sys) {
		world.update(0.016F);
		expectMeshValid(sys);
	}

	// Standard query endpoints: just outside the north wall, and room center.
	const glm::vec2 kOutside{2.0F, -1.0F};
	const glm::vec2 kInside{2.0F, 1.5F};
	constexpr float kAgentRadius = 0.3F; // 0.3 m radius fits the 0.9 m door
	constexpr nav::globe::NavFeedBudget kBudget{};
	constexpr float						kSightBufferMeters = static_cast<float>(nav::globe::NavFeed::kSightBufferMeters);
	constexpr float						kRetakeStepMeters = static_cast<float>(nav::globe::NavFeed::kRetakeStepMeters);
	// How far from where a mover of range `meters` stands the ground he brings in goes at most.
	float groundReach(float meters) { return static_cast<float>(nav::globe::reachOfGroundRound(meters)); }
	// A colonist's R: his limit holds the disc of this round where he stands.
	constexpr float kColonistRange = kDefaultSightRadius + kSightBufferMeters;

	// Far beyond all ground the fixtures make.
	const glm::vec2 kUnmeshed{5000.0F, 5000.0F};

	// Ground made up round the landing with water of the test's own, all of it placed.
	struct WateredGround {
		MadeUpGround made{world::WorldGrid::active().planet()};

		explicit WateredGround(const std::function<void(MadeUpGround&)>& pour, double meters = 600.0, glm::vec2 middle = {0.0F, 0.0F}) {
			pour(made);
			made.stand((kLanding + middle).place(), meters);
			placeEveryChunk(made.keeper());
		}
	};

	// Which way east at `from` goes at a point so many metres off, in radians south of east there: near a pole they are apart.
	double eastOf(const world::WorldPoint& from, glm::dvec2 meters) {
		const glm::dvec2 onward = world::offsetExact(from + meters, from + (meters + glm::dvec2{50.0, 0.0}));
		return std::atan2(onward.y, onward.x);
	}

	// A square pond, by its middle.
	world::globe::test_support::LakeArgs pondRound(const world::WorldPoint& from, glm::dvec2 middle, double sideMeters) {
		const glm::dvec2 shore = middle + glm::dvec2{0.0, 0.5 * sideMeters};
		return {.shore = (from + shore).place(), .heading = eastOf(from, shore), .shoreMeters = sideMeters, .acrossMeters = sideMeters};
	}

	// A stretch of river along an east-west line.
	constexpr double kRiverStretchMeters = 24.0; // a river is a whole number of these long
	world::globe::test_support::RiverArgs riverAlong(double y, double fromX, double toX, double widthMeters) {
		const glm::dvec2 middle{0.5 * (fromX + toX), y};
		return {
			.planet = world::WorldGrid::active().planet(),
			.middle = (kLanding + middle).place(),
			.lengthMeters = toX - fromX,
			.widthMeters = widthMeters,
			.heading = eastOf(kLanding, middle),
			.winds = false
		};
	}

	// Land with one pond 16 m square, its west shore at x = 32.
	const glm::vec2 kPond{40.0F, 40.0F};
	constexpr float kPondShoreMeters = 8.0F; // from its middle to its nearest shore

	GroundKeeper* pondLand() {
		static WateredGround ground{[](MadeUpGround& made) { made.addLake(pondRound(kLanding, kPond, 2.0 * kPondShoreMeters)); }};
		return &ground.made.keeper();
	}

	// Ground there only as long as somebody holds it: a mover, or the camera. Made before the world whose movers hold it.
	struct HeldGround {
		MadeUpGround							made{world::WorldGrid::active().planet()};
		std::optional<GroundKeeper::HoldId>		camera;

		GroundKeeper& keeper() { return made.keeper(); }

		void look(glm::vec2 at, double meters = 200.0) {
			world::globe::GroundAsk ask{.kind = world::HoldKind::View, .outline = {(kLanding + at).place()}, .takeMeters = meters, .keepMeters = meters};
			if (camera) {
				keeper().move(*camera, std::move(ask));
			} else {
				camera = keeper().hold(std::move(ask));
			}
		}

		// All that is held made and placed.
		void load() {
			keeper().finish();
			placeEveryChunk(keeper());
		}

		bool isThere(glm::vec2 at, GroundScope scope = GroundScope::All) { return keeper().groundAt((kLanding + at).place(), scope) != nullptr; }
	};

	// A blocking obstacle definition with a square collider of the given half extent.
	void registerObstacle(const std::string& defName, float halfExtent) {
		AssetDefinition obstacle;
		obstacle.defName					 = defName;
		obstacle.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {halfExtent, halfExtent}});
		AssetRegistry::Get().registerTestDefinition(obstacle);
	}

	// Stores `positions` as placed entities of `defName`, each in its own chunk's index; every other fixture chunk
	// with no index yet is placed with nothing (placeNothingElsewhere).
	void placeObstacles(PlacementExecutor& executor, const std::string& defName,
					const std::vector<glm::vec2>& positions) {
		std::unordered_map<ChunkCoordinate, assets::AsyncChunkPlacementResult> byChunk;
		for (const glm::vec2 p : positions) {
			// Filed in the chunk the point is in, to the nanometre: a ring's obstacle a micrometre west of a chunk
			// border is the western chunk's.
			const world::WorldPoint point = kLanding + p;
			const ChunkCoordinate	coord = point.chunk();
			auto&					r	  = byChunk.try_emplace(coord, assets::AsyncChunkPlacementResult{.coord = coord}).first->second;
			PlacedEntity e;
			e.defName  = defName;
			e.offset   = assets::ChunkOffset::of(point);
			r.spatialIndex.insert(e);
		}
		for (auto& [coord, result] : byChunk) {
			executor.storeChunkResult(std::move(result));
		}
		placeNothingElsewhere(executor);
	}

	// A still mover at `center` whose limit holds the disc of `rangeMeters` round it, so the ground and
	// placed obstacles there are meshed. It is not a colonist: nothing but nav acts on it.
	EntityID meshDisc(World& world, glm::vec2 center, float rangeMeters) {
		const EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + center);
		world.addComponent<AgentRadius>(e, AgentRadius{});
		Memory memory;
		memory.sightRadius = std::max(0.0F, rangeMeters - kSightBufferMeters);
		world.addComponent<Memory>(e, std::move(memory));
		return e;
	}

	// A still mover whose limit holds the square of `halfExtentMeters` round `center`.
	EntityID meshAround(World& world, glm::vec2 center, float halfExtentMeters) { return meshDisc(world, center, halfExtentMeters * 1.4143F); }

	// The ground a test with walls or things about the landing stands on.
	constexpr glm::vec2 kAreaCentre{100.0F, 100.0F};
	constexpr float		kAreaRangeMeters = 300.0F;

	class NavigationSystemTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder()));
			ASSERT_TRUE(loadShippedPriorityConfig());
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		// Placement with no placed obstacles, for a test that meshes chunks and places nothing itself.
		void wireEmptyPlacement(NavigationSystem& sys) { sys.setPlacementData(&emptyPlacement.executor); }

		// Open land, meshed about by one still mover.
		void wireArea(World& world, NavigationSystem& sys) {
			sys.setGround(openLand());
			wireEmptyPlacement(sys);
			meshDisc(world, kAreaCentre, kAreaRangeMeters);
		}

		void wirePondLand(World& world, NavigationSystem& sys, ConstructionWorld& cw) {
			sys.setGround(pondLand());
			wireEmptyPlacement(sys);
			meshAround(world, {0.0F, 0.0F}, 60.0F);
			sys.setConstructionWorld(&cw);
		}

		EmptyPlacement emptyPlacement;
	};

	EntityID addColonist(World& world, glm::vec2 at, const char* name) {
		const EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + at);
		world.addComponent<Colonist>(e, Colonist{name});
		joinColony(world, e);
		world.addComponent<Task>(e, Task{});
		world.addComponent<AgentRadius>(e, AgentRadius{});
		return e;
	}

	// The route by ticket from `from` to `to`, ticking nav alone (nobody moves) until it is answered:
	// its waypoints when routed, else none.
	std::optional<std::vector<glm::vec2>> routeBetween(NavigationSystem& sys, glm::vec2 from, glm::vec2 to,
													   const geometry::nav::BeliefFilter& belief = {}, float radius = kAgentRadius) {
		constexpr int		   kLimit = 600;
		const nav::RouteTicket ticket = test::requestRouteMeters(sys, from, std::array{to}, radius, belief);
		for (int i = 0; i < kLimit; ++i) {
			if (std::optional<NavigationSystem::RouteAnswer> answer = sys.takeRouteAnswer(ticket)) {
				if (answer->outcome != nav::RouteOutcome::Routed) {
					return std::nullopt;
				}
				return test::metersFromLanding(answer->waypoints);
			}
			sys.update(0.016F);
			sys.endTick();
		}
		ADD_FAILURE() << "no answer in " << kLimit << " ticks";
		sys.cancelRoute(ticket);
		return std::nullopt;
	}

} // namespace

// Before any mesh is built there is no route and no known way.
TEST_F(NavigationSystemTest, NoMeshBeforeBuildReturnsNullopt) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();

	EXPECT_FALSE(sys.hasMesh());
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside).has_value());
	EXPECT_FALSE(sys.connected(kLanding + kOutside, kLanding + kInside));
}

// update() with nothing wired is a safe no-op, and a query still returns nullopt.
TEST_F(NavigationSystemTest, UnwiredUpdateIsNoOp) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();

	for (int i = 0; i < 10; ++i) {
		world.update(0.016F);
	}
	EXPECT_FALSE(sys.hasMesh());
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside).has_value());
}

// A path from outside to inside succeeds THROUGH a built door.
TEST_F(NavigationSystemTest, PathThroughDoorSucceeds) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);

	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";

	std::optional<std::vector<glm::vec2>> path = routeBetween(sys, kOutside, kInside);
	ASSERT_TRUE(path.has_value());
	EXPECT_GE(path->size(), 2u);
	EXPECT_TRUE(sys.connected(kLanding + kOutside, kLanding + kInside));
}

// A window (non-pathable opening) leaves the wall solid: no path.
TEST_F(NavigationSystemTest, WindowBlocksPath) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/false);

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);

	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside).has_value());
}

// No opening at all also blocks the path.
TEST_F(NavigationSystemTest, NoOpeningBlocksPath) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/false, /*pathableOpening=*/false);

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);

	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside).has_value());
}

// Open ground routes; a closed room built over the goal blocks it on the next tick; a door
// cut in the north wall opens it again on the tick after that.
TEST_F(NavigationSystemTest, WallBuiltBlocksAndDoorOpens) {
	ConstructionWorld cw;

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(routeBetween(sys, kOutside, kInside).has_value()) << "open ground routes";

	const SegmentId north = buildRoom(cw, /*withOpening=*/false, /*pathableOpening=*/false);
	step(world, sys);
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside).has_value()) << "the walls block in the tick they are seen";

	const OpeningId op = cw.addOpening(north, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(op, kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(op, FoundationState::Built));
	step(world, sys);
	EXPECT_TRUE(routeBetween(sys, kOutside, kInside).has_value()) << "the door opens the room";
}

// An open (door) room is pathable; setting the door back to Blueprint makes the band solid
// again and re-seals the room.
TEST_F(NavigationSystemTest, RebuildSealsRoomWhenDoorRemoved) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);

	settle(sys);
	ASSERT_TRUE(routeBetween(sys, kOutside, kInside).has_value()) << "door room should be pathable";

	const std::uint64_t before = cw.version();
	ASSERT_FALSE(cw.openings().empty());
	for (const auto& op : cw.openings()) {
		ASSERT_TRUE(cw.setOpeningState(op.id, FoundationState::Blueprint));
	}
	ASSERT_NE(cw.version(), before);

	settle(sys);
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside).has_value()) << "blueprinting the door never re-sealed the room";
}

namespace {
	// Where a route crosses the line y = 0, by x.
	std::vector<float> crossingsOfNorthWall(const std::vector<glm::vec2>& route) {
		std::vector<float> crossings;
		for (std::size_t i = 1; i < route.size(); ++i) {
			const glm::vec2 from = route[i - 1];
			const glm::vec2 to	 = route[i];
			if ((from.y < 0.0F) != (to.y < 0.0F)) {
				crossings.push_back(from.x + (to.x - from.x) * (0.0F - from.y) / (to.y - from.y));
			}
		}
		return crossings;
	}
} // namespace

// A door beside a corner: routes in pass through the door, even from beside the solid flank
// between it and the corner, which stays wall in the mesh as the corner does.
TEST_F(NavigationSystemTest, DoorBesideCornerRoutesThroughDoorNotFlanks) {
	ConstructionWorld cw;
	const SegmentId north = buildRoom(cw, /*withOpening=*/false, /*pathableOpening=*/false);
	// The gap spans 0.35 to 1.25 m along the north wall, 0.25 m past the corner's 0.1 m trim.
	const OpeningId op = cw.addOpening(north, 0.2F, "Door", "Wood", "Regular");
	ASSERT_NE(op, kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(op, FoundationState::Built));

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);

	for (const glm::vec2 from : {glm::vec2{0.8F, -1.0F}, glm::vec2{0.15F, -1.0F}, glm::vec2{3.0F, -1.0F}}) {
		SCOPED_TRACE(::testing::Message() << "from (" << from.x << ", " << from.y << ")");
		const std::optional<std::vector<glm::vec2>> route = routeBetween(sys, from, {0.6F, 1.5F});
		ASSERT_TRUE(route.has_value());
		std::vector<glm::vec2> walked{from};
		walked.insert(walked.end(), route->begin(), route->end());
		const std::vector<float> crossings = crossingsOfNorthWall(walked);
		ASSERT_EQ(crossings.size(), 1u);
		EXPECT_GE(crossings.front(), 0.35F + kAgentRadius - 0.01F);
		EXPECT_LE(crossings.front(), 1.25F - kAgentRadius + 0.01F);
	}
	for (const glm::vec2 wall :
		 {glm::vec2{-0.05F, -0.05F}, glm::vec2{0.05F, 0.0F}, glm::vec2{0.2F, 0.0F}, glm::vec2{0.3F, 0.05F}, glm::vec2{2.5F, 0.0F}}) {
		EXPECT_TRUE(wallAt(sys, wall)) << "(" << wall.x << ", " << wall.y << ")";
	}
}

// Walls some corner of has no room, elsewhere in the world, leave a room's corners whole and
// its door open.
TEST_F(NavigationSystemTest, AJoinWithNoRoomElsewhereKeepsRoomCornersAndDoor) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);
	// Two sharp corners round a 50 mm wall, too short for them.
	const std::array<std::pair<Vec2i64, Vec2i64>, 3> tooShort = {
		std::pair<Vec2i64, Vec2i64>{{19000, 500}, {20000, 0}}, {{20000, 0}, {20050, 0}}, {{20050, 0}, {21050, 500}}};
	for (const auto& [a, b] : tooShort) {
		const SegmentCommitResult result = cw.commitSegment(construction::test::landingFrame(), a, b, "Wood", "Heavy", kInvalidFoundation, cw.version());
		ASSERT_TRUE(result.ok());
		for (const SegmentId id : result.createdSegments) {
			cw.setSegmentState(id, FoundationState::Built);
		}
	}

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);

	EXPECT_TRUE(routeBetween(sys, kOutside, kInside).has_value()) << "the door opens the room";
	// Just outside each corner's centrelines, where only the corner's junction covers the wall.
	for (const glm::vec2 corner : {glm::vec2{-0.05F, -0.05F}, glm::vec2{4.05F, -0.05F}, glm::vec2{4.05F, 3.05F}, glm::vec2{-0.05F, 3.05F}}) {
		EXPECT_TRUE(wallAt(sys, corner)) << "(" << corner.x << ", " << corner.y << ")";
	}
}

// Pumping update() before anything is wired latches nothing; once wired the meshes build.
TEST_F(NavigationSystemTest, ConstructionWorldWiredAfterUpdatesStillBuilds) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();

	for (int i = 0; i < 10; ++i) {
		world.update(0.016F);
	}
	ASSERT_FALSE(sys.hasMesh());

	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built after deferred wiring";
	EXPECT_TRUE(routeBetween(sys, kOutside, kInside).has_value());
}

// --- Belief-filtered queries -------------------------------------------------
//
// Belief is applied at query time against the one truth mesh. A colonist that knows nothing
// routes optimistically (unseen walls absent); one that knows the enclosing walls (but not a
// door) is blocked.

namespace {
	std::unordered_set<std::uint64_t> allSegmentIds(const ConstructionWorld& cw) {
		std::unordered_set<std::uint64_t> ids;
		for (const auto& seg : cw.segments()) {
			ids.insert(static_cast<std::uint64_t>(seg.id));
		}
		return ids;
	}
} // namespace

TEST_F(NavigationSystemTest, BeliefFilterGatesQueryVsTruth) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";

	EXPECT_TRUE(routeBetween(sys, kOutside, kInside).has_value()) << "truth query should route through the real door";

	const std::unordered_set<std::uint64_t> noSegments;
	const std::unordered_set<std::uint64_t> noOpenings;
	const geometry::nav::BeliefFilter		blindBelief{&noSegments, &noOpenings};
	EXPECT_TRUE(routeBetween(sys, kOutside, kInside, blindBelief).has_value())
		<< "blind belief should optimistically route through the unseen wall";

	const std::unordered_set<std::uint64_t> knownWalls = allSegmentIds(cw);
	const geometry::nav::BeliefFilter		walledBelief{&knownWalls, &noOpenings};
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside, walledBelief).has_value())
		<< "knowing the walls (but not the door) should block the route";

	std::unordered_set<std::uint64_t> knownDoors;
	for (const auto& op : cw.openings()) {
		knownDoors.insert(static_cast<std::uint64_t>(op.id));
	}
	ASSERT_FALSE(knownDoors.empty());
	const geometry::nav::BeliefFilter doorBelief{&knownWalls, &knownDoors};
	EXPECT_TRUE(routeBetween(sys, kOutside, kInside, doorBelief).has_value())
		<< "knowing the walls and the door should route through it";
}

// Two rooms sharing a wall, every outer wall known and no door: neither room has a known way in,
// the T where the shared wall meets the south walls included. Both south walls are then demolished
// and built again where they were, so that T keeps its outline and its vertex and only the walls
// it lists change: the mesh takes the new list, and knowing the rebuilt walls still blocks it.
TEST_F(NavigationSystemTest, JunctionTakesItsRebuiltWalls) {
	ConstructionWorld cw;
	const SegmentId	  firstNorth = buildWall(cw, {0, 0}, {3000, 0});
	buildWall(cw, {3000, 0}, {3000, 5000});
	SegmentId		  firstSouth  = buildWall(cw, {3000, 5000}, {0, 5000});
	const SegmentId	  firstWest	  = buildWall(cw, {0, 5000}, {0, 0});
	const SegmentId	  secondNorth = buildWall(cw, {3000, 0}, {6000, 0});
	const SegmentId	  secondEast  = buildWall(cw, {6000, 0}, {6000, 5000});
	SegmentId		  secondSouth = buildWall(cw, {6000, 5000}, {3000, 5000});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);

	const glm::vec2							outside{4.5F, 7.0F};
	const glm::vec2							inside{4.5F, 2.5F};
	const std::unordered_set<std::uint64_t> noOpenings;
	const std::unordered_set<std::uint64_t> noSegments;
	ASSERT_TRUE(routeBetween(sys, outside, inside, {&noSegments, &noOpenings}).has_value()) << "knowing nothing, the way is open";
	auto outerWalls = [&] { return std::unordered_set<std::uint64_t>{firstNorth, firstSouth, firstWest, secondNorth, secondEast, secondSouth}; };
	const std::unordered_set<std::uint64_t> before = outerWalls();
	EXPECT_FALSE(routeBetween(sys, outside, inside, {&before, &noOpenings}).has_value());

	ASSERT_TRUE(cw.removeSegment(firstSouth));
	ASSERT_TRUE(cw.removeSegment(secondSouth));
	firstSouth	= buildWall(cw, {3000, 5000}, {0, 5000});
	secondSouth = buildWall(cw, {6000, 5000}, {3000, 5000});
	settle(sys);
	const std::unordered_set<std::uint64_t> after = outerWalls();
	ASSERT_NE(after, before);
	EXPECT_FALSE(routeBetween(sys, outside, inside, {&after, &noOpenings}).has_value()) << "the T still lists the old south walls";
}

// A room's north wall is two walls with a plug between them. Demolishing the plug leaves a 0.3 m
// gap between the two walls' ends, wide enough for a 0.1 m disc and not for a colonist's 0.3 m one,
// in truth and to a memory that holds every wall; a memory that holds none routes him through.
TEST_F(NavigationSystemTest, WallGapNarrowerThanAColonistIsRefused) {
	ConstructionWorld cw;
	const SegmentId	  westNorth = buildWall(cw, {0, 0}, {1850, 0});
	const SegmentId	  plug		= buildWall(cw, {1850, 0}, {2150, 0});
	const SegmentId	  eastNorth = buildWall(cw, {2150, 0}, {4000, 0});
	buildWall(cw, {4000, 0}, {4000, 3000});
	buildWall(cw, {4000, 3000}, {0, 3000});
	buildWall(cw, {0, 3000}, {0, 0});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_FALSE(routeBetween(sys, kOutside, kInside, {}, 0.1F).has_value()) << "the plugged room is sealed";

	ASSERT_TRUE(cw.removeSegment(plug));
	settle(sys);
	EXPECT_TRUE(routeBetween(sys, kOutside, kInside, {}, 0.1F).has_value()) << "the gap fits a 0.1 m disc";
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside).has_value()) << "a colonist was routed through a 0.3 m gap";

	Memory knowsEvery;
	for (const std::uint64_t id : allSegmentIds(cw)) {
		knowsEvery.rememberSegment(id);
	}
	ASSERT_TRUE(knowsEvery.knowsSegment(westNorth) && knowsEvery.knowsSegment(eastNorth));
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside, {&knowsEvery.knownSegments, &knowsEvery.knownOpenings}).has_value());
	const Memory knowsNeither;
	EXPECT_TRUE(routeBetween(sys, kOutside, kInside, {&knowsNeither.knownSegments, &knowsNeither.knownOpenings}).has_value());
}

// generation() bumps on the tick that first meshes ground an anchor holds and on every later patch
// there.
TEST_F(NavigationSystemTest, GenerationBumpsOnPatch) {
	ConstructionWorld cw;
	SegmentId		  north = buildRoom(cw, /*withOpening=*/false, /*pathableOpening=*/false);

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	addColonist(world, kOutside, "Anchor");
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);

	EXPECT_EQ(sys.generation(), 0u) << "no mesh yet => generation 0";
	settle(sys);
	const std::uint64_t afterFirst = sys.generation();
	EXPECT_GT(afterFirst, 0u);

	OpeningId op = cw.addOpening(north, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(op, kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(op, FoundationState::Built));
	step(world, sys);
	EXPECT_EQ(sys.generation(), afterFirst + 1) << "one tick of patches, one bump";
	step(world, sys);
	EXPECT_EQ(sys.generation(), afterFirst + 1) << "a tick with nothing to patch leaves it";
}

// --- Placed obstacles ---------------------------------------------------------------------

// A mover meshes the limit holding the disc of R (sight plus kSightBufferMeters) round where it
// stands, so a longer sight distance meshes a larger disc. From x = 8, R = 46 m holds an obstacle 44 m
// off and not one 60 m off; a sight of 70 m (R = 86 m) holds one 80 m off and not one 92 m off.
TEST_F(NavigationSystemTest, MoverWithLongerSightMeshesALargerDisc) {
	ASSERT_EQ(kDefaultSightRadius + kSightBufferMeters, 46.0F);
	registerObstacle("Test_NavSightObstacle", 0.4F);
	const glm::vec2 inDefault{52.0F, 8.0F};
	const glm::vec2 pastDefault{68.0F, 8.0F};
	const glm::vec2 inLong{88.0F, 8.0F};
	const glm::vec2 pastLong{100.0F, 8.0F};

	auto meshedWithSight = [&](float sight) {
		PlacementExecutor					executor(AssetRegistry::Get());
		placeObstacles(executor, "Test_NavSightObstacle", {inDefault, pastDefault, inLong, pastLong});
		ConstructionWorld cw;
		World			  world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		NavigationSystem& sys = world.registerSystem<NavigationSystem>();
		sys.setGround(openLand());
		sys.setPlacementData(&executor);
		sys.setConstructionWorld(&cw);
		const EntityID mover = addColonist(world, {8.0F, 8.0F}, "Lookout");
		Memory		   memory;
		memory.sightRadius = sight;
		world.addComponent<Memory>(mover, std::move(memory));
		settle(sys);
		std::vector<bool> in;
		for (const glm::vec2 t : {inDefault, pastDefault, inLong, pastLong}) {
			in.push_back(obstacleMeshed(sys, t));
		}
		return in;
	};
	EXPECT_EQ(meshedWithSight(kDefaultSightRadius), (std::vector<bool>{true, false, false, false}));
	EXPECT_EQ(meshedWithSight(70.0F), (std::vector<bool>{true, true, true, false}));
}

namespace {
	// How much a still mover's sight may grow and leave his next limit short of urgent: what he sees
	// stays a step inside his served limit.
	constexpr float kSightGrowthShortOfUrgent =
		kSightBufferMeters - 2.0F * kRetakeStepMeters;
} // namespace

// The placed obstacles of a limit that is not urgent (a still mover's sight grows) enter at most
// NavFeedBudget::obstacles a tick, hanging over unmeshed ground, and the limit's ground goes in with the last
// of them: never ahead of its obstacles.
TEST_F(NavigationSystemTest, PlacedObstaclesEnterWithinTheBudget) {
	registerObstacle("Test_NavBudgetObstacle", 0.3F);
	const glm::vec2	   at{0.0F, 0.0F};
	const float		   ringRadius = kColonistRange + 0.5F * kSightGrowthShortOfUrgent;
	constexpr int	   kObstacles	  = 100;
	std::vector<glm::vec2> obstacles;
	for (int k = 0; k < kObstacles; ++k) {
		const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(k) / static_cast<float>(kObstacles);
		obstacles.push_back(at + ringRadius * glm::vec2{std::cos(angle), std::sin(angle)});
	}
	const glm::vec2 groundPast = at + glm::vec2{ringRadius + 0.25F * kSightGrowthShortOfUrgent, 0.0F};
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavBudgetObstacle", obstacles);

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	const EntityID mover = addColonist(world, at, "Lookout");
	Memory		   memory;
	memory.sightRadius = kDefaultSightRadius;
	world.addComponent<Memory>(mover, std::move(memory));
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	auto inMesh = [&] {
		return static_cast<std::size_t>(std::count_if(obstacles.begin(), obstacles.end(), [&](glm::vec2 t) { return obstacleMeshed(sys, t); }));
	};
	ASSERT_TRUE(sys.inSimArea(kLanding + at));
	ASSERT_EQ(inMesh(), 0U) << "the ring lies past his first limit";
	ASSERT_FALSE(sys.inSimArea(kLanding + groundPast));

	world.getComponent<Memory>(mover)->sightRadius += kSightGrowthShortOfUrgent;
	const std::size_t ticks = (obstacles.size() + kBudget.obstacles - 1) / kBudget.obstacles;
	ASSERT_GT(ticks, 1u);
	for (std::size_t tick = 1; tick < ticks; ++tick) {
		step(world, sys);
		EXPECT_FALSE(sys.inSimArea(kLanding + groundPast)) << "tick " << tick << ": the ground waits for its obstacles";
		EXPECT_LE(inMesh(), tick * kBudget.obstacles) << "tick " << tick;
		EXPECT_TRUE(sys.isBuilding());
	}
	step(world, sys);
	EXPECT_TRUE(sys.inSimArea(kLanding + groundPast));
	EXPECT_EQ(inMesh(), obstacles.size()) << "the ground lands with every obstacle on it";

	settle(sys);
	EXPECT_FALSE(sys.isBuilding());
	EXPECT_EQ(inMesh(), obstacles.size());
}

// A mover that appears on unmeshed ground (a dev spawn) has his limit urgent: its ground and every placed
// obstacle in it are in the mesh after the tick he appears in, outside the budgets, and he walks none
// of his route before it.
TEST_F(NavigationSystemTest, FreshMoverOnUnmeshedGroundStandsUntilHisFirstLimitLands) {
	registerObstacle("Test_NavFreshMoverObstacle", 0.3F);
	const glm::vec2		   at{200.0F, 200.0F};
	std::vector<glm::vec2> obstacles;
	for (int i = -5; i <= 5; ++i) {
		for (int j = -5; j <= 5; ++j) {
			if (i != 0 || j != 0) {
				obstacles.push_back(at + 3.0F * glm::vec2{static_cast<float>(i), static_cast<float>(j)});
			}
		}
	}
	ASSERT_GT(obstacles.size(), kBudget.obstacles);
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavFreshMoverObstacle", obstacles);

	ConstructionWorld cw;
	World			  world;
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	world.registerSystem<TimeSystem>(testPlanetClock());
	world.registerSystem<MovementSystem>();
	world.registerSystem<PhysicsSystem>();
	const EntityID mover = world.createEntity();
	ecs::setPosition(world, mover, kLanding + at);
	world.addComponent<AgentRadius>(mover, AgentRadius{});
	world.addComponent<Velocity>(mover, Velocity{{0.0F, 0.0F}});
	world.addComponent<MovementTarget>(mover, MovementTarget{kLanding + (at + glm::vec2{1.5F, 0.0F}), 2.0F, true});
	NavPath route;
	route.waypoints = test::pointsFromLanding({at, at + glm::vec2{1.5F, 0.0F}});
	route.current	= 1;
	route.valid		= true;
	world.addComponent<NavPath>(mover, std::move(route));
	ASSERT_FALSE(sys.inSimArea(kLanding + at));

	step(world, sys);
	EXPECT_TRUE(isNear(world::offset(kLanding, world.getComponent<ecs::Location>(mover)->point), at)) << "he walked before his ground was in";
	EXPECT_TRUE(sightMeshed(sys, at, kDefaultSightRadius));
	for (const glm::vec2 t : obstacles) {
		EXPECT_TRUE(obstacleMeshed(sys, t)) << "(" << t.x << ", " << t.y << ") is not in with his ground";
	}

	step(world, sys);
	EXPECT_NE(world::offset(kLanding, world.getComponent<ecs::Location>(mover)->point), at) << "he stands once his ground is in";
}

// Placement finishing late never leaves meshed ground without its obstacles: a limit whose chunks have
// no placement yet does not land, and once placement arrives it lands with every obstacle of its
// disc in the mesh.
TEST_F(NavigationSystemTest, LatePlacementBringsItsObstaclesIn) {
	registerObstacle("Test_NavLatePlaceObstacle", 0.4F);
	PlacementExecutor					executor(AssetRegistry::Get());

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	addColonist(world, {0.0F, 0.0F}, "Lookout");
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	const glm::vec2 obstacleAt{10.0F, 10.0F};
	EXPECT_FALSE(sys.hasMesh()) << "no ground before its placement";
	EXPECT_FALSE(sys.inSimArea(kLanding + obstacleAt));

	placeObstacles(executor, "Test_NavLatePlaceObstacle", {obstacleAt});
	settle(sys);
	EXPECT_TRUE(sys.inSimArea(kLanding + (obstacleAt + glm::vec2{2.0F, 0.0F})));
	EXPECT_TRUE(obstacleMeshed(sys, obstacleAt)) << "the late obstacle landed with its ground";
}

// A footprint over an obstacle is buildable (the obstacle is cleared, not built round) while the nav mesh
// carves it.
TEST_F(NavigationSystemTest, FootprintOverObstacleIsBuildableButNotOnMesh) {
	registerObstacle("Test_NavBuildableObstacle", 0.4F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						obstacleAt{10.0F, 10.0F};
	placeObstacles(executor, "Test_NavBuildableObstacle", {obstacleAt});

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "initial navmesh never built";

	const std::vector<glm::vec2> footprint{
		{obstacleAt.x - 0.3F, obstacleAt.y - 0.3F},
		{obstacleAt.x + 0.3F, obstacleAt.y - 0.3F},
		{obstacleAt.x + 0.3F, obstacleAt.y + 0.3F},
		{obstacleAt.x - 0.3F, obstacleAt.y + 0.3F},
	};
	EXPECT_FALSE(sys.isAreaBuildableNow(test::pointsFromLanding(footprint))) << "the nav mesh carves the obstacle";
	EXPECT_EQ(sys.areaOnceCleared(test::pointsFromLanding(footprint)), Buildability::Buildable) << "the obstacle is clearable, not a blocker";
	EXPECT_TRUE(sys.isPointBuildableOnceCleared(kLanding + obstacleAt));
}

// An obstacle in a room's doorway seals it for a route; felling it opens the doorway again and patches only
// around the obstacle: every triangle more than 10 m from it keeps its id and its corners.
TEST_F(NavigationSystemTest, FelledObstaclePatchesOnlyItsHole) {
	registerObstacle("Test_NavFellObstacle", 0.45F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						obstacleAt{2.0F, 0.65F}; // just inside the 0.9 m door at x = 2
	placeObstacles(executor, "Test_NavFellObstacle", {obstacleAt, {30.0F, 30.0F}});

	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	EXPECT_FALSE(routeBetween(sys, kOutside, kInside).has_value()) << "a route went through the obstacle in the doorway";

	struct Kept {
		std::int32_t			   id;
		std::array<Place, 3>	   corners{Place{0, 0, 0}, Place{0, 0, 0}, Place{0, 0, 0}};
	};
	const PatchableMesh& mesh = sys.navMesh();
	std::vector<Kept>					far;
	for (std::int32_t t = 0; t < static_cast<std::int32_t>(mesh.triangles().size()); ++t) {
		if (!mesh.triangleLive(t)) {
			continue;
		}
		Kept k{.id = t};
		bool near = false;
		for (int i = 0; i < 3; ++i) {
			k.corners[i] = mesh.vertices()[mesh.triangles()[static_cast<std::size_t>(t)].v[i]];
			near		 = near || glm::distance(metersOf(k.corners[i]), obstacleAt) < 10.0F;
		}
		if (!near) {
			far.push_back(k);
		}
	}
	ASSERT_GT(far.size(), 10u);

	ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(obstacleAt.x, obstacleAt.y)).chunk(), kLanding + obstacleAt, "Test_NavFellObstacle"));
	step(world, sys);
	EXPECT_FALSE(sys.isBuilding());
	EXPECT_TRUE(meshClear(sys, obstacleAt)) << "the obstacle's ground is walkable";
	EXPECT_TRUE(routeBetween(sys, kOutside, kInside).has_value()) << "the doorway is still shut";
	EXPECT_FALSE(meshClear(sys, {30.0F, 30.0F})) << "the other obstacle stays";
	for (const Kept& k : far) {
		ASSERT_TRUE(mesh.triangleLive(k.id)) << "triangle " << k.id;
		for (int i = 0; i < 3; ++i) {
			EXPECT_EQ(mesh.vertices()[mesh.triangles()[static_cast<std::size_t>(k.id)].v[i]], k.corners[i]) << "triangle " << k.id;
		}
	}
}

// An obstacle patch (an obstacle felled) leaves generation(); a wall moves it.
TEST_F(NavigationSystemTest, GenerationIgnoresObstaclePatches) {
	registerObstacle("Test_NavReachKeyObstacle", 0.4F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						obstacleAt{10.0F, 10.0F};
	placeObstacles(executor, "Test_NavReachKeyObstacle", {obstacleAt});

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	addColonist(world, {0.0F, 0.0F}, "Anchor");
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	const std::uint64_t generation = sys.generation();

	ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(obstacleAt.x, obstacleAt.y)).chunk(), kLanding + obstacleAt, "Test_NavReachKeyObstacle"));
	step(world, sys);
	ASSERT_TRUE(meshClear(sys, obstacleAt)) << "the felled obstacle was patched out";
	EXPECT_EQ(sys.generation(), generation) << "an obstacle patch moved the generation";

	buildWall(cw, {20000, 20000}, {22000, 20000});
	step(world, sys);
	EXPECT_NE(sys.generation(), generation) << "a wall moves the generation";
}

// --- The placed occluder index (sight-softening.md 2.4) ---------------------------------------------

namespace {
	// Both procedural, as trees are, so they state no height and count as tall (sight-softening.md 2.2).
	// The tall body's collider, padded, is 1.7 m square, 2.4 m across: opaque. A trunk's is 0.4 m: soft.
	constexpr const char* kSightTallBody = "Test_SightTallBody";
	constexpr const char* kSightTrunk	 = "Test_SightTrunk";
	// Simple defs with a worldHeight: a low rock the size of a BigRock (padded, 1.40 by 1.07 m) and
	// 1.5 m tall, and a padded box 1.1 m square and 2.0 m tall.
	constexpr const char* kSightLowRock = "Test_SightLowRock";
	constexpr const char* kSightTallBox = "Test_SightTallBox";

	void registerSimpleBody(const std::string& defName, glm::vec2 halfExtents, float worldHeight) {
		AssetDefinition body;
		body.defName	 = defName;
		body.assetType	 = assets::AssetType::Simple;
		body.worldHeight = worldHeight;
		body.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = halfExtents});
		AssetRegistry::Get().registerTestDefinition(body);
	}

	void registerSightBodies() {
		registerObstacle(kSightTallBody, 0.8F);
		registerObstacle(kSightTrunk, 0.15F);
		registerSimpleBody(kSightLowRock, {0.65F, 0.485F}, 1.5F);
		registerSimpleBody(kSightTallBox, {0.5F, 0.5F}, 2.0F);
	}

	// Stores each (def, position) as a placed entity, all of one chunk's in one index; every other fixture chunk is
	// placed with nothing.
	void placeMixed(PlacementExecutor& executor,
					const std::vector<std::pair<std::string, glm::vec2>>& entities) {
		std::unordered_map<ChunkCoordinate, assets::AsyncChunkPlacementResult> byChunk;
		for (const auto& [defName, at] : entities) {
			const ChunkCoordinate coord = (kLanding + at).chunk();
			auto&				  result = byChunk.try_emplace(coord, assets::AsyncChunkPlacementResult{.coord = coord}).first->second;
			PlacedEntity entity;
			entity.defName	= defName;
			entity.offset	= assets::ChunkOffset::of(kLanding + at);
			result.spatialIndex.insert(entity);
		}
		for (auto& [coord, result] : byChunk) {
			executor.storeChunkResult(std::move(result));
		}
		placeNothingElsewhere(executor);
	}

	// A still observer: vision reads him, and without AgentRadius nav meshes nothing round him.
	EntityID sightObserver(World& world, glm::vec2 at) {
		const EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + at);
		world.addComponent<Memory>(e, Memory{});
		return e;
	}

	// The forest ranges of a 30 m sight, carried out to the reach a build is made for.
	geometry::SightSideValues reachRanges(const VisionSystem& vision, const world::Frame& eye, std::int64_t reachMm) {
		constexpr std::int64_t	  kSightMm = 30000;
		geometry::SightSideValues ranges = vision.forestRangesAt(eye.globe(), kSightMm);
		for (std::int64_t& range : ranges) {
			range += reachMm - kSightMm;
		}
		return ranges;
	}

	// Whether the observer sees it from where he stood when his sight was built.
	bool inShape(const VisionSystem& vision, EntityID observer, glm::vec2 meters) {
		const std::optional<VisionSystem::SightShape> shape = vision.sightShape(observer);
		return shape.has_value() && shape->holds(shape->center, kLanding + meters);
	}
} // namespace

// Sight has a body for each placed thing in the mesh, with its kind, and for nothing else: not for water, nor for a mover.
// His shape is cut by the opaque tall body and passes the soft trunk and the mover.
TEST_F(NavigationSystemTest, PlacedObstaclesOccludeByKindAndNothingElseDoes) {
	registerSightBodies();
	PlacementExecutor executor(AssetRegistry::Get());
	placeMixed(executor, {{kSightTallBody, {5.0F, 0.0F}}, {kSightTrunk, {0.0F, 5.0F}}});
	WateredGround ground{[](MadeUpGround& made) { made.addLake(pondRound(kLanding, {15.0, -15.0}, 8.0)); }};

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	sys.setGround(&ground.made.keeper());
	sys.setPlacementData(&executor);
	meshAround(world, {0.0F, 0.0F}, 60.0F);
	addColonist(world, {-3.0F, 0.0F}, "In the way");
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	ASSERT_TRUE(obstacleMeshed(sys, {15.0F, -15.0F})) << "the pond is in the mesh";

	world.update(0.016F);
	EXPECT_FALSE(inShape(vision, observer, {9.0F, 0.0F})) << "behind the tall body";
	EXPECT_TRUE(inShape(vision, observer, {4.0F, 0.0F})) << "short of the tall body";
	EXPECT_TRUE(inShape(vision, observer, {0.0F, 9.0F})) << "behind the trunk";
	EXPECT_TRUE(inShape(vision, observer, {-6.0F, 0.0F})) << "behind the mover";
	EXPECT_TRUE(inShape(vision, observer, {17.0F, -17.0F})) << "over the pond";
	const std::optional<VisionSystem::SightBodies> bodies = vision.sightBodies(observer);
	ASSERT_TRUE(bodies.has_value());
	ASSERT_EQ(bodies->all().size(), 2U);
	for (const vision::SightBody& body : bodies->all()) {
		EXPECT_EQ(body.kind, body.defName == kSightTallBody ? vision::BodyKind::Opaque : vision::BodyKind::Soft) << body.defName;
	}
	EXPECT_EQ(bodies->shadowEdges->size(), 2U) << "one shadow edge each side of the tall body";
}

// Felling a tree in an observer's reach changes the serials there and rebuilds his shape; new ground
// meshed with no obstacle on it leaves the shape alone.
TEST_F(NavigationSystemTest, FellingATreeRebuildsSightAndNewGroundDoesNot) {
	registerSightBodies();
	const glm::vec2						tree{3.0F, 4.0F};
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, {{kSightTrunk, tree}});
	ConstructionWorld cw;
	buildWall(cw, {2000, -1000}, {2000, 1000});

	World			  world;
	TimeSystem&		  time	 = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	vision.setConstructionWorld(&cw);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	meshDisc(world, {0.0F, 0.0F}, kColonistRange);
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	world.update(0.016F);
	time.skipTime(600.0); // ten walking seconds: every ring he was told of has arrived
	world.update(0.016F);
	ASSERT_NE(vision.sightShape(observer)->polygon, nullptr) << "the wall puts him on the polygon path";
	ASSERT_EQ(vision.sightBodies(observer)->all().size(), 2U) << "the wall and the tree";
	const std::uint64_t built = vision.polygonBuildCount();

	meshDisc(world, {200.0F, 200.0F}, kColonistRange);
	for (int i = 0; i < 4; ++i) {
		step(world, sys);
	}
	ASSERT_TRUE(sys.inSimArea(fromLanding(200.0F, 200.0F))) << "new ground went in";
	EXPECT_EQ(vision.polygonBuildCount(), built) << "new ground with no obstacle rebuilt his shape";

	ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(tree.x, tree.y)).chunk(), kLanding + tree, kSightTrunk));
	for (int i = 0; i < 3; ++i) {
		step(world, sys);
	}
	// Two observers stand there: he and the still mover that meshed the ground, each rebuilt once.
	EXPECT_EQ(vision.polygonBuildCount(), built + 2) << "the felled tree rebuilds each shape once";
	EXPECT_EQ(vision.sightBodies(observer)->all().size(), 1U);
}

// --- ECS entities with a collider (ColliderEntityIndex) ------------------------------------------------

namespace {
	// A 1 m square collider, padded to 1.1 m square, 1.556 m across: opaque.
	constexpr const char* kSpawnedBox = "Test_SpawnedBox";
	// No collider: changes nothing.
	constexpr const char* kSpawnedRug = "Test_SpawnedRug";

	void registerSpawnables() {
		registerObstacle(kSpawnedBox, 0.5F);
		registerSightBodies();
		AssetDefinition rug;
		rug.defName = kSpawnedRug;
		AssetRegistry::Get().registerTestDefinition(rug);
	}

	// What PlacementSystem::spawnEntity makes: an entity with a position, a turn, and an appearance.
	EntityID spawnThing(World& world, const char* defName, glm::vec2 at) {
		const EntityID entity = world.createEntity();
		ecs::setPosition(world, entity, kLanding + at);
		world.addComponent<Rotation>(entity, Rotation{0.0F});
		world.addComponent<Appearance>(entity, Appearance{defName});
		return entity;
	}

	// The solids nav has told sight of, for a world with no VisionSystem to take them.
	struct SolidsTold {
		std::map<nav::globe::ObstacleKey, NavigationSystem::SolidChange> standing;

		void take(NavigationSystem& sys) {
			for (NavigationSystem::SolidChange& change : sys.takeSolidChanges()) {
				if (change.isIn) {
					standing.insert_or_assign(change.key, std::move(change));
				} else {
					standing.erase(change.key);
				}
			}
		}
	};

	std::ptrdiff_t bodiesOf(const VisionSystem& vision, EntityID observer, vision::BodyKind kind) {
		return std::ranges::count(vision.sightBodies(observer)->all(), kind, &vision::SightBody::kind);
	}
} // namespace

// An entity with a collider spawned inside ground already meshed is carved at once, closes the ground
// under routes, and a route goes round it; sight is told of its outline, and collision sees it in the mesh. One with no collider changes nothing.
TEST_F(NavigationSystemTest, SpawnedColliderEntityInMeshedGroundIsCarvedGoneRoundAndOpaque) {
	registerSpawnables();
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	settle(sys);
	const glm::vec2 boxAt{20.0F, 20.0F};
	ASSERT_TRUE(meshClear(sys, boxAt));
	SolidsTold told;

	spawnThing(world, kSpawnedRug, {30.0F, 30.0F});
	const std::uint64_t quiet = sys.generation();
	step(world, sys);
	step(world, sys);
	EXPECT_TRUE(meshClear(sys, {30.0F, 30.0F})) << "a thing with no collider was carved";
	EXPECT_EQ(sys.generation(), quiet);
	told.take(sys);
	EXPECT_TRUE(told.standing.empty());
	EXPECT_EQ(sys.colliderEntities().size(), 0U);

	const EntityID box = spawnThing(world, kSpawnedBox, boxAt);
	sys.update(0.016F);
	EXPECT_FALSE(sys.placedObstacleInNavMesh(box)) << "gathered, and not before its patch is joined";
	sys.endTick();
	step(world, sys);
	EXPECT_TRUE(sys.placedObstacleInNavMesh(box));
	EXPECT_FALSE(meshClear(sys, boxAt));
	EXPECT_FALSE(meshClear(sys, world::offset(kLanding, fromLanding(20.0F, 20.0F) + glm::vec2{0.54F, 0.54F}))) << "the pad";
	EXPECT_TRUE(meshClear(sys, boxAt + glm::vec2{0.6F, 0.0F}));
	EXPECT_GT(sys.generation(), quiet) << "an obstacle over meshed ground can cross a route";

	told.take(sys);
	ASSERT_EQ(told.standing.size(), 1U);
	const auto& [key, solid] = *told.standing.begin();
	EXPECT_EQ(solid.defName, kSpawnedBox);
	EXPECT_EQ(key.place, (kLanding + boxAt).place());
	ASSERT_EQ(solid.outlines.size(), 1U);
	EXPECT_EQ(solid.outlines.front().size(), 4U);
	for (const Vec2i64& corner : solid.outlines.front()) {
		EXPECT_EQ(std::max(std::abs(corner.x), std::abs(corner.y)), 550) << "1.1 m square";
	}

	const std::optional<std::vector<glm::vec2>> route = routeBetween(sys, {15.0F, 20.0F}, {25.0F, 20.0F});
	ASSERT_TRUE(route.has_value());
	float length = 0.0F;
	for (std::size_t i = 1; i < route->size(); ++i) {
		length += glm::length((*route)[i] - (*route)[i - 1]);
		for (int k = 0; k <= 100; ++k) {
			const glm::vec2 p	  = glm::mix((*route)[i - 1], (*route)[i], static_cast<float>(k) / 100.0F);
			const glm::vec2 apart = glm::max(glm::abs(p - boxAt) - glm::vec2{0.55F}, glm::vec2{0.0F});
			EXPECT_GE(glm::length(apart), kAgentRadius * 0.7F) << "the disc enters the box at (" << p.x << ", " << p.y << ")";
		}
	}
	EXPECT_GT(length, 10.05F) << "bent round the box";
}

// Moving an entity with a collider moves its carving and its occluder; destroying it opens the ground
// and drops the occluder. A small collider is a soft body by the same size rule.
TEST_F(NavigationSystemTest, MovedOrRemovedColliderEntityMovesOrLeavesNavAndSight) {
	registerSpawnables();
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	wireArea(world, sys);
	const glm::vec2 from{20.0F, 20.0F};
	const glm::vec2 to{20.0F, 26.0F};
	const EntityID	box	  = spawnThing(world, kSpawnedBox, from);
	spawnThing(world, kSightTrunk, {14.0F, 20.0F});
	const EntityID observer = sightObserver(world, {16.0F, 20.0F});
	settle(sys);
	world.update(0.016F);
	ASSERT_FALSE(meshClear(sys, from));
	EXPECT_EQ(bodiesOf(vision, observer, vision::BodyKind::Opaque), 1) << "the box";
	EXPECT_EQ(bodiesOf(vision, observer, vision::BodyKind::Soft), 1) << "the trunk";
	EXPECT_FALSE(inShape(vision, observer, {24.0F, 20.0F})) << "behind the box";
	EXPECT_TRUE(inShape(vision, observer, {12.0F, 20.0F})) << "behind the trunk";

	ecs::setPosition(world, box, kLanding + to);
	step(world, sys);
	step(world, sys);
	EXPECT_TRUE(meshClear(sys, from)) << "the old spot opened";
	EXPECT_FALSE(meshClear(sys, to)) << "the new spot is carved";
	EXPECT_TRUE(sys.placedObstacleInNavMesh(box));
	world.update(0.016F);
	EXPECT_EQ(bodiesOf(vision, observer, vision::BodyKind::Opaque), 1) << "the box once, not the old and the new";
	EXPECT_TRUE(inShape(vision, observer, {24.0F, 20.0F})) << "the box no longer stands there";

	// Scaled where it stands: its old ring leaves and the larger one goes in.
	world.getComponent<Appearance>(box)->scale = 2.0F;
	step(world, sys);
	step(world, sys);
	EXPECT_FALSE(meshClear(sys, to + glm::vec2{1.0F, 0.0F})) << "the larger ring";
	world.update(0.016F);
	ASSERT_EQ(bodiesOf(vision, observer, vision::BodyKind::Opaque), 1) << "the box once, not the old and the new";
	for (const vision::SightBody& body : vision.sightBodies(observer)->all()) {
		if (body.defName == kSpawnedBox) {
			EXPECT_NEAR(static_cast<double>(body.diameterMm), 3111.0, 1.0) << "2.2 m square";
		}
	}

	world.destroyEntity(box);
	step(world, sys);
	step(world, sys);
	EXPECT_TRUE(meshClear(sys, to)) << "the destroyed box's ground opened";
	EXPECT_FALSE(sys.placedObstacleInNavMesh(box));
	world.update(0.016F);
	EXPECT_EQ(bodiesOf(vision, observer, vision::BodyKind::Opaque), 0);
	EXPECT_EQ(bodiesOf(vision, observer, vision::BodyKind::Soft), 1) << "the trunk stays";
}

namespace {
	// Parts items 2 m tall (rotatable-placed-items 11.1, 11.2): two 0.6 m cabinets 1.0 m apart, one item of two rings,
	// each ring 0.85 m across (a soft body alone) and the pair 2.3 m across; and an L 0.8 m across, concave.
	constexpr const char* kTallPair = "Test_SpawnedTallPair";
	constexpr const char* kTallL	= "Test_SpawnedTallL";

	void registerTallParts(const char* defName, std::vector<std::vector<glm::vec2>> rings) {
		AssetDefinition def;
		def.defName	  = defName;
		def.assetType = assets::AssetType::Parts;
		def.parts	  = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 2.0F});
		for (std::vector<glm::vec2>& ring : rings) {
			def.partsColliders.push_back({.type = CollisionShapeType::Polygon, .pointsMeters = std::move(ring)});
		}
		AssetRegistry::Get().registerTestDefinition(def);
	}

	void registerTallItems() {
		registerTallParts(kTallPair, {{{-1.1F, -0.3F}, {-0.5F, -0.3F}, {-0.5F, 0.3F}, {-1.1F, 0.3F}}, {{0.5F, -0.3F}, {1.1F, -0.3F}, {1.1F, 0.3F}, {0.5F, 0.3F}}});
		registerTallParts(kTallL, {{{-0.4F, -0.4F}, {0.4F, -0.4F}, {0.4F, -0.1F}, {-0.1F, -0.1F}, {-0.1F, 0.4F}, {-0.4F, 0.4F}}});
	}
} // namespace

// A parts item's collider rings go into nav at its turn, each ring its own carving: the pair's gap and the L's notch stay
// walkable. Sight is told of it once, with all its
// rings. Moving and removing it take every ring out.
TEST_F(NavigationSystemTest, PartsItemRingsGoIntoNavAndSightAsOneBody) {
	registerTallItems();
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	settle(sys);
	SolidsTold told;
	const glm::vec2 pairAt{20.0F, 20.0F};
	const glm::vec2 lAt{26.0F, 20.0F};
	// A quarter turn stands the pair along y: its cabinets at y -0.8 and +0.8 from its position.
	const EntityID pair = spawnThing(world, kTallPair, pairAt);
	world.getComponent<Rotation>(pair)->radians = std::numbers::pi_v<float> * 0.5F;
	const EntityID letterL = spawnThing(world, kTallL, lAt);
	step(world, sys);
	step(world, sys);
	ASSERT_TRUE(sys.placedObstacleInNavMesh(pair));
	ASSERT_TRUE(sys.placedObstacleInNavMesh(letterL));
	EXPECT_FALSE(meshClear(sys, pairAt + glm::vec2{0.0F, 0.8F}));
	EXPECT_FALSE(meshClear(sys, pairAt + glm::vec2{0.0F, -0.8F}));
	EXPECT_TRUE(meshClear(sys, pairAt + glm::vec2{0.8F, 0.0F})) << "turned: nothing where the unturned cabinet stands";
	EXPECT_TRUE(meshClear(sys, pairAt)) << "the gap between the cabinets";
	EXPECT_FALSE(meshClear(sys, lAt + glm::vec2{-0.3F, 0.3F}));
	EXPECT_TRUE(meshClear(sys, lAt + glm::vec2{0.25F, 0.25F})) << "the L's notch";

	told.take(sys);
	ASSERT_EQ(told.standing.size(), 2U);
	for (const auto& [key, solid] : told.standing) {
		EXPECT_EQ(solid.outlines.size(), solid.defName == kTallPair ? 2U : 1U) << solid.defName;
	}

	ecs::setPosition(world, pair, kLanding + (pairAt + glm::vec2{0.0F, 5.0F}));
	world.destroyEntity(letterL);
	step(world, sys);
	step(world, sys);
	EXPECT_TRUE(meshClear(sys, pairAt + glm::vec2{0.0F, 0.8F})) << "moved off";
	EXPECT_TRUE(meshClear(sys, pairAt + glm::vec2{0.0F, -0.8F}));
	EXPECT_FALSE(meshClear(sys, pairAt + glm::vec2{0.0F, 5.8F}));
	EXPECT_TRUE(meshClear(sys, lAt + glm::vec2{-0.3F, 0.3F})) << "removed";
	told.take(sys);
	ASSERT_EQ(told.standing.size(), 1U) << "the pair, once";
	EXPECT_EQ(told.standing.begin()->second.outlines.size(), 2U);
}

// An item is in nav whole: in once every ring has joined, out once it leaves. A world loaded with the same entities (a
// fresh nav system over them) carves the same rings, and a work target at the item's position is found as an
// obstacle, so the stand point beside it is off its body.
TEST_F(NavigationSystemTest, PartsItemRingsAreWholeAndTheSameAfterALoad) {
	registerTallItems();
	const glm::vec2 pairAt{20.0F, 20.0F};
	const glm::vec2 lAt{26.0F, 20.0F};
	using Outlines = std::map<std::pair<Place, std::string>, std::vector<geometry::Ring>>;
	const auto toldOf = [](NavigationSystem& sys) {
		SolidsTold told;
		told.take(sys);
		Outlines outlines;
		for (const auto& [key, solid] : told.standing) {
			outlines[{key.place, solid.defName}] = solid.outlines;
		}
		return outlines;
	};
	const auto spawnBoth = [&](World& world) {
		const EntityID pair = spawnThing(world, kTallPair, pairAt);
		world.getComponent<Rotation>(pair)->radians = std::numbers::pi_v<float> * 0.25F;
		return std::pair{pair, spawnThing(world, kTallL, lAt)};
	};

	World			  first;
	first.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& firstSys = first.registerSystem<NavigationSystem>();
	wireArea(first, firstSys);
	settle(firstSys);
	const auto [pair, letterL] = spawnBoth(first);
	firstSys.update(0.016F);
	EXPECT_FALSE(firstSys.placedObstacleInNavMesh(pair)) << "gathered, no ring joined";
	firstSys.endTick();
	step(first, firstSys);
	ASSERT_TRUE(firstSys.placedObstacleInNavMesh(pair));
	const Outlines firstTold = toldOf(firstSys);
	ASSERT_EQ(firstTold.size(), 2U);

	const std::vector<glm::vec2> stands = standsFromLanding(firstSys.standPointsBeside(kLanding + lAt, kLanding + (lAt + glm::vec2{3.0F, 0.0F}), kAgentRadius));
	ASSERT_GT(stands.size(), 0U);
	EXPECT_TRUE(meshClear(firstSys, stands[0])) << "the stand point is off the L";
	EXPECT_GT(glm::distance(stands[0], lAt), 0.4F) << "the L was found at its position";

	World			  loaded;
	loaded.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& loadedSys = loaded.registerSystem<NavigationSystem>();
	wireArea(loaded, loadedSys);
	settle(loadedSys);
	spawnBoth(loaded);
	settle(loadedSys);
	EXPECT_EQ(toldOf(loadedSys), firstTold) << "the same rings after a load";

	first.destroyEntity(pair);
	step(first, firstSys);
	step(first, firstSys);
	EXPECT_FALSE(firstSys.placedObstacleInNavMesh(pair)) << "every ring out together";
	EXPECT_TRUE(firstSys.placedObstacleInNavMesh(letterL));
}

// Sight by height (sight-softening.md 2.2): a body lower than a colonist's eye stays out of the occluder
// index from either source, the placement executor's or a spawned entity with a collider, so it casts
// no shadow and spends no forest depth while nav still carves it and routes go round it; a tall simple
// body is opaque by its size, and a procedural trunk is still a soft body.
TEST_F(NavigationSystemTest, ALowBodyIsNoSightBodyAndStillBlocksWalking) {
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, {{kSightLowRock, {5.0F, 0.0F}}});

	World			  world;
	TimeSystem&		  time	 = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	meshAround(world, {0.0F, 0.0F}, 60.0F);
	const EntityID spawnedRock = spawnThing(world, kSightLowRock, {-5.0F, 0.0F});
	const EntityID observer	   = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	world.update(0.016F);
	time.skipTime(600.0);
	world.update(0.016F);

	EXPECT_TRUE(vision.sightBodies(observer)->all().empty()) << "neither low rock is a sight body";
	EXPECT_FALSE(meshClear(sys, {5.0F, 0.0F})) << "the placed low rock still blocks walking";
	EXPECT_TRUE(sys.placedObstacleInNavMesh(spawnedRock));
	EXPECT_FALSE(meshClear(sys, {-5.0F, 0.0F})) << "the spawned low rock still blocks walking";
	const std::optional<std::vector<glm::vec2>> route = routeBetween(sys, {3.0F, 0.0F}, {7.0F, 0.0F});
	ASSERT_TRUE(route.has_value());
	float length = 0.0F;
	for (std::size_t i = 1; i < route->size(); ++i) {
		length += glm::length((*route)[i] - (*route)[i - 1]);
	}
	EXPECT_GT(length, 4.05F) << "bent round the low rock";
	EXPECT_EQ(vision.sightShape(observer)->path, VisionSystem::SightPath::Open) << "no shadow and no forest depth: the plain disc";
	EXPECT_TRUE(inShape(vision, observer, {9.0F, 0.0F})) << "behind the placed low rock";
	EXPECT_TRUE(inShape(vision, observer, {-9.0F, 0.0F})) << "behind the spawned low rock";

	// One patch of low and tall bodies: a third low rock, a low L (concave, so opaque were it tall), a
	// tall post under the size threshold (padded, 0.7 m square, 0.99 m across), and a box exactly at
	// eye height, beside the tall box and the trunk.
	constexpr const char* kLowL		 = "Test_SightLowL";
	constexpr const char* kTallPost	 = "Test_SightTallPost";
	constexpr const char* kEyeHighBox = "Test_SightEyeHighBox";
	AssetDefinition		  lowL;
	lowL.defName	 = kLowL;
	lowL.assetType	 = assets::AssetType::Simple;
	lowL.worldHeight = 1.0F;
	lowL.setCollision(
		0,
		{.type = CollisionShapeType::Polygon,
		 .pointsMeters = {{-1.0F, -1.0F}, {1.0F, -1.0F}, {1.0F, 0.0F}, {0.0F, 0.0F}, {0.0F, 1.0F}, {-1.0F, 1.0F}}}
	);
	AssetRegistry::Get().registerTestDefinition(lowL);
	registerSimpleBody(kTallPost, {0.3F, 0.3F}, 2.0F);
	registerSimpleBody(kEyeHighBox, {0.5F, 0.5F}, static_cast<float>(vision::kEyeHeightMm) / 1000.0F);
	spawnThing(world, kSightTallBox, {0.0F, 5.0F});
	spawnThing(world, kSightTrunk, {0.0F, -5.0F});
	const EntityID thirdRock = spawnThing(world, kSightLowRock, {-5.0F, 5.0F});
	spawnThing(world, kLowL, {5.0F, 5.0F});
	spawnThing(world, kTallPost, {5.0F, -5.0F});
	spawnThing(world, kEyeHighBox, {-5.0F, -5.0F});
	step(world, sys);
	step(world, sys);
	time.skipTime(600.0);
	world.update(0.016F);
	ASSERT_TRUE(sys.placedObstacleInNavMesh(thirdRock));
	EXPECT_FALSE(meshClear(sys, {4.5F, 4.5F})) << "the low L is carved";
	const auto expectTallBodies = [&] {
		const std::vector<vision::SightBody>& bodies = vision.sightBodies(observer)->all();
		ASSERT_EQ(bodies.size(), 4U) << "the tall box, the trunk, the post, and the box at eye height";
		for (const vision::SightBody& body : bodies) {
			const bool opaque = body.defName == kSightTallBox || body.defName == kEyeHighBox;
			EXPECT_EQ(body.kind, opaque ? vision::BodyKind::Opaque : vision::BodyKind::Soft) << body.defName;
			EXPECT_NE(body.defName, kSightLowRock);
			EXPECT_NE(body.defName, kLowL);
		}
	};
	expectTallBodies();
	EXPECT_EQ(vision.sightShape(observer)->path, VisionSystem::SightPath::Polygon);
	EXPECT_FALSE(inShape(vision, observer, {0.0F, 9.0F})) << "behind the tall box";
	EXPECT_FALSE(inShape(vision, observer, {-9.0F, -9.0F})) << "behind the box at eye height";
	EXPECT_TRUE(inShape(vision, observer, {0.0F, -9.0F})) << "behind the trunk";
	EXPECT_TRUE(inShape(vision, observer, {9.0F, -9.0F})) << "behind the tall post, a soft body";
	EXPECT_TRUE(inShape(vision, observer, {9.0F, 9.0F})) << "behind the low L";
	EXPECT_TRUE(inShape(vision, observer, {9.0F, 0.0F})) << "behind the placed low rock";
	EXPECT_TRUE(inShape(vision, observer, {-9.0F, 0.0F})) << "behind the spawned low rock";

	// A low body leaving the mesh touches no occluder.
	world.destroyEntity(thirdRock);
	step(world, sys);
	step(world, sys);
	EXPECT_FALSE(sys.placedObstacleInNavMesh(thirdRock));
	EXPECT_TRUE(meshClear(sys, {-5.0F, 5.0F})) << "its ground opened";
	world.update(0.016F);
	expectTallBodies();
}

// Entities with a collider the world already holds when nav starts, as a loaded world would, go in with
// the first build: carved, and sight is told.
TEST_F(NavigationSystemTest, ColliderEntitiesAlreadyInTheWorldGoInWithTheFirstBuild) {
	registerSpawnables();
	World			  world;
	const glm::vec2	  boxAt{40.0F, -12.0F};
	const EntityID	  box = spawnThing(world, kSpawnedBox, boxAt);
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	settle(sys);
	EXPECT_TRUE(sys.placedObstacleInNavMesh(box));
	EXPECT_FALSE(meshClear(sys, boxAt));
	EXPECT_EQ(sys.takeSolidChanges().size(), 1U);
}

// A packaged entity is not installed: packaging one takes its ring, its body, and its occluder out, and
// unpackaging puts them back.
TEST_F(NavigationSystemTest, PackagingAColliderEntityTakesItOutAndUnpackagingPutsItBack) {
	registerSpawnables();
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	const glm::vec2 boxAt{20.0F, 20.0F};
	const EntityID	box = spawnThing(world, kSpawnedBox, boxAt);
	settle(sys);
	SolidsTold told;
	told.take(sys);
	ASSERT_TRUE(sys.placedObstacleInNavMesh(box));
	ASSERT_EQ(told.standing.size(), 1U);

	world.addComponent<Packaged>(box, Packaged{});
	step(world, sys);
	step(world, sys);
	EXPECT_TRUE(meshClear(sys, boxAt));
	EXPECT_FALSE(sys.placedObstacleInNavMesh(box));
	told.take(sys);
	EXPECT_TRUE(told.standing.empty());

	world.removeComponent<Packaged>(box);
	step(world, sys);
	step(world, sys);
	EXPECT_FALSE(meshClear(sys, boxAt));
	EXPECT_TRUE(sys.placedObstacleInNavMesh(box));
	told.take(sys);
	EXPECT_EQ(told.standing.size(), 1U);
}

// A moved collider entity's old ring leaves in the job its new one goes in, however long the backlog
// of the executor's removals: never both spots blocked at once.
TEST_F(NavigationSystemTest, MovedColliderEntityLeavesItsOldSpotPastARemovalBacklog) {
	registerSpawnables();
	registerObstacle("Test_NavBacklogPost", 0.1F);
	std::vector<glm::vec2> posts;
	for (int row = 0; row < 10; ++row) {
		for (int column = 0; column < 20; ++column) {
			posts.push_back({100.0F + 2.0F * static_cast<float>(column), 100.0F + 2.0F * static_cast<float>(row)});
		}
	}
	ASSERT_GT(posts.size(), kBudget.removals);
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavBacklogPost", posts);
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	const glm::vec2 from{20.0F, 20.0F};
	const glm::vec2 to{20.0F, 26.0F};
	const EntityID	box = spawnThing(world, kSpawnedBox, from);
	settle(sys);
	SolidsTold told;
	told.take(sys);
	ASSERT_FALSE(meshClear(sys, posts.back()));

	for (const glm::vec2 post : posts) {
		ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(post.x, post.y)).chunk(), kLanding + post, "Test_NavBacklogPost"));
	}
	ecs::setPosition(world, box, kLanding + to);
	step(world, sys); // the removals and the add gathered in one job, joined by the read below
	EXPECT_TRUE(meshClear(sys, from)) << "the old spot is still blocked";
	EXPECT_FALSE(meshClear(sys, to));
	EXPECT_FALSE(std::ranges::all_of(posts, [&](glm::vec2 post) { return meshClear(sys, post); })) << "the backlog went in one tick; the test proves nothing";
	step(world, sys);
	EXPECT_TRUE(sys.placedObstacleInNavMesh(box));
	told.take(sys);
	std::vector<Place> boxes;
	for (const auto& [key, solid] : told.standing) {
		if (solid.defName == kSpawnedBox) {
			boxes.push_back(key.place);
		}
	}
	EXPECT_EQ(boxes, std::vector<Place>{(kLanding + to).place()}) << "the old and the new";
}

// Vision takes what nav has told of the mesh and never waits for the patch job: a pass with a job handed to the worker and
// not yet joined sees as before, and what the job brought in is in sight once nav's own update has joined it.
TEST_F(NavigationSystemTest, VisionNeverJoinsThePatchJob) {
	registerSightBodies();
	registerSpawnables();
	PlacementExecutor executor(AssetRegistry::Get());
	placeMixed(executor, {{kSightTrunk, {3.0F, 4.0F}}, {kSightTallBody, {-4.0F, 0.0F}}});

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	meshDisc(world, {0.0F, 0.0F}, kColonistRange);
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	vision.update(0.016F);
	ASSERT_EQ(vision.sightBodies(observer)->all().size(), 2U);

	spawnThing(world, kSpawnedBox, {8.0F, 4.0F});
	sys.update(0.016F);
	sys.endTick(); // its job goes to the worker
	vision.update(0.016F);
	EXPECT_EQ(vision.sightBodies(observer)->all().size(), 2U) << "vision joined the patch job";
	sys.update(0.016F);
	vision.update(0.016F);
	EXPECT_EQ(vision.sightBodies(observer)->all().size(), 3U);
}

namespace {
	// A still mover with no Memory, so vision does not read him: he meshes the disc of a colonist's
	// range round `at`.
	EntityID meshingMover(World& world, glm::vec2 at) {
		const EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + at);
		world.addComponent<AgentRadius>(e, AgentRadius{});
		return e;
	}
} // namespace

// On open ground among soft trees only, his sight is the plain disc, built once and kept: standing
// still, walking less than the rebuild step, and new ground meshed elsewhere leave the build; a walk
// past the step builds again.
TEST_F(NavigationSystemTest, PlainDiscKeepsItsBuildAmongSoftTrees) {
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, {{kSightTrunk, {3.0F, 4.0F}}, {kSightTrunk, {-5.0F, 2.0F}}});

	World			  world;
	TimeSystem&		  time	 = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	meshingMover(world, {0.0F, 0.0F});
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	world.update(0.016F);
	time.skipTime(600.0);
	world.update(0.016F);
	ASSERT_EQ(vision.sightShape(observer)->polygon, nullptr) << "soft trees alone leave the plain disc";
	ASSERT_EQ(vision.sightBodies(observer)->all().size(), 2U);
	const std::uint64_t built = vision.buildCount();

	for (int i = 0; i < 5; ++i) {
		world.update(0.016F);
	}
	EXPECT_EQ(vision.buildCount(), built) << "standing still";
	ecs::setPosition(world, observer, fromLanding(0.4F, 0.0F));
	world.update(0.016F);
	EXPECT_EQ(vision.buildCount(), built) << "under the rebuild step";
	meshingMover(world, {200.0F, 200.0F});
	for (int i = 0; i < 4; ++i) {
		step(world, sys);
	}
	ASSERT_TRUE(sys.inSimArea(fromLanding(200.0F, 200.0F))) << "new ground went in";
	EXPECT_EQ(vision.buildCount(), built) << "new ground with no obstacle";
	EXPECT_TRUE(isNear(vision.sightShape(observer)->center, {0.4F, 0.0F})) << "the plain disc still follows him";
	ecs::setPosition(world, observer, fromLanding(0.6F, 0.0F));
	world.update(0.016F);
	EXPECT_EQ(vision.buildCount(), built + 1) << "past the rebuild step";
	EXPECT_EQ(vision.polygonBuildCount(), 0U);
}

namespace {
	// A clump of 16 trunks on a 0.8 m grid centred `centre`, about 1.2 m round it.
	std::vector<std::pair<std::string, glm::vec2>> trunkClump(glm::vec2 centre) {
		std::vector<std::pair<std::string, glm::vec2>> clump;
		for (int column = 0; column < 4; ++column) {
			for (int row = 0; row < 4; ++row) {
				clump.push_back({kSightTrunk, centre + glm::vec2{0.8F * static_cast<float>(column) - 1.2F, 0.8F * static_cast<float>(row) - 1.2F}});
			}
		}
		return clump;
	}

	// The side whose normal points nearest `degrees` from +x.
	std::size_t sideToward(double degrees) {
		const double sides = static_cast<double>(geometry::kSightSides);
		return static_cast<std::size_t>(std::lround(degrees / (360.0 / sides) - 0.5 + sides)) % geometry::kSightSides;
	}
} // namespace

// Among soft trees only, his sight is the forest shape of his sight placed where he stands: the clump
// to the east pulls the rim in that way, a clear direction keeps its whole range, and nothing casts a
// shadow. A ring arriving in sight comes into forest depth over forestArrivalMs of sim time, the shape
// rebuilt at each pass until a build records it whole, and then kept.
TEST_F(NavigationSystemTest, ForestShapeAmongSoftTreesPullsTheRimInTowardThem) {
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, trunkClump({10.0F, 0.0F}));

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	meshingMover(world, {0.0F, 0.0F});
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);

	const std::size_t east = sideToward(0.0);
	const std::size_t west = sideToward(180.0);
	world.update(0.016F);
	const std::int64_t arriving = (*vision.sightShape(observer)->ranges)[east];
	EXPECT_GT(arriving, 29000) << "a ring just arrived adds next to nothing";
	std::int64_t last = arriving;
	for (int pass = 0; pass < 5; ++pass) {
		world.update(0.5F);
		const std::int64_t now = (*vision.sightShape(observer)->ranges)[east];
		EXPECT_LE(now, last) << "arriving rings only deepen the forest";
		last = now;
	}
	const std::uint64_t whole = vision.buildCount();
	world.update(0.016F);
	world.update(0.016F);
	EXPECT_EQ(vision.buildCount(), whole) << "rings recorded whole keep the build";

	const std::optional<VisionSystem::SightShape> shape = vision.sightShape(observer);
	ASSERT_TRUE(shape.has_value());
	EXPECT_EQ(shape->path, VisionSystem::SightPath::Leg);
	EXPECT_EQ(shape->polygon, nullptr) << "soft trees cast no shadow";
	ASSERT_NE(shape->forest, nullptr);
	EXPECT_EQ(vision.sightBodies(observer)->all().size(), 16U);
	EXPECT_EQ(*shape->ranges, vision.forestRangesAt(shape->eye->globe(), 30000));
	EXPECT_LT((*shape->ranges)[east], 26000) << "the clump pulls the rim in toward it";
	EXPECT_GE((*shape->ranges)[east], 20100) << "never past the floor";
	EXPECT_EQ((*shape->ranges)[west], 30000) << "a clear direction is untouched";
	EXPECT_TRUE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(13.0F, 0.0F))) << "behind a trunk, short of the rim";
	EXPECT_FALSE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(27.0F, 0.0F))) << "past the pulled-in rim";
	EXPECT_TRUE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(-29.9F, 0.0F))) << "the whole sight where nothing stands";
}

// Walking among soft trees with a movement target and frame times jittering across a lead step (at
// 6 m/s a pass walks 97.8 mm on an even pass or 102.6 mm on an odd one, taken up to 100 or 200), his
// forest shape is carried with him and built once a step, since a build stores its pass's lead with
// one walk step more. Walking 0.11 m a pass for 24 passes, so step builds fall on short and long
// frames alike: at 0, 0.55, 1.10, 1.65, and 2.20 m, five builds, every one on a leg and none a
// polygon; the last, on a short frame, stores the short frame's lead plus the step.
TEST_F(NavigationSystemTest, ForestShapeIsBuiltOnceAStepWalkingAmongSoftTrees) {
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, trunkClump({8.0F, 3.0F}));

	World			  world;
	TimeSystem&		  time	 = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	meshingMover(world, {0.0F, 0.0F});
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	world.addComponent<MovementTarget>(observer, MovementTarget{.target = fromLanding(5.0F, 0.0F), .speed = 6.0F, .active = true});
	settle(sys);
	world.update(0.016F);
	time.skipTime(600.0);

	std::vector<geometry::SightSideValues> built;
	std::uint64_t						   builds = vision.buildCount();
	for (int pass = 0; pass < 24; ++pass) {
		ecs::setPosition(world, observer, kLanding + glm::vec2{0.11F * static_cast<float>(pass), 0.0F});
		world.update(pass % 2 == 0 ? 0.0163F : 0.0171F);
		const std::optional<VisionSystem::SightShape> shape = vision.sightShape(observer);
		ASSERT_EQ(shape->path, VisionSystem::SightPath::Leg);
		EXPECT_TRUE(isNear(shape->center, {0.11F * static_cast<float>(pass), 0.0F})) << "the forest shape is carried with him";
		if (vision.buildCount() != builds) {
			builds = vision.buildCount();
			built.push_back(*shape->ranges);
		}
	}
	EXPECT_EQ(built.size(), 5U);
	EXPECT_EQ(vision.sightBodies(observer)->reachLeadMm, VisionSystem::kSightRebuildStepMm + 2 * VisionSystem::kLeadWalkStepMm);
	EXPECT_EQ(vision.polygonBuildCount(), 0U);
	EXPECT_NE(built.front(), built.back()) << "each build takes the ranges where it stands";
}

// A ring arriving between his sight and his reach adds no forest depth, so it keeps his build: only
// a ring in sight is rebuilt for while it comes in.
TEST_F(NavigationSystemTest, RingArrivingPastSightKeepsTheBuild) {
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, {{kSightTrunk, {30.3F, 0.0F}}});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	meshingMover(world, {0.0F, 0.0F});
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	world.update(0.016F);
	ASSERT_EQ(vision.sightBodies(observer)->all().size(), 1U) << "the trunk's ring is in his reach";
	ASSERT_LT(vision.sightBodies(observer)->all().front().arrival, geometry::kFractionOne);
	const std::uint64_t built = vision.buildCount();
	for (int pass = 0; pass < 5; ++pass) {
		world.update(0.016F);
	}
	EXPECT_EQ(vision.buildCount(), built) << "a ring past his sight weighs nothing while it arrives";
	EXPECT_EQ(vision.sightShape(observer)->path, VisionSystem::SightPath::Open);
}

// The bright shape is the eased forest shape where he stands on every path, the polygon path's cut by
// it, so a tall body or a wall coming into reach moves no rim in a forested direction; it stays inside
// his sight shape and inside seen ground. Once the ease has ended the eased shape is built no more:
// frames between builds build none.
TEST_F(NavigationSystemTest, BrightRimInForestIsTheSameOnEveryPath) {
	enum class Blocker : std::uint8_t { None, TallBody, Wall };
	registerSightBodies();
	const glm::vec2		 standing{0.3F, 0.2F};
	std::array<std::int64_t, 3> eastmost{};
	for (const Blocker blocker : {Blocker::None, Blocker::TallBody, Blocker::Wall}) {
		PlacementExecutor					executor(AssetRegistry::Get());
		std::vector<std::pair<std::string, glm::vec2>> placed = trunkClump({10.0F, 0.0F});
		if (blocker == Blocker::TallBody) {
			placed.push_back({kSightTallBody, {-27.0F, 10.0F}});
		}
		placeMixed(executor, placed);
		ConstructionWorld cw;
		if (blocker == Blocker::Wall) {
			buildWall(cw, {-27000, 6000}, {-27000, 10000});
		}

		World					world;
		TimeSystem&				time	   = world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem&			vision	   = world.registerSystem<VisionSystem>();
		NavigationSystem&		sys		   = world.registerSystem<NavigationSystem>();
		PlayerVisibilitySystem& visibility = world.registerSystem<PlayerVisibilitySystem>();
		vision.setUpdateInterval(1);
		vision.setConstructionWorld(&cw);
		sys.setGround(openLand());
		sys.setPlacementData(&executor);
		sys.setConstructionWorld(&cw);
		meshingMover(world, {0.0F, 0.0F});
		settle(sys);
		world.update(0.016F);
		time.skipTime(600.0);
		// He comes once every ring has arrived, so his first build is whole and its ease the only one.
		const EntityID observer = sightObserver(world, standing);
		world.addComponent<Colonist>(observer, Colonist{});
		joinColony(world, observer);
		settle(sys);
		world.update(0.016F);
		world.update(0.016F);

		const std::optional<VisionSystem::SightShape> shape = vision.sightShape(observer);
		ASSERT_TRUE(shape.has_value());
		ASSERT_EQ(shape->path, blocker == Blocker::None ? VisionSystem::SightPath::Leg : VisionSystem::SightPath::Polygon);
		// He has stood still, so on every path it lies round zero in the frame where he stands.
		const PlayerVisibilitySystem::DrawnShape* const drawn = visibility.drawnVisible(observer, ecs::placeOf(world, observer));
		ASSERT_NE(drawn, nullptr);
		const world::Frame						standingFrame = drawn->frame;
		const std::vector<geometry::Vec2i64>	bright = drawn->outline;
		const geometry::Vec2i64					standingMm{0, 0};

		// The same cut made where he stands, from the ranges the build gives, each drawn in to the drawn
		// radius less the rim ease's 400 mm inset (sight-softening.md 6.3); his first build's ease has
		// ended, so the eased shape is the build's, to the few millimetres its side offsets round by.
		const std::int64_t		  sightMm = 30000;
		const std::int64_t		  drawnMm = vision::drawnVisibleRadiusMm(sightMm);
		geometry::SightSideValues drawnRanges{};
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			drawnRanges[side] = std::max(geometry::kForestShapeLeastRangeMm, (*shape->ranges)[side] - (sightMm - drawnMm) - 400);
		}
		const geometry::Ring forest = geometry::forestShape(standingMm, drawnRanges);
		const geometry::Ring disc	= geometry::sightPolygon(standingMm, drawnMm);
		const geometry::Vec2i64 build{0, 0};
		const geometry::Ring expected = shape->polygon == nullptr
											? forest
											: geometry::starClippedToConvex(geometry::starClippedToConvex(*shape->polygon, build, disc), build, forest);
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			const auto supportOf = [side, &standingMm](const geometry::Ring& ring) {
				std::int64_t most = std::numeric_limits<std::int64_t>::min();
				for (const geometry::Vec2i64& vertex : ring) {
					most = std::max(most, geometry::kSightSideNormals[side][0] * (vertex.x - standingMm.x) + geometry::kSightSideNormals[side][1] * (vertex.y - standingMm.y));
				}
				return static_cast<double>(most) / static_cast<double>(geometry::kSightSideNormalScale);
			};
			EXPECT_NEAR(supportOf(bright), supportOf(expected), 4.0) << "side " << side;
		}

		const std::uint64_t forestBuilds = visibility.drawnForestBuildCount();
		world.update(0.016F);
		ASSERT_TRUE(visibility.drawnVisible(observer, ecs::placeOf(world, observer)) != nullptr);
		EXPECT_EQ(visibility.drawnForestBuildCount(), forestBuilds) << "a frame between builds builds no forest shape";

		std::int64_t east = 0;
		for (const geometry::Vec2i64& vertex : bright) {
			const world::WorldPoint corner = standingFrame.point(vertex);
			east = std::max(east, mm(world::offset(kLanding, corner)).x);
			// In his sight shape to two millimetres, and seen two millimetres in toward him, off the boundary's rounding.
			const geometry::Vec2i64 offset = vertex - standingMm;
			const double			length = std::sqrt(static_cast<double>(offset.x * offset.x + offset.y * offset.y));
			const world::WorldPoint inward = standingFrame.point(geometry::Vec2i64{
				std::llround(static_cast<double>(vertex.x) * (length - 2.0) / length), std::llround(static_cast<double>(vertex.y) * (length - 2.0) / length)
			});
			const auto heldNear = [&](std::int64_t eastMm, std::int64_t southMm) {
				return shape->holds(kLanding + standing, standingFrame.point(vertex + geometry::Vec2i64{eastMm, southMm}));
			};
			EXPECT_TRUE(heldNear(0, 0) || heldNear(2, 0) || heldNear(-2, 0) || heldNear(0, 2) || heldNear(0, -2)) << vertex.x << ", " << vertex.y;
			EXPECT_TRUE(visibility.isSeen(inward)) << vertex.x << ", " << vertex.y;
		}
		EXPECT_LT(east, 26000) << "the clump pulls the bright rim in";
		eastmost[static_cast<std::size_t>(blocker)] = east;
	}
	EXPECT_LE(std::abs(eastmost[0] - eastmost[1]), 10) << "a tall body in reach moves no forested rim";
	EXPECT_LE(std::abs(eastmost[0] - eastmost[2]), 10) << "a wall in reach moves no forested rim";
}

// A tall opaque body among trees: the shape is computeVisibilityPolygon's for the tall bodies' rings, cut by the
// forest shape of his reach. The near tall body's shadow edges are tagged; a tall body past the forest rim the
// clump pulls in keeps its body and loses its tags, since its shadow lies past the rim.
TEST_F(NavigationSystemTest, TallBodyShapeIsItsVisibilityPolygonCutByTheForestShape) {
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	std::vector<std::pair<std::string, glm::vec2>> placed = trunkClump({-10.0F, 0.0F});
	placed.push_back({kSightTallBody, {5.0F, 0.0F}});
	placed.push_back({kSightTallBody, {-28.5F, 0.0F}});
	placeMixed(executor, placed);

	World			  world;
	TimeSystem&		  time	 = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	meshingMover(world, {0.0F, 0.0F});
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	world.update(0.016F);
	time.skipTime(600.0);
	world.update(0.016F);

	const std::optional<VisionSystem::SightShape>  shape  = vision.sightShape(observer);
	const std::optional<VisionSystem::SightBodies> bodies = vision.sightBodies(observer);
	ASSERT_TRUE(shape.has_value() && bodies.has_value());
	ASSERT_EQ(shape->path, VisionSystem::SightPath::Polygon);
	EXPECT_EQ(bodiesOf(vision, observer, vision::BodyKind::Opaque), 2);
	const geometry::Ring expected = geometry::starClippedToConvex(
		vision.hardPolygon(shape->eye->globe(), bodies->reachMm),
		{0, 0},
		geometry::forestShape({0, 0}, reachRanges(vision, *shape->eye, bodies->reachMm))
	);
	EXPECT_EQ(*shape->polygon, expected);
	EXPECT_LT((*shape->ranges)[sideToward(180.0)], 26000) << "the clump pulls the west rim in";
	EXPECT_EQ(bodies->all().size(), 18U) << "16 trunks and both tall bodies";
	ASSERT_EQ(bodies->shadowEdges->size(), 2U) << "the near tall body's two, none for the tall body past the rim";
	for (const vision::ShadowEdge& edge : *bodies->shadowEdges) {
		EXPECT_TRUE(isNear(bodies->eye->point(bodies->all()[edge.body].centre), {5.0F, 0.0F}));
	}
	EXPECT_FALSE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(9.0F, 0.0F))) << "behind the near tall body";
	EXPECT_TRUE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(4.0F, 0.0F))) << "short of the near tall body";
	EXPECT_TRUE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(-12.0F, 0.0F))) << "behind a trunk";
	EXPECT_TRUE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(0.0F, -29.9F))) << "a clear direction";
}

// Among the same clump, an opaque wall run cuts its exact shadow and a wall stub nothing: each shape
// is the visibility polygon of the opaque walls' facing occluders cut by the forest shape of his
// reach, and the stub's is the unoccluded disc so cut.
TEST_F(NavigationSystemTest, WallRunCutsItsExactShadowAmongTreesAndAStubNothing) {
	registerSightBodies();
	for (const std::int64_t halfLengthMm : {std::int64_t{1000}, std::int64_t{250}}) {
		PlacementExecutor					executor(AssetRegistry::Get());
		placeMixed(executor, trunkClump({-10.0F, 0.0F}));
		ConstructionWorld cw;
		buildWall(cw, {3000, -halfLengthMm}, {3000, halfLengthMm});

		World			  world;
		TimeSystem&		  time	 = world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem&	  vision = world.registerSystem<VisionSystem>();
		NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
		vision.setUpdateInterval(1);
		vision.setConstructionWorld(&cw);
		sys.setGround(openLand());
		sys.setPlacementData(&executor);
		sys.setConstructionWorld(&cw);
		meshingMover(world, {0.0F, 0.0F});
		const EntityID observer = sightObserver(world, {0.0F, 0.0F});
		settle(sys);
		world.update(0.016F);
		time.skipTime(600.0);
		world.update(0.016F);

		const std::optional<VisionSystem::SightShape>  shape  = vision.sightShape(observer);
		const std::optional<VisionSystem::SightBodies> bodies = vision.sightBodies(observer);
		ASSERT_TRUE(shape.has_value() && bodies.has_value());
		ASSERT_EQ(shape->path, VisionSystem::SightPath::Polygon) << "any wall in reach";
		const geometry::Ring hard = vision.hardPolygon(shape->eye->globe(), bodies->reachMm);
		EXPECT_EQ(hard == geometry::sightPolygon({0, 0}, bodies->reachMm), halfLengthMm == 250) << "the stub is soft and left out";
		const geometry::Ring expected = geometry::starClippedToConvex(
			hard,
			{0, 0},
			geometry::forestShape({0, 0}, reachRanges(vision, *shape->eye, bodies->reachMm))
		);
		EXPECT_EQ(*shape->polygon, expected);
		EXPECT_EQ(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(6.0F, 0.0F)), halfLengthMm == 250) << "behind the wall";
		EXPECT_TRUE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(2.0F, 0.0F))) << "short of the wall";
		EXPECT_FALSE(shape->holds(fromLanding(0.0F, 0.0F), fromLanding(-27.0F, 0.0F))) << "past the rim the clump pulls in";
	}
}

// A ring still arriving rebuilds him at each pass, until a build records it whole.
TEST_F(NavigationSystemTest, AnArrivingRingRebuildsHimAtEachPassUntilItIsWhole) {
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, {{kSightTrunk, {3.0F, 4.0F}}});
	ConstructionWorld cw;
	buildWall(cw, {2000, -1000}, {2000, 1000});

	World			  world;
	TimeSystem&		  time	 = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	vision.setConstructionWorld(&cw);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	meshingMover(world, {0.0F, 0.0F});
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	for (int i = 0; i < 3; ++i) {
		world.update(0.016F);
	}
	EXPECT_EQ(vision.polygonBuildCount(), 3U) << "an arriving ring rebuilds at each pass";
	EXPECT_LT(vision.sightBodies(observer)->all().back().arrival, geometry::kFractionOne);
	// Past the arrival's end one build records the ring whole, and the builds stop.
	for (int i = 0; i < 6; ++i) {
		world.update(0.5F);
	}
	EXPECT_EQ(vision.sightBodies(observer)->all().back().arrival, geometry::kFractionOne);
	const std::uint64_t whole = vision.polygonBuildCount();
	world.update(0.016F);
	world.update(0.016F);
	EXPECT_EQ(vision.polygonBuildCount(), whole) << "a ring recorded whole keeps rebuilding";
}

// A ring's arrival is read against the walking clock, a sixtieth of the game clock at any speed: ten game
// seconds are a sixth of a walking second, well inside forestArrivalMs, so the ring is still arriving. Read
// against the game clock it would have arrived whole.
TEST_F(NavigationSystemTest, ArrivalReadsTheWalkingClock) {
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, {{kSightTrunk, {3.0F, 4.0F}}});
	ConstructionWorld cw;
	buildWall(cw, {2000, -1000}, {2000, 1000});

	World			  world;
	TimeSystem&		  time	 = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&	  vision = world.registerSystem<VisionSystem>();
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	vision.setUpdateInterval(1);
	vision.setConstructionWorld(&cw);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	meshingMover(world, {0.0F, 0.0F});
	const EntityID observer = sightObserver(world, {0.0F, 0.0F});
	settle(sys);
	ASSERT_LT(vision.sightTunables().forestArrivalMs, 10000) << "ten game seconds read as walking ones would end the arrival";
	world.update(0.016F);

	time.skipTime(10.0);
	world.update(0.016F);
	const vision::SightBody arriving = vision.sightBodies(observer)->all().back();
	EXPECT_GT(arriving.arrival, 0);
	EXPECT_LT(arriving.arrival, geometry::kFractionOne) << "a sixth of a walking second in, the ring is still arriving";

	time.skipTime(static_cast<double>(vision.sightTunables().forestArrivalMs) / 1000.0 * kClockRate);
	world.update(0.016F);
	EXPECT_EQ(vision.sightBodies(observer)->all().back().arrival, geometry::kFractionOne) << "forestArrivalMs of walking time later";
}

// Many placed obstacles leaving the world at once (felled) queue for removal. That backlog drains
// under its own budget and never holds back the obstacles entering a limit that is not urgent.
TEST_F(NavigationSystemTest, FelledBacklogDoesntHoldBackAdds) {
	registerObstacle("Test_NavLostObstacle", 0.3F);
	PlacementExecutor					executor(AssetRegistry::Get());
	std::vector<glm::vec2>				lost;
	std::vector<glm::vec2>				ahead;
	const glm::vec2						aheadAt{-228.0F, 214.0F};
	for (int i = 0; i < 20; ++i) {
		for (int j = 0; j < 10; ++j) {
			lost.push_back({200.0F + 3.0F * static_cast<float>(i), 200.0F + 3.0F * static_cast<float>(j)});
		}
	}
	// Two rings past the other mover's first limit, inside the one his grown sight takes.
	for (const float band : {0.4F, 0.8F}) {
		const float radius = kColonistRange + band * kSightGrowthShortOfUrgent;
		for (std::size_t k = 0; k < lost.size() / 2; ++k) {
			const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(k) / static_cast<float>(lost.size() / 2);
			ahead.push_back(aheadAt + radius * glm::vec2{std::cos(angle), std::sin(angle)});
		}
	}
	ASSERT_GT(lost.size(), kBudget.removals);
	std::vector<glm::vec2> standing = lost;
	standing.insert(standing.end(), ahead.begin(), ahead.end());
	placeObstacles(executor, "Test_NavLostObstacle", standing);
	placeNothingElsewhere(executor);

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	meshAround(world, {228.0F, 214.0F}, 40.0F);
	const EntityID other = meshDisc(world, aheadAt, kColonistRange);
	settle(sys);
	auto inMesh = [&](const std::vector<glm::vec2>& obstacles) {
		return static_cast<std::size_t>(
			std::count_if(obstacles.begin(), obstacles.end(), [&](glm::vec2 t) { return sys.inSimArea(kLanding + t) && !meshClear(sys, t); }));
	};
	ASSERT_EQ(inMesh(lost), lost.size());
	ASSERT_EQ(inMesh(ahead), 0u) << "no limit meets the other obstacles yet";

	// Every obstacle round the mover is felled as the other mover's sight grows over the other obstacles: a
	// limit not urgent, under the budgets.
	for (const glm::vec2 t : lost) {
		ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(t.x, t.y)).chunk(), kLanding + t, "Test_NavLostObstacle"));
	}
	world.getComponent<Memory>(other)->sightRadius += kSightGrowthShortOfUrgent;
	// The new limit's obstacles go in ahead of its ground, hanging over unmeshed ground.
	auto gathered = [&](const std::vector<glm::vec2>& obstacles) {
		return static_cast<std::size_t>(std::count_if(obstacles.begin(), obstacles.end(), [&](glm::vec2 t) {
			const world::WorldPoint at = kLanding + t;
			const PlacedEntity		obstacle{.defName = "Test_NavLostObstacle", .offset = assets::ChunkOffset::of(at)};
			return sys.placedObstacleInNavMesh(obstacle.point(at.chunk()), obstacle);
		}));
	};
	step(world, sys);
	EXPECT_GT(inMesh(lost), 0u) << "while it was still draining";
	EXPECT_EQ(lost.size() - inMesh(lost), kBudget.removals) << "removals drained alongside, under their own budget";
	sys.update(0.016F); // joins the first tick's job
	EXPECT_EQ(gathered(ahead), kBudget.obstacles) << "adds went ahead of the backlog";
	sys.endTick();

	settle(sys);
	EXPECT_EQ(inMesh(lost), 0u);
	EXPECT_EQ(inMesh(ahead), ahead.size());
}

// One chunk's placement leaves and another's arrives in the same tick: the obstacles already in the
// mesh stay, none goes in twice when its chunk's placement comes back, and a limit served after the
// swap finds the arriving chunk's obstacles.
TEST_F(NavigationSystemTest, PlacementSwapInOneTickKeepsAndScans) {
	registerObstacle("Test_NavSwapObstacle", 0.4F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						leaving{-20.0F, 10.0F}; // chunk (-1, 0)
	const glm::vec2						arriving{40.0F, 10.0F}; // chunk (0, 0)
	placeObstacles(executor, "Test_NavSwapObstacle", {leaving});

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	addColonist(world, {-10.0F, 10.0F}, "First");
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(obstacleMeshed(sys, leaving));
	ASSERT_FALSE(sys.inSimArea(kLanding + arriving));

	const ChunkCoordinate leavingChunk = world::test::chunkFrom(kLanding.chunk(), -1, 0);
	executor.unloadChunk(leavingChunk);
	placeObstacles(executor, "Test_NavSwapObstacle", {arriving});
	settle(sys);
	EXPECT_TRUE(obstacleMeshed(sys, leaving)) << "the leaving chunk's obstacles stay";

	// The leaving chunk's placement comes back, the arriving one's again with it, and a second mover's limit holds both obstacles.
	placeObstacles(executor, "Test_NavSwapObstacle", {leaving, arriving});
	placeNothingElsewhere(executor);
	addColonist(world, {10.0F, 10.0F}, "Second");
	settle(sys);
	EXPECT_TRUE(obstacleMeshed(sys, arriving)) << "the arriving chunk's obstacles are in";
	const PatchableMesh& mesh = sys.navMesh();
	const std::vector<geometry::nav::RingId>& cover = mesh.cover(mesh.locate((kLanding + leaving).place()));
	EXPECT_EQ(std::count_if(cover.begin(), cover.end(), [](geometry::nav::RingId id) { return id != geometry::nav::kGroundToken; }), 1)
		<< "the obstacle that came back went in once";
}

// A query sees exactly the patches gathered through the previous tick: update() gathers, the job
// starts at endTick, and only then does a query see it.
TEST_F(NavigationSystemTest, QueriesSeePatchesFromEndTickOn) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	addColonist(world, kOutside, "Anchor");
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	const std::uint64_t generation = sys.generation();

	buildRoom(cw, /*withOpening=*/false, /*pathableOpening=*/false);
	sys.update(0.016F);
	EXPECT_TRUE(sys.isBuilding()) << "the room is gathered";
	EXPECT_EQ(sys.generation(), generation) << "but not applied within its own tick";

	sys.endTick();
	EXPECT_EQ(sys.generation(), generation + 1) << "applied once the tick ended";
	EXPECT_FALSE(sys.isBuilding());
	expectMeshValid(sys);
}

// --- One mesh ------------------------------------------------------------------

// WOR-644: two colonists far apart, with unmeshed ground between them. The mesh ends at what they
// hold, so there is no known way; once a mover has walked from one to the other, their
// ground is one mesh, a route between them exists, and connected() agrees.
TEST_F(NavigationSystemTest, ColonistsFarApartRouteToEachOther) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	const glm::vec2 a{10.0F, 10.0F};
	const glm::vec2 b{150.0F, 20.0F};
	addColonist(world, a, "A");
	addColonist(world, b, "B");

	settle(sys);
	ASSERT_TRUE(sys.inSimArea(kLanding + a));
	ASSERT_TRUE(sys.inSimArea(kLanding + b));
	EXPECT_FALSE(sys.inSimArea(kLanding + ((a + b) * 0.5F))) << "no limit holds the ground between them";
	EXPECT_FALSE(sys.connected(kLanding + a, kLanding + b));
	EXPECT_FALSE(routeBetween(sys, a, b).has_value());

	meshBand(world, {a, b});
	settle(sys);
	EXPECT_TRUE(routeBetween(sys, a, b).has_value());
	EXPECT_TRUE(sys.connected(kLanding + a, kLanding + b));
}

// The camera has no bearing on the mesh: ground it alone holds adds none of it, and no placed obstacle on it, and neither its
// coming nor its going changes the mesh or generation(). A mover who comes there brings it in.
TEST_F(NavigationSystemTest, CameraMoveWithNoMoverNearbyMeshesNothing) {
	registerObstacle("Test_NavCameraObstacle", 0.4F);
	HeldGround		  ground;
	PlacementExecutor executor(AssetRegistry::Get());
	const glm::vec2	  homeObstacle{20.0F, 20.0F};
	const glm::vec2	  farObstacle{1300.0F, 300.0F};
	placeObstacles(executor, "Test_NavCameraObstacle", {homeObstacle, farObstacle});

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(&ground.keeper());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	const EntityID colonist = addColonist(world, {10.0F, 10.0F}, "Home");
	const auto	   frame = [&](glm::vec2 camera) {
		ground.look(camera);
		step(world, sys); // his holds are taken
		ground.load();
		settle(sys);
	};
	frame({10.0F, 10.0F});
	ASSERT_FALSE(meshClear(sys, homeObstacle));
	const std::uint64_t epoch = sys.navMesh().epoch();
	const std::uint64_t generation = sys.generation();

	frame(farObstacle);
	ASSERT_TRUE(ground.isThere(farObstacle)) << "the camera has the far ground";
	EXPECT_FALSE(sys.inSimArea(kLanding + farObstacle)) << "it is meshed";
	for (const glm::vec2 camera : {glm::vec2{800.0F, -700.0F}, glm::vec2{-1500.0F, 900.0F}, glm::vec2{10.0F, 10.0F}}) {
		frame(camera);
	}
	EXPECT_FALSE(ground.isThere(farObstacle)) << "the camera left";
	EXPECT_EQ(sys.navMesh().epoch(), epoch) << "panning patched something";
	EXPECT_EQ(sys.generation(), generation);

	ecs::setPosition(world, colonist, kLanding + farObstacle + glm::vec2{10.0F, 0.0F});
	frame({10.0F, 10.0F});
	EXPECT_TRUE(obstacleMeshed(sys, farObstacle)) << "a mover brings it in";
	EXPECT_TRUE(obstacleMeshed(sys, homeObstacle));
}

// A wild animal holds no ground and meshes none: it holds no chunk and adds no limit, and steps only where a colonist's
// served limit holds the ground.
TEST_F(NavigationSystemTest, AWildAnimalHoldsNoGroundAndStepsOnlyOnAnothersMesh) {
	registerObstacle("Test_NavWildObstacle", 0.4F);
	HeldGround							ground;
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						far{1300.0F, 300.0F};
	// Each chunk placed (an obstacle in each), so only who holds the ground decides what is meshed.
	placeObstacles(executor, "Test_NavWildObstacle", {{20.0F, 20.0F}, far + glm::vec2(20.0F, 20.0F)});
	ConstructionWorld					cw;
	World								world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(&ground.keeper());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	const EntityID home	  = addColonist(world, {10.0F, 10.0F}, "Home");
	const EntityID animal = world.createEntity();
	ecs::setPosition(world, animal, kLanding + far);
	world.addComponent<AgentRadius>(animal, AgentRadius{});
	world.addComponent<WildAnimal>(animal, ecs::test::testAnimal());
	const auto frame = [&](glm::vec2 camera) {
		ground.look(camera);
		step(world, sys);
		ground.load();
		settle(sys);
	};
	frame({10.0F, 10.0F});
	frame(far);
	EXPECT_TRUE(world.chunkHolds().holds(home));
	EXPECT_FALSE(world.chunkHolds().holds(animal)) << "the colonist holds chunks, the animal none";
	ASSERT_TRUE(ground.isThere(far)) << "the camera has the animal's ground";
	EXPECT_FALSE(sys.inSimArea(kLanding + far)) << "and nothing meshed it";
	EXPECT_EQ(sys.stepWithinSight(animal, kLanding + far, kLanding + far + glm::vec2(1.0F, 0.0F)), kLanding + far);
	ASSERT_TRUE(sys.inSimArea(kLanding + glm::vec2(12.0F, 10.0F)));
	EXPECT_EQ(sys.stepWithinSight(animal, kLanding + glm::vec2(11.0F, 10.0F), kLanding + glm::vec2(12.0F, 10.0F)), kLanding + glm::vec2(12.0F, 10.0F))
		<< "on the colonist's ground it steps";
}

// A limit arriving over the edge of meshed ground joins it: a path crosses where the first limit
// ended. The limit comes because a mover walked on. Before, the first limit's side is the mesh's
// boundary; after, where the two overlap, no edge the mesh keeps has land on both sides.
TEST_F(NavigationSystemTest, ArrivingChunkJoinsItsNeighbour) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	constexpr float kRange = 40.0F;
	const EntityID	mover  = meshDisc(world, {300.0F, 100.0F}, kRange);
	settle(sys);
	const glm::vec2 west{330.0F, 100.0F};
	const glm::vec2 east{360.0F, 100.0F};
	ASSERT_TRUE(sys.inSimArea(kLanding + west));
	ASSERT_FALSE(sys.inSimArea(kLanding + east));
	EXPECT_FALSE(routeBetween(sys, west, east).has_value());
	// Just inside the first limit's eastern corner, which is the mesh's edge.
	const world::WorldPoint within = fromLanding(300.0F, 100.0F) + glm::vec2{groundReach(kRange) - 0.5F, 0.0F};
	const world::WorldPoint past = fromLanding(300.0F, 100.0F) + glm::vec2{groundReach(kRange) + 0.5F, 0.0F};
	ASSERT_TRUE(sys.inSimArea(within));
	ASSERT_FALSE(sys.inSimArea(past));

	ecs::setPosition(world, mover, fromLanding(340.0F, 100.0F));
	settle(sys);
	EXPECT_TRUE(routeBetween(sys, west, east).has_value()) << "the path crosses where the first limit ended";
	EXPECT_TRUE(sys.connected(kLanding + west, kLanding + east));
	EXPECT_TRUE(sys.inSimArea(past));
	const PatchableMesh& mesh		 = sys.navMesh();
	int									landBetween = 0;
	for (std::int32_t t = 0; t < static_cast<std::int32_t>(mesh.triangles().size()); ++t) {
		if (!mesh.triangleLive(t)) {
			continue;
		}
		for (int e = 0; e < 3; ++e) {
			const std::int32_t across = mesh.triangles()[static_cast<std::size_t>(t)].neighbor[static_cast<std::size_t>(e)];
			landBetween += across >= 0 && !mesh.edgeSources(t, e).empty() && geometry::nav::isFloorFace(mesh.triangles()[static_cast<std::size_t>(t)]) &&
								   geometry::nav::isFloorFace(mesh.triangles()[static_cast<std::size_t>(across)])
							   ? 1
							   : 0;
		}
	}
	EXPECT_EQ(landBetween, 0) << "a constrained edge between land where the limits overlap";
}

namespace {
	// Placed obstacles every 1.6 m, 44 across and 30 up, centred on `gapOrigin`: the gaps between
	// them lie on x = gapOrigin.x + 1.6 i and y = gapOrigin.y + 1.6 j.
	std::vector<glm::vec2> postField(glm::vec2 gapOrigin) {
		std::vector<glm::vec2> posts;
		for (int i = -22; i < 22; ++i) {
			for (int j = -15; j < 15; ++j) {
				posts.push_back(gapOrigin + glm::vec2{0.8F + 1.6F * static_cast<float>(i), 0.8F + 1.6F * static_cast<float>(j)});
			}
		}
		return posts;
	}

	constexpr float		  kPostHalf = 0.25F;
	constexpr const char* kPost		= "Test_NavBorderPost";

	// The longest edge of a floor triangle meeting the segment x = xMm, y loMm..hiMm.
	double longestEdgeAcross(const PatchableMesh& mesh, std::int64_t xMm, std::int64_t loMm, std::int64_t hiMm) {
		double longest = 0.0;
		for (std::int32_t t = 0; t < static_cast<std::int32_t>(mesh.triangles().size()); ++t) {
			if (!mesh.triangleLive(t)) {
				continue;
			}
			const geometry::nav::NavTriangle& tri = mesh.triangles()[static_cast<std::size_t>(t)];
			if (!geometry::nav::isFloorFace(tri)) {
				continue;
			}
			const std::array<Vec2i64, 3> p{mm(metersOf(mesh.vertices()[tri.v[0]])), mm(metersOf(mesh.vertices()[tri.v[1]])), mm(metersOf(mesh.vertices()[tri.v[2]]))};
			// The triangle's span along the line, from where its edges meet it.
			double spanLo = std::numeric_limits<double>::max();
			double spanHi = std::numeric_limits<double>::lowest();
			for (std::size_t i = 0; i < 3; ++i) {
				const Vec2i64& a = p[i];
				const Vec2i64& b = p[(i + 1) % 3];
				if (std::min(a.x, b.x) > xMm || std::max(a.x, b.x) < xMm) {
					continue;
				}
				const double ys[2] = {static_cast<double>(a.y), static_cast<double>(b.y)};
				const double y	   = a.x == b.x ? ys[0] : ys[0] + (ys[1] - ys[0]) * static_cast<double>(xMm - a.x) / static_cast<double>(b.x - a.x);
				spanLo			   = std::min({spanLo, y, a.x == b.x ? ys[1] : y});
				spanHi			   = std::max({spanHi, y, a.x == b.x ? ys[1] : y});
			}
			if (spanLo > static_cast<double>(hiMm) || spanHi < static_cast<double>(loMm)) {
				continue;
			}
			for (std::size_t i = 0; i < 3; ++i) {
				const double dx = static_cast<double>(p[(i + 1) % 3].x - p[i].x);
				const double dy = static_cast<double>(p[(i + 1) % 3].y - p[i].y);
				longest			= std::max(longest, std::sqrt(dx * dx + dy * dy));
			}
		}
		return longest;
	}
} // namespace

// The same route through a post field is as long when the field is meshed by two overlapping limits,
// each ending inside it, as when one limit holds all of it: where the limits meet adds no detour.
TEST_F(NavigationSystemTest, RouteThroughPostsAcrossABorderIsAsLongAsInsideAChunk) {
	registerObstacle(kPost, kPostHalf);
	const auto routeLength = [](glm::vec2 gapOrigin, bool twoLimits) {
		PlacementExecutor					executor(AssetRegistry::Get());
		placeObstacles(executor, kPost, postField(gapOrigin));
		ConstructionWorld cw;
		World			  world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		NavigationSystem& sys = world.registerSystem<NavigationSystem>();
		sys.setGround(openLand());
		sys.setPlacementData(&executor);
		sys.setConstructionWorld(&cw);
		if (twoLimits) {
			meshDisc(world, gapOrigin - glm::vec2{30.0F, 0.0F}, 50.0F);
			meshDisc(world, gapOrigin + glm::vec2{30.0F, 0.0F}, 50.0F);
		} else {
			meshDisc(world, gapOrigin, 70.0F);
		}
		settle(sys);
		const std::optional<std::vector<glm::vec2>> route =
			routeBetween(sys, gapOrigin + glm::vec2{-9.6F, -4.8F}, gapOrigin + glm::vec2{9.6F, 6.4F});
		float length = -1.0F;
		if (route.has_value()) {
			length = 0.0F;
			for (std::size_t i = 1; i < route->size(); ++i) {
				length += glm::distance((*route)[i - 1], (*route)[i]);
			}
		}
		return length;
	};
	const float across = routeLength({256.0F, 100.0F}, true);
	const float inside = routeLength({256.0F, 100.0F}, false);
	ASSERT_GT(inside, 0.0F) << "no route inside one limit";
	ASSERT_GT(across, 0.0F) << "no route where two limits meet";
	EXPECT_NEAR(across, inside, 0.01F);
}

// A post field where two overlapping limits meet meshes like the interior: once the second limit is
// in, the floor triangles over where the first limit ended are no longer than those over a line of
// the field inside the first limit alone.
TEST_F(NavigationSystemTest, BorderInAPostFieldMeshesLikeTheInterior) {
	registerObstacle(kPost, kPostHalf);
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, kPost, postField({512.0F, 100.0F}));

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	constexpr float kRange = 50.0F;
	meshDisc(world, {470.0F, 100.0F}, kRange);
	settle(sys);
	ASSERT_FALSE(sys.inSimArea(fromLanding(530.0F, 100.0F)));

	// Where the first limit's eastern corner was, and 16 gaps west of the field's middle.
	const std::int64_t	   kBorderMm   = 470000 + mm({groundReach(kRange), 0.0F}).x - 500;
	constexpr std::int64_t kInteriorMm = 486400;
	constexpr std::int64_t kLoMm	   = 84000;
	constexpr std::int64_t kHiMm	   = 116000;

	meshDisc(world, {540.0F, 100.0F}, kRange);
	settle(sys);
	ASSERT_TRUE(sys.inSimArea(fromLanding(530.0F, 100.0F)));
	const double interior = longestEdgeAcross(sys.navMesh(), kInteriorMm, kLoMm, kHiMm);
	const double border	  = longestEdgeAcross(sys.navMesh(), kBorderMm, kLoMm, kHiMm);
	RecordProperty("borderLongestMm", std::to_string(border));
	RecordProperty("interiorLongestMm", std::to_string(interior));
	ASSERT_GT(interior, 0.0);
	EXPECT_LE(border, 1.25 * interior);
}

// Ground its mover has left is given up, its placement data with it, and keeps its place in the mesh with what stands on it.
// Every position check answers from the mesh: the obstacle still blocks, the stand point is beside it and standable, and
// building reads the ground beneath. When he comes back nothing is patched and no obstacle goes in twice.
TEST_F(NavigationSystemTest, GroundLeftBehindKeepsWhatStandsOnIt) {
	registerObstacle("Test_NavUnloadObstacle", 0.4F);
	HeldGround		  ground;
	PlacementExecutor executor(AssetRegistry::Get());
	const glm::vec2	  obstacleAt{0.0F, 6.0F};
	placeObstacles(executor, "Test_NavUnloadObstacle", {obstacleAt});

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(&ground.keeper());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	const glm::vec2 home{-10.0F, 6.0F};
	const EntityID	mover = addColonist(world, home, "Walker");
	const auto		goTo = [&](glm::vec2 at) {
		ecs::setPosition(world, mover, kLanding + at);
		step(world, sys);
		ground.load();
		settle(sys);
	};
	goTo(home);
	ASSERT_TRUE(obstacleMeshed(sys, obstacleAt));

	goTo({1600.0F, 0.0F});
	goTo({1610.0F, 0.0F});
	ASSERT_FALSE(ground.isThere(obstacleAt)) << "nobody holds it";
	executor.unloadChunk((kLanding + obstacleAt).chunk());
	step(world, sys);

	EXPECT_FALSE(sys.isValidPosition(kLanding + obstacleAt)) << "the obstacle still blocks";
	const glm::vec2				   from{-20.0F, 6.0F};
	const std::optional<glm::vec2> stand = test::metersFromLanding(sys.standPointsBeside(kLanding + obstacleAt, kLanding + from, kAgentRadius).nearest());
	ASSERT_TRUE(stand.has_value());
	EXPECT_TRUE(sys.isValidPosition(kLanding + *stand));
	EXPECT_GT(glm::distance(*stand, obstacleAt), 0.4F * 1.414F) << "outside the obstacle";
	EXPECT_LT(glm::distance(*stand, obstacleAt), 1.2F) << "beside it";
	EXPECT_LT(stand->x, obstacleAt.x) << "on the side it is asked from";
	EXPECT_TRUE(sys.connected(kLanding + *stand, kLanding + from)) << "asked from where a mover would stand";
	const std::optional<glm::vec2> nearest = test::metersFromLanding(sys.nearestPathablePoint(kLanding + obstacleAt));
	ASSERT_TRUE(nearest.has_value());
	EXPECT_TRUE(sys.isValidPosition(kLanding + *nearest));
	EXPECT_LT(glm::distance(*nearest, obstacleAt), 4.0F);
	EXPECT_TRUE(sys.isPointBuildableOnceCleared(kLanding + obstacleAt)) << "a placed obstacle is cleared to build, not built round";
	EXPECT_TRUE(routeBetween(sys, from, {20.0F, 6.0F}).has_value()) << "round it";

	placeObstacles(executor, "Test_NavUnloadObstacle", {obstacleAt});
	const std::uint64_t epoch = sys.navMesh().epoch();
	goTo(home);
	ASSERT_TRUE(ground.isThere(obstacleAt));
	EXPECT_EQ(sys.navMesh().epoch(), epoch) << "coming back patched the mesh";
	ASSERT_TRUE(executor.removeEntity((kLanding + obstacleAt).chunk(), kLanding + obstacleAt, "Test_NavUnloadObstacle"));
	settle(sys);
	EXPECT_TRUE(meshClear(sys, obstacleAt)) << "it had gone in twice";
}

// The same scenario twice gives the same mesh, slot for slot, and the same paths.
TEST_F(NavigationSystemTest, SameScenarioSameMeshAndPaths) {
	registerObstacle("Test_NavDeterminismObstacle", 0.35F);
	struct Run {
		GroundKeeper*						 ground = pondLand();
		PlacementExecutor					 executor{AssetRegistry::Get()};
		ConstructionWorld					 cw;
		World								 world;
		TimeSystem& clock = world.registerSystem<TimeSystem>(testPlanetClock());
		NavigationSystem&					 sys = world.registerSystem<NavigationSystem>();
	};
	std::vector<glm::vec2> obstacles;
	for (int i = 0; i < 12; ++i) {
		for (int j = 0; j < 12; ++j) {
			obstacles.push_back({-20.0F + 5.3F * static_cast<float>(i), -20.0F + 5.1F * static_cast<float>(j)});
		}
	}
	const std::vector<std::pair<glm::vec2, glm::vec2>> pairs{
		{{-15.0F, -15.0F}, {45.0F, 52.0F}}, {{1.0F, 1.0F}, {28.0F, 40.0F}}, {{-18.0F, 30.0F}, {30.0F, -18.0F}}, {{2.0F, -1.0F}, {2.0F, 1.5F}}};

	auto play = [&](Run& r) {
		placeObstacles(r.executor, "Test_NavDeterminismObstacle", obstacles);
		r.sys.setGround(r.ground);
		r.sys.setPlacementData(&r.executor);
		r.sys.setConstructionWorld(&r.cw);
		addColonist(r.world, {0.0F, 0.0F}, "A");
		addColonist(r.world, {20.0F, 20.0F}, "B");
		for (int i = 0; i < 40; ++i) {
			r.world.update(0.016F);
		}
		buildRoom(r.cw, true, true);
		r.executor.removeEntity((kLanding + glm::vec2(obstacles[30].x, obstacles[30].y)).chunk(), kLanding + obstacles[30], "Test_NavDeterminismObstacle");
		for (int i = 0; i < 40; ++i) {
			r.world.update(0.016F);
		}
		r.sys.finishPendingBuilds();
		expectMeshValid(r.sys);
	};
	Run first;
	Run second;
	play(first);
	play(second);

	const PatchableMesh& a = first.sys.navMesh();
	const PatchableMesh& b = second.sys.navMesh();
	ASSERT_EQ(a.triangles().size(), b.triangles().size());
	ASSERT_EQ(a.liveTriangleCount(), b.liveTriangleCount());
	for (std::int32_t t = 0; t < static_cast<std::int32_t>(a.triangles().size()); ++t) {
		ASSERT_EQ(a.triangleLive(t), b.triangleLive(t)) << "slot " << t;
		if (!a.triangleLive(t)) {
			continue;
		}
		const geometry::nav::NavTriangle& ta = a.triangles()[static_cast<std::size_t>(t)];
		const geometry::nav::NavTriangle& tb = b.triangles()[static_cast<std::size_t>(t)];
		for (int i = 0; i < 3; ++i) {
			EXPECT_EQ(a.vertices()[ta.v[i]], b.vertices()[tb.v[i]]) << "slot " << t;
			EXPECT_EQ(ta.neighbor[i], tb.neighbor[i]) << "slot " << t;
			EXPECT_EQ(ta.edgePairWidthMm[i], tb.edgePairWidthMm[i]) << "slot " << t;
			EXPECT_EQ(ta.edgePairWallWidthMm[i], tb.edgePairWallWidthMm[i]) << "slot " << t;
			EXPECT_EQ(ta.edgePairWallWidthBlocker[i], tb.edgePairWallWidthBlocker[i]) << "slot " << t;
			EXPECT_EQ(ta.apexWallBlocker[i], tb.apexWallBlocker[i]) << "slot " << t;
			EXPECT_EQ(ta.edgeOpening[i], tb.edgeOpening[i]) << "slot " << t;
		}
		EXPECT_EQ(ta.faceBlocker, tb.faceBlocker) << "slot " << t;
		EXPECT_EQ(ta.faceOpening, tb.faceOpening) << "slot " << t;
		EXPECT_EQ(ta.wallWidthBlockerIsDoor, tb.wallWidthBlockerIsDoor) << "slot " << t;
	}
	for (const auto& [from, to] : pairs) {
		const auto pa = routeBetween(first.sys, from, to);
		const auto pb = routeBetween(second.sys, from, to);
		ASSERT_EQ(pa.has_value(), pb.has_value());
		if (pa.has_value()) {
			EXPECT_EQ(*pa, *pb);
		}
	}
	EXPECT_EQ(first.sys.generation(), second.sys.generation());
}

// --- Chunks loading and unloading ---------------------------------------------------

namespace {
	// A river along y = 6 m from far west to fordX metres east, on ground strewn with ponds: 4 m by 3 m, one every 10 m to
	// 40 m past the ford, and west of the landing and across the river as far as a band walked along the near bank sees
	// (meshBand), so the mesh is fine everywhere a search to the far bank goes and the way round the river's end takes
	// thousands of steps.
	void strewPonds(MadeUpGround& made, int fordX) {
		constexpr double kRiverY = 6.0;
		const double	 length = kRiverStretchMeters * std::ceil((fordX + 300.0) / kRiverStretchMeters);
		made.addCreek(riverAlong(kRiverY, fordX - length, fordX, 6.0));
		const int reach	 = (fordX + 40) / 10;
		const int across = static_cast<int>(kColonistRange / 10.0F) + 1;
		for (int j = -across; j <= across; ++j) {
			for (int i = -across; i <= reach; ++i) {
				const double x = 10.0 * i + 5.0;
				const double y = 10.0 * j + 5.0;
				if (std::abs(y - kRiverY) >= 8.0) {
					made.addLake({.shore = (kLanding + glm::dvec2{x, y + 1.5}).place(), .shoreMeters = 4.0, .acrossMeters = 3.0});
				}
			}
		}
	}

	const glm::vec2 kPondStart{0.0F, 0.0F};
	const glm::vec2 kPondAcross{0.0F, 10.0F}; // across the river, 10 m in a straight line
} // namespace

// The far bank of a river whose ford is 150 m east, among ponds, is about 15,000 steps round, over a
// near bank walked to the ford. The route by ticket finds it, round the ford, and every leg of the
// route is clear of water.
TEST_F(NavigationSystemTest, FarGoalIsRoutedRoundTheFord) {
	WateredGround ground{[](MadeUpGround& made) { strewPonds(made, 150); }, 300.0};
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	ConstructionWorld cw;
	sys.setGround(&ground.made.keeper());
	wireEmptyPlacement(sys);
	meshBand(world, {kPondStart, {150.0F, kPondStart.y}});
	sys.setConstructionWorld(&cw);
	settle(sys);

	const std::optional<std::vector<glm::vec2>> path = routeBetween(sys, kPondStart, kPondAcross);
	ASSERT_TRUE(path.has_value()) << "no route round the ford";
	const std::vector<glm::vec2>& route = *path;
	EXPECT_LT(glm::distance(route.back(), kPondAcross), 0.01F);
	EXPECT_GT(std::max_element(route.begin(), route.end(), [](glm::vec2 a, glm::vec2 b) { return a.x < b.x; })->x, 150.0F)
		<< "the route doesn't go round the ford";
	// A route crosses only faces isOnMesh accepts; probe each leg every 0.1 m, finer than any water here.
	for (std::size_t i = 1; i < route.size(); ++i) {
		const int probes = std::max(1, static_cast<int>(std::ceil(glm::distance(route[i - 1], route[i]) / 0.1F)));
		for (int probe = 0; probe <= probes; ++probe) {
			const glm::vec2 at = glm::mix(route[i - 1], route[i], static_cast<float>(probe) / static_cast<float>(probes));
			EXPECT_TRUE(sys.isOnMesh(kLanding + at)) << "leg " << i << " crosses water at (" << at.x << ", " << at.y << ")";
		}
	}
}

// The ford 1 km east is about 2 km round through the ponds, over a near bank walked to it, more than
// one route slice of search: a route search has no step limit, so it carries on over the ticks it
// needs and finds the way.
TEST_F(NavigationSystemTest, FordFarAroundIsRoutedOverSeveralSlices) {
	WateredGround ground{[](MadeUpGround& made) { strewPonds(made, 1000); }, 600.0, {500.0F, 0.0F}};
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	ConstructionWorld cw;
	sys.setGround(&ground.made.keeper());
	wireEmptyPlacement(sys);
	meshBand(world, {kPondStart, {1000.0F, kPondStart.y}});
	sys.setConstructionWorld(&cw);
	settle(sys);

	const nav::RouteTicket						ticket = test::requestRouteMeters(sys, kPondStart, std::array{kPondAcross}, kAgentRadius);
	std::optional<NavigationSystem::RouteAnswer> answer;
	const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(60);
	while (!answer.has_value() && std::chrono::steady_clock::now() < giveUp) {
		sys.update(0.016F);
		sys.endTick();
		answer = sys.takeRouteAnswer(ticket);
	}
	ASSERT_TRUE(answer.has_value());
	ASSERT_EQ(answer->outcome, nav::RouteOutcome::Routed);
	EXPECT_GT(answer->expansions, static_cast<std::int64_t>(nav::kRouteWorkPerSlice)) << "it fit in one slice: move the ford farther";
	EXPECT_LT(glm::distance(world::offset(kLanding, answer->waypoints.back()), kPondAcross), 0.01F);
}

// generation() moves once for a tick that brings ground in, and once for a tick that brings walls; a quiet tick after them
// leaves it.
TEST_F(NavigationSystemTest, GenerationMovesOncePerGroundOrWallJob) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	const EntityID mover = meshAround(world, {-250.0F, 0.0F}, 30.0F);
	settle(sys);
	ASSERT_FALSE(sys.inSimArea(fromLanding(250.0F, 0.0F)));
	const std::uint64_t key = sys.generation();

	ecs::setPosition(world, mover, fromLanding(250.0F, 0.0F));
	step(world, sys);
	ASSERT_TRUE(sys.inSimArea(fromLanding(250.0F, 0.0F))) << "the new ground came in";
	const std::uint64_t grounded = sys.generation();
	EXPECT_EQ(grounded, key + 1) << "ground arriving";

	buildWall(cw, {240000, 5000}, {244000, 5000});
	buildWall(cw, {240000, 10000}, {244000, 10000});
	step(world, sys);
	const std::uint64_t walled = sys.generation();
	EXPECT_EQ(walled, grounded + 1) << "walls";
	step(world, sys);
	EXPECT_EQ(sys.generation(), walled);
}

// --- Meshed ground: inSimArea, validity, water ---------------------------------

TEST_F(NavigationSystemTest, InSimAreaFalseBeforeBuild) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setConstructionWorld(&cw);
	meshAround(world, {0.0F, 0.0F}, 60.0F);

	ASSERT_FALSE(sys.hasMesh());
	EXPECT_FALSE(sys.inSimArea(fromLanding(0.0F, 0.0F)));
}

// inSimArea is the union of the limits that went in: true within the range of either of two
// overlapping limits, across the four chunks round the origin, and false past both limits'
// circumradius, a metre past the edge along an axis and along a diagonal included, and on made
// ground no limit meets.
TEST_F(NavigationSystemTest, InSimAreaIsTheUnionOfLimits) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	constexpr float kRange = 40.0F;
	const glm::vec2 a{0.0F, 0.0F};
	const glm::vec2 b{kRange * 1.25F, kRange * 0.5F};
	meshDisc(world, a, kRange);
	meshDisc(world, b, kRange);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";

	const float circumradius = groundReach(kRange);
	for (float x = a.x - 1.5F * kRange; x <= b.x + 1.5F * kRange; x += 2.0F) {
		for (float y = a.y - 1.5F * kRange; y <= b.y + 1.5F * kRange; y += 2.0F) {
			const glm::vec2 p{x, y};
			const float		da = glm::distance(p, a);
			const float		db = glm::distance(p, b);
			if (da < kRange || db < kRange) {
				EXPECT_TRUE(sys.inSimArea(kLanding + p)) << "(" << x << ", " << y << ") within a limit's range";
			} else if (da > circumradius && db > circumradius) {
				EXPECT_FALSE(sys.inSimArea(kLanding + p)) << "(" << x << ", " << y << ") past both limits";
			}
		}
	}
	EXPECT_FALSE(sys.inSimArea(kLanding + (a - glm::vec2{circumradius + 1.0F, 0.0F}))) << "a metre past the edge along an axis";
	EXPECT_FALSE(sys.inSimArea(kLanding + (a - glm::vec2{circumradius + 1.0F} * 0.70710678F))) << "a metre past the edge along a diagonal";
	const world::WorldPoint past = fromLanding(700.0F, 100.0F);
	ASSERT_NE(openLand()->groundAt(past.place(), GroundScope::Simulation), nullptr);
	EXPECT_FALSE(sys.inSimArea(past)) << "made ground no limit meets";
	EXPECT_FALSE(sys.inSimArea(kLanding + kUnmeshed));
}

// The landing meshes one limit of kLandingSightMeters round the drop, with the placed obstacles in
// it, before any mover: ground within that radius is in, and nothing past the limit's circumradius.
TEST_F(NavigationSystemTest, LandingMeshesOnlyTheDropLimit) {
	registerObstacle("Test_NavLandingObstacle", 0.4F);
	const glm::vec2						drop{100.0F, 100.0F};
	const float							circumradius =
		groundReach(NavigationSystem::kLandingSightMeters);
	const glm::vec2						inLanding	= drop + glm::vec2{NavigationSystem::kLandingSightMeters - 10.0F, 0.0F};
	const glm::vec2						pastLanding	= drop - glm::vec2{0.0F, circumradius + 10.0F};
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavLandingObstacle", {inLanding, pastLanding});
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	const LandedSpawn spawn = spawnFromLanding(sys.groupSpawnPoints(kLanding + drop, 1, 0.0F, 0.0F, kAgentRadius));
	ASSERT_EQ(spawn.points.size(), 1U);
	expectMeshValid(sys);

	for (int k = 0; k < 8; ++k) {
		const float		angle = 6.2831853F * static_cast<float>(k) / 8.0F;
		const glm::vec2 dir{std::cos(angle), std::sin(angle)};
		EXPECT_TRUE(sys.inSimArea(kLanding + (drop + dir * (NavigationSystem::kLandingSightMeters - 1.0F)))) << "direction " << k;
		EXPECT_FALSE(sys.inSimArea(kLanding + (drop + dir * (circumradius + 1.0F)))) << "direction " << k;
	}
	EXPECT_TRUE(obstacleMeshed(sys, inLanding)) << "the obstacle in the landing limit came in with it";
	EXPECT_FALSE(sys.inSimArea(kLanding + pastLanding));
}

// The placed obstacles the landing clears round the crew's points are out of the mesh when
// groupSpawnPoints returns: every member stands on clear ground, and the first tick moves nobody.
TEST_F(NavigationSystemTest, LandingClearingLeavesTheCrewOnClearGround) {
	registerObstacle("Test_NavLandingCleared", 0.4F);
	const glm::vec2		  drop{100.0F, 100.0F};
	constexpr std::size_t kCrew		  = 3;
	constexpr float		  kRing		  = 1.5F;
	constexpr float		  kClearRadius = 4.5F;
	std::vector<glm::vec2> obstacles{drop};
	for (std::size_t i = 0; i < kCrew; ++i) {
		const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(kCrew);
		obstacles.push_back(drop + kRing * glm::vec2{std::cos(angle), std::sin(angle)});
	}
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavLandingCleared", obstacles);
	World			  world;
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	world.registerSystem<TimeSystem>(testPlanetClock());
	world.registerSystem<MovementSystem>();
	world.registerSystem<PhysicsSystem>();

	const auto clearRound = [&executor](const NavigationSystem::GroupSpawn& spawn) {
		std::vector<world::WorldPoint> round{spawn.center};
		round.insert(round.end(), spawn.points.begin(), spawn.points.end());
		for (const world::WorldPoint at : round) {
			const ChunkCoordinate coord = at.chunk();
			std::vector<std::pair<std::string, world::WorldPoint>> victims;
			for (const PlacedEntity* e : executor.getChunkIndex(coord)->queryRadius(world::WorldGrid::active().metersFromMiddle(coord, at), kClearRadius)) {
				victims.emplace_back(e->defName, e->point(coord));
			}
			for (const auto& [defName, point] : victims) {
				executor.removeEntity(coord, point, defName);
			}
		}
	};
	const LandedSpawn spawn = spawnFromLanding(sys.groupSpawnPoints(kLanding + drop, kCrew, kRing, 0.0F, kAgentRadius, clearRound));
	ASSERT_EQ(spawn.points.size(), kCrew);
	expectMeshValid(sys);

	std::vector<EntityID> crew;
	for (const glm::vec2 p : spawn.points) {
		EXPECT_TRUE(meshClear(sys, p)) << "(" << p.x << ", " << p.y << ") stands in a placed obstacle";
		const EntityID member = world.createEntity();
		ecs::setPosition(world, member, kLanding + p);
		world.addComponent<AgentRadius>(member, AgentRadius{});
		world.addComponent<Velocity>(member, Velocity{{0.0F, 0.0F}});
		crew.push_back(member);
	}
	step(world, sys);
	for (std::size_t k = 0; k < crew.size(); ++k) {
		EXPECT_TRUE(isNear(world::offset(kLanding, world.getComponent<ecs::Location>(crew[k])->point), spawn.points[k])) << "member " << k << " moved on the first tick";
	}
}

TEST_F(NavigationSystemTest, IsValidPositionTrueOnWalkableFaceFalseOnWaterAndOffMesh) {
	ConstructionWorld cw;

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(pondLand());
	wireEmptyPlacement(sys);
	meshAround(world, {0.0F, 0.0F}, 60.0F);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";

	const glm::vec2 land{2.0F, 2.0F};
	ASSERT_TRUE(sys.inSimArea(kLanding + land));
	EXPECT_TRUE(meshClear(sys, land)) << "a walkable land face must be a valid position";

	const glm::vec2 water{40.0F, 40.0F};
	ASSERT_TRUE(sys.inSimArea(kLanding + water)) << "water is meshed ground";
	EXPECT_FALSE(meshClear(sys, water)) << "the water ring must not be a walkable face";
	EXPECT_FALSE(meshClear(sys, water));

	ASSERT_FALSE(sys.inSimArea(kLanding + kUnmeshed));
	EXPECT_FALSE(meshClear(sys, kUnmeshed)) << "a point off meshed ground must be invalid";
}

// --- Landing and placement -------------------------------------------------------

// Before any mover, nothing is meshed; once the ground is in, a drop point in the water
// moves to the nearest shore, and a land point stays put.
TEST_F(NavigationSystemTest, NearestTerrainWalkablePointLeavesWater) {

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	EXPECT_FALSE(sys.nearestTerrainWalkablePoint(fromLanding(40.0F, 40.0F)).has_value()) << "no ground meshed";
	sys.setGround(pondLand());
	wireEmptyPlacement(sys);
	meshAround(world, {40.0F, 40.0F}, 40.0F);
	settle(sys);

	const glm::vec2				   land{2.0F, 2.0F};
	const std::optional<glm::vec2> stay = test::metersFromLanding(sys.nearestTerrainWalkablePoint(kLanding + land));
	ASSERT_TRUE(stay.has_value());
	EXPECT_TRUE(isNear(*stay, land));

	const float					   shore = kPondShoreMeters;
	const std::optional<glm::vec2> moved = test::metersFromLanding(sys.nearestTerrainWalkablePoint(fromLanding(40.0F, 40.0F)));
	ASSERT_TRUE(moved.has_value());
	const float d = glm::distance(*moved, glm::vec2{40.0F, 40.0F});
	EXPECT_GT(d, shore - 0.5F) << "the snap must leave the water";
	EXPECT_LT(d, shore + 1.5F) << "the snap must land on the nearest shore, not somewhere far";
	const std::optional<glm::vec2> again = test::metersFromLanding(sys.nearestTerrainWalkablePoint(kLanding + *moved));
	ASSERT_TRUE(again.has_value());
	EXPECT_TRUE(isNear(*again, *moved)) << "the snapped point is itself walkable terrain";
}

// A party landing whose drop is in the water beside a shore: groupSpawnPoints meshes the ground
// it needs itself (the landing runs before the first update), and every member spawns on walkable
// ground of its own, apart from the others, and near the drop.
TEST_F(NavigationSystemTest, GroupSpawnPointsFromWaterDropAllLandOnWalkableGround) {

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(pondLand());
	wireEmptyPlacement(sys);

	// The pond's west shore is x = 32; (34, 40) is ~2 m in from it.
	const glm::vec2	 drop{34.0F, 40.0F};
	constexpr size_t kCrew		 = 6;
	constexpr float	 kRing		 = 1.5F;
	constexpr float	 kSeparation = 0.8F;
	constexpr float	 kClearance	 = 0.3F;
	const LandedSpawn spawn = spawnFromLanding(sys.groupSpawnPoints(kLanding + drop, kCrew, kRing, kSeparation, kClearance));
	expectMeshValid(sys);
	ASSERT_EQ(spawn.points.size(), kCrew);
	ASSERT_NE(test::metersFromLanding(sys.nearestTerrainWalkablePoint(kLanding + drop)), std::optional<glm::vec2>(drop)) << "the drop must be in the water";

	ConstructionWorld cw;
	sys.setConstructionWorld(&cw);
	meshAround(world, {40.0F, 40.0F}, 40.0F);
	settle(sys);

	EXPECT_TRUE(meshClear(sys, spawn.center)) << "the clearing center is on land";
	for (std::size_t i = 0; i < spawn.points.size(); ++i) {
		const glm::vec2 p = spawn.points[i];
		EXPECT_TRUE(meshClear(sys, p)) << "member " << i << " at (" << p.x << ", " << p.y << ") is not walkable";
		for (int k = 0; k < 8; ++k) {
			const float angle = 6.2831853F * static_cast<float>(k) / 8.0F;
			EXPECT_TRUE(meshClear(sys, p + glm::vec2{std::cos(angle), std::sin(angle)} * kClearance)) << "member " << i << "'s disc reaches the water";
		}
		for (std::size_t j = 0; j < i; ++j) {
			EXPECT_GE(glm::distance(p, spawn.points[j]), kSeparation - 1e-4F) << "members " << j << " and " << i << " stack";
		}
		EXPECT_LT(glm::distance(p, drop), 8.0F) << "member " << i << " landed far away";
	}

	const LandedSpawn crowd = spawnFromLanding(sys.groupSpawnPoints(kLanding + drop, 12, kRing, kSeparation, kClearance));
	ASSERT_EQ(crowd.points.size(), 12U);
	for (std::size_t i = 0; i < crowd.points.size(); ++i) {
		EXPECT_TRUE(meshClear(sys, crowd.points[i]));
		for (std::size_t j = 0; j < i; ++j) {
			EXPECT_GE(glm::distance(crowd.points[i], crowd.points[j]), kSeparation - 1e-4F);
		}
	}
}

// nearestTerrainWalkablePoint reads truth on the mesh: a point dead-center in a solid
// wall span is pushed out past the half-thickness; a point in a pathable door stays.
TEST_F(NavigationSystemTest, NearestTerrainWalkablePointStepsOutOfBuiltWallBand) {
	constexpr float kWallHalfThickness = 0.10F; // Wood/Standard, from materials.xml

	ConstructionWorld cw;
	SegmentId		  wall = buildWall(cw, {0, 0}, {6000, 0});
	OpeningId		  door = cw.addOpening(wall, 0.5F, "Door", "Wood", "Regular"); // t=0.5 -> x=3.0 m
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(door, FoundationState::Built));

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	meshAround(world, {0.0F, 0.0F}, 30.0F);
	settle(sys);

	const glm::vec2				   solid = {1.0F, 0.0F};
	const std::optional<glm::vec2> moved = test::metersFromLanding(sys.nearestTerrainWalkablePoint(kLanding + solid));
	ASSERT_TRUE(moved.has_value());
	EXPECT_GE(std::abs(moved->y - solid.y), kWallHalfThickness) << "the snap must clear the solid wall's band";

	const glm::vec2				   atDoor	   = {3.0F, 0.0F};
	const std::optional<glm::vec2> throughDoor = test::metersFromLanding(sys.nearestTerrainWalkablePoint(kLanding + atDoor));
	ASSERT_TRUE(throughDoor.has_value());
	EXPECT_TRUE(isNear(*throughDoor, atDoor)) << "a pathable door opening must stay walkable";
}

// groupSpawnPoints brings built walls in with the ground, so no member lands inside a band even
// with the drop centered on the wall and no update run yet.
TEST_F(NavigationSystemTest, GroupSpawnPointsNeverLandsInsideBuiltWallBand) {
	constexpr float kWallHalfThickness = 0.10F;

	ConstructionWorld cw;
	buildWall(cw, {5000, -8000}, {5000, 8000});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);

	const glm::vec2	 drop{5.0F, 0.0F};
	constexpr size_t kCrew		 = 8;
	constexpr float	 kRing		 = 1.0F;
	constexpr float	 kSeparation = 0.4F;
	constexpr float	 kClearance	 = 0.3F;
	const LandedSpawn spawn = spawnFromLanding(sys.groupSpawnPoints(kLanding + drop, kCrew, kRing, kSeparation, kClearance));
	ASSERT_EQ(spawn.points.size(), kCrew);

	auto insideBand = [&](glm::vec2 p) { return std::abs(p.x - 5.0F) < kWallHalfThickness; };
	EXPECT_FALSE(insideBand(spawn.center)) << "the clearing center must not sit inside the wall";
	for (std::size_t i = 0; i < spawn.points.size(); ++i) {
		const glm::vec2 p = spawn.points[i];
		EXPECT_FALSE(insideBand(p)) << "member " << i << " at (" << p.x << ", " << p.y << ") landed inside the wall";
		for (int k = 0; k < 8; ++k) {
			const float angle = 6.2831853F * static_cast<float>(k) / 8.0F;
			EXPECT_FALSE(insideBand(p + glm::vec2{std::cos(angle), std::sin(angle)} * kClearance)) << "member " << i << "'s clearance disc reaches into the wall";
		}
	}
}

// --- Whole-footprint buildability: isAreaBuildableNow and areaOnceCleared --------------------
//
// Vertex-only validity is insufficient: a footprint can have every corner on land yet span water,
// or fully enclose a pond. All use pondLand()'s pond round (40,40), 16 m square. A line across water is LineBuildableOnceClearedRefusesACreekWaterAndUnmeshedGroundNotAnObstacle.

TEST_F(NavigationSystemTest, IsAreaBuildableNowTrueWhenWhollyOnLand) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	wirePondLand(world, sys, cw);
	settle(sys);

	const std::vector<glm::vec2> onLand{{4.0F, 4.0F}, {8.0F, 4.0F}, {8.0F, 8.0F}, {4.0F, 8.0F}};
	for (const auto& v : onLand) {
		ASSERT_TRUE(meshClear(sys, v));
	}
	EXPECT_TRUE(sys.isAreaBuildableNow(test::pointsFromLanding(onLand))) << "a footprint wholly on land must be accepted";
}

TEST_F(NavigationSystemTest, IsAreaBuildableNowFalseWhenFootprintSpansWater) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	wirePondLand(world, sys, cw);
	settle(sys);

	const std::vector<glm::vec2> spanning{{28.0F, 38.0F}, {52.0F, 38.0F}, {52.0F, 42.0F}, {28.0F, 42.0F}};
	ASSERT_TRUE(meshClear(sys, spanning[0]));
	ASSERT_TRUE(meshClear(sys, spanning[1]));
	ASSERT_FALSE(meshClear(sys, {40.0F, 40.0F}));
	EXPECT_FALSE(sys.isAreaBuildableNow(test::pointsFromLanding(spanning))) << "a footprint spanning water must be rejected";
}

TEST_F(NavigationSystemTest, IsAreaBuildableNowFalseWhenFootprintEnclosesWaterPond) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	wirePondLand(world, sys, cw);
	settle(sys);

	const std::vector<glm::vec2> enclosing{{28.0F, 28.0F}, {52.0F, 28.0F}, {52.0F, 52.0F}, {28.0F, 52.0F}};
	for (const auto& v : enclosing) {
		ASSERT_TRUE(meshClear(sys, v));
	}
	ASSERT_FALSE(meshClear(sys, {40.0F, 40.0F}));
	EXPECT_FALSE(sys.isAreaBuildableNow(test::pointsFromLanding(enclosing))) << "a footprint enclosing a water pond must be rejected";
}

// Water is geography, not a clearable entity, so it blocks buildability too.
TEST_F(NavigationSystemTest, WaterBlocksBuildabilityUnlikeObstacles) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys	 = world.registerSystem<NavigationSystem>();
	wirePondLand(world, sys, cw);
	settle(sys);

	const std::vector<glm::vec2> spanning{{28.0F, 38.0F}, {52.0F, 38.0F}, {52.0F, 42.0F}, {28.0F, 42.0F}};
	const std::vector<glm::vec2> enclosing{{28.0F, 28.0F}, {52.0F, 28.0F}, {52.0F, 52.0F}, {28.0F, 52.0F}};
	const std::vector<glm::vec2> onLand{{4.0F, 4.0F}, {8.0F, 4.0F}, {8.0F, 8.0F}, {4.0F, 8.0F}};

	EXPECT_EQ(sys.areaOnceCleared(test::pointsFromLanding(spanning)), Buildability::Unbuildable);
	EXPECT_EQ(sys.areaOnceCleared(test::pointsFromLanding(enclosing)), Buildability::Unbuildable);
	EXPECT_EQ(sys.pointOnceCleared(fromLanding(40.0F, 40.0F)), Buildability::Unbuildable);
	EXPECT_EQ(sys.areaOnceCleared(test::pointsFromLanding(onLand)), Buildability::Buildable);
	EXPECT_EQ(sys.pointOnceCleared(fromLanding(6.0F, 6.0F)), Buildability::Buildable);
	EXPECT_EQ(sys.pointOnceCleared(kLanding + kUnmeshed), Buildability::NotMeshed);
	EXPECT_FALSE(sys.isPointBuildableOnceCleared(kLanding + kUnmeshed)) << "ground that isn't meshed is not buildable";

	// An area reaching off the meshed ground, whichever corner is given first: water on the part that is meshed is the answer.
	const float					 beyond = kUnmeshed.x;
	const std::vector<glm::vec2> pastTheEdge{{4.0F, 4.0F}, {beyond, 4.0F}, {beyond, 8.0F}, {4.0F, 8.0F}};
	const std::vector<glm::vec2> fromPastTheEdge{{beyond, 4.0F}, {beyond, 8.0F}, {4.0F, 8.0F}, {4.0F, 4.0F}};
	const std::vector<glm::vec2> overWaterAndPast{{beyond, 38.0F}, {beyond, 42.0F}, {28.0F, 42.0F}, {28.0F, 38.0F}};
	EXPECT_EQ(sys.areaOnceCleared(test::pointsFromLanding(pastTheEdge)), Buildability::NotMeshed);
	EXPECT_EQ(sys.areaOnceCleared(test::pointsFromLanding(fromPastTheEdge)), Buildability::NotMeshed);
	EXPECT_EQ(sys.areaOnceCleared(test::pointsFromLanding(overWaterAndPast)), Buildability::Unbuildable);
	EXPECT_FALSE(sys.isAreaBuildableNow(test::pointsFromLanding(fromPastTheEdge)));
}

TEST_F(NavigationSystemTest, IsValidPositionFalseBeforeAnyMesh) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();

	ASSERT_FALSE(sys.hasMesh());
	EXPECT_FALSE(meshClear(sys, {0.0F, 0.0F}));
}

// Dev-spawn refusal contract: every dev verb that places an entity guards on isValidPosition and,
// on false, creates NOTHING (DevCommandHandler::devSpawn's guard, exercised here).
TEST_F(NavigationSystemTest, DevSpawnGuardRefusesOffMeshCreatesOnValid) {
	ConstructionWorld cw;

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";

	auto guardedSpawn = [&](glm::vec2 at) -> bool {
		if (!meshClear(sys, at)) {
			return false;
		}
		const EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + at);
		return true;
	};
	auto entityCount = [&] {
		std::size_t n = 0;
		for (auto row : world.view<Location>()) {
			(void)row;
			++n;
		}
		return n;
	};

	const std::size_t before = entityCount();
	EXPECT_FALSE(guardedSpawn(kUnmeshed)) << "off-mesh dev-spawn must be refused";
	EXPECT_EQ(entityCount(), before);
	EXPECT_TRUE(guardedSpawn({2.0F, 2.0F})) << "on-mesh dev-spawn must be accepted";
	EXPECT_EQ(entityCount(), before + 1);
}

// --- Memory::beliefVersion bump semantics ------------------------------------

TEST(MemoryBeliefVersionTest, RememberAndForgetBumpVersion) {
	Memory				mem;
	const std::uint64_t v0 = mem.beliefVersion;

	EXPECT_TRUE(mem.rememberSegment(7));
	const std::uint64_t v1 = mem.beliefVersion;
	EXPECT_GT(v1, v0) << "first discovery should bump";

	EXPECT_FALSE(mem.rememberSegment(7));
	EXPECT_EQ(mem.beliefVersion, v1) << "re-remembering a known id must not bump";

	EXPECT_TRUE(mem.rememberOpening(3));
	const std::uint64_t v2 = mem.beliefVersion;
	EXPECT_GT(v2, v1) << "opening discovery should bump";

	EXPECT_FALSE(mem.rememberOpening(3));
	EXPECT_EQ(mem.beliefVersion, v2) << "re-remembering a known opening must not bump";

	mem.forgetSegment(7);
	const std::uint64_t v3 = mem.beliefVersion;
	EXPECT_GT(v3, v2) << "forgetting a known segment should bump";

	mem.forgetSegment(7);
	EXPECT_EQ(mem.beliefVersion, v3) << "forgetting an absent id must not bump";

	mem.clear();
	EXPECT_GT(mem.beliefVersion, v3) << "clear() should bump (monotonic), never reset";
}

// --- NavPath staleness predicate ---------------------------------------------

namespace {
	// Mirror of the predicate in AIDecisionSystem::update's replan-on-discovery loop.
	bool navPathStale(const NavPath& path, std::uint64_t beliefVersion, std::uint64_t navGeneration) {
		return path.builtBeliefVersion != beliefVersion || path.builtNavVersion != navGeneration;
	}
} // namespace

TEST(NavPathStalenessTest, DetectsBeliefAndNavDrift) {
	NavPath path;
	path.valid				= true;
	path.builtBeliefVersion = 5;
	path.builtNavVersion	= 2;

	EXPECT_FALSE(navPathStale(path, 5, 2));
	EXPECT_TRUE(navPathStale(path, 6, 2));
	EXPECT_TRUE(navPathStale(path, 5, 3));
	EXPECT_TRUE(navPathStale(path, 6, 3));
}

// --- Off-mesh recovery: AIDecisionSystem snaps a stranded colonist onto the mesh ---

namespace {
	// A minimal colonist with no Colonist tag, so it asks for nothing of its own; a colony member, so it decides as
	// the game's colonists do.
	EntityID spawnRecoverableColonist(World& world, glm::vec2 at) {
		EntityID c = world.createEntity();
		joinColony(world, c);
		ecs::setPosition(world, c, kLanding + at);
		world.addComponent<Velocity>(c, Velocity{{0.0F, 0.0F}});
		world.addComponent<MovementTarget>(c, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world.addComponent<NeedsComponent>(c, ecs::testing::shippedNeeds());
		world.addComponent<Memory>(c, Memory{});
		world.addComponent<Inventory>(c, Inventory::createForColonist());
		world.addComponent<Task>(c, Task{});
		world.addComponent<DecisionTrace>(c, DecisionTrace{});
		world.addComponent<SourceReachMemo>(c, SourceReachMemo{});
		return c;
	}
} // namespace

// A colonist who comes to stand in water is set down on the ground nearest him where he can stand, dry and clear of the shore.
TEST_F(NavigationSystemTest, OffMeshColonistSnappedOntoMesh) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& nav = world.registerSystem<NavigationSystem>();
	nav.setGround(pondLand());
	wireEmptyPlacement(nav);
	nav.setConstructionWorld(&cw);
	meshAround(world, kPond, 60.0F);
	settle(nav);

	AIDecisionSystem& ai = world.registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
	ai.setNavigationSystem(&nav);

	struct Case {
		glm::vec2 from;
		glm::vec2 toShore;
	};
	// Three metres and one from the shore they face, and farther from every other.
	for (const Case& each : {Case{{-5.0F, 1.0F}, {-3.0F, 0.0F}}, Case{{7.0F, 2.0F}, {1.0F, 0.0F}}, Case{{-1.0F, 5.0F}, {0.0F, 3.0F}}, Case{{2.0F, -7.0F}, {0.0F, -1.0F}}}) {
		const glm::vec2 start = kPond + each.from;
		SCOPED_TRACE(::testing::Message() << start.x << ", " << start.y);
		ASSERT_TRUE(nav.inSimArea(kLanding + start));
		ASSERT_FALSE(nav.isOnMesh(kLanding + start)) << "he starts in the water";
		const EntityID colonist = spawnRecoverableColonist(world, start);
		ai.update(0.016F);

		const world::WorldPoint now = world.getComponent<Location>(colonist)->point;
		EXPECT_TRUE(nav.isOnMesh(now));
		EXPECT_TRUE(nav.discFitsAt(now, kAgentRadius)) << "he stands with a foot in the water";
		const float		shore = glm::length(each.toShore);
		const glm::vec2 moved = world::offset(kLanding, now) - start;
		EXPECT_GE(glm::length(moved), shore + kAgentRadius - 0.05F);
		EXPECT_LT(glm::length(moved), shore + kAgentRadius + 0.1F) << "there was nearer ground";
		EXPECT_GT(glm::dot(moved, each.toShore) / (glm::length(moved) * shore), 0.99F) << "over the nearest shore";
		world.destroyEntity(colonist);
	}
}

// A colonist standing in an obstacle stands on the obstacle's face of the mesh, which the forward snap moves
// him out of, not off the mesh: the stranded recovery leaves him where he is.
TEST_F(NavigationSystemTest, ColonistInAObstacleIsNotStranded) {
	registerObstacle("Test_NavRecoveryObstacle", 0.8F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						obstacleAt{10.0F, 10.0F};
	placeObstacles(executor, "Test_NavRecoveryObstacle", {obstacleAt});

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& nav = world.registerSystem<NavigationSystem>();
	wireArea(world, nav);
	nav.setPlacementData(&executor);
	nav.setConstructionWorld(&cw);
	settle(nav);

	AIDecisionSystem& ai = world.registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
	ai.setNavigationSystem(&nav);
	ASSERT_FALSE(meshClear(nav, obstacleAt)) << "the obstacle is not clear ground";
	ASSERT_TRUE(nav.isOnMesh(kLanding + obstacleAt)) << "but a mover may stand in it";

	EntityID colonist = spawnRecoverableColonist(world, obstacleAt);
	ai.update(0.016F);
	EXPECT_TRUE(isNear(world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point), obstacleAt));
}

// The radius overload of nearestPathablePoint clears the BUILT-wall collision band, so the snap
// and WallCollisionSystem never oscillate (the colonist-wall-trap fix).
TEST_F(NavigationSystemTest, RecoverySnapClearsWallCollisionBand) {
	ConstructionWorld cw;
	buildWall(cw, {0, 0}, {4000, 0});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";

	const float kWallHalfThickness = 0.10F;
	const float kClearance		   = kWallHalfThickness + kAgentRadius;

	const glm::vec2				   nearWall{2.0F, 0.15F};
	const std::optional<glm::vec2> clearSnap = test::metersFromLanding(sys.nearestPathablePoint(kLanding + nearWall, kAgentRadius));
	ASSERT_TRUE(clearSnap.has_value());
	EXPECT_TRUE(meshClear(sys, *clearSnap));
	EXPECT_GE(std::abs(clearSnap->y), kClearance) << "band-aware snap landed inside the wall collision band";
	EXPECT_LT(std::abs(nearWall.y), kClearance) << "test setup: the input point should start inside the band";
}

// A built wall across an edge of the cube, and one across longitude 180, read the same from both sides: where a disc fits, the
// faces groundNear finds from one side, and the boxes of the patch a door in it makes.
TEST_F(NavigationSystemTest, BuiltWallAcrossACubesEdgeAndLongitude180) {
	for (const world::test::TestPlace& place :
		 {world::test::TestPlace{"an edge of the cube", 20.0, 45.0}, world::test::TestPlace{"longitude 180", 20.0, 180.0}}) {
		SCOPED_TRACE(place.name);
		const world::test::TestPoints at{world::test::pointAt(place)};
		const world::Frame			  frame = world::Frame::at(at.origin);
		MadeUpGround				  ground(world::WorldGrid::active().planet());
		ground.stand(at.origin.place(), 600.0);
		placeEveryChunk(ground.keeper());
		PlacementExecutor executor(AssetRegistry::Get());
		placeNothingElsewhere(executor, world::test::chunksAround(at.origin.chunk(), 2));

		ConstructionWorld		  cw;
		const SegmentCommitResult wall = cw.commitSegment(frame, {-2000, 0}, {2000, 0}, "Wood", "Standard", kInvalidFoundation, cw.version());
		ASSERT_TRUE(wall.ok());
		ASSERT_EQ(wall.createdSegments.size(), 1U);
		ASSERT_TRUE(cw.setSegmentState(wall.id, FoundationState::Built));

		World world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		NavigationSystem& sys = world.registerSystem<NavigationSystem>();
		sys.setGround(&ground.keeper());
		sys.setPlacementData(&executor);
		sys.setConstructionWorld(&cw);
		const EntityID mover = world.createEntity();
		ecs::setPosition(world, mover, at(-5.0, 0.0));
		world.addComponent<AgentRadius>(mover, AgentRadius{});
		settle(sys);

		constexpr float kClearance = 0.10F + kAgentRadius;
		for (const double x : {-1.0, 1.0}) {
			EXPECT_FALSE(sys.discFitsAt(at(x, 0.15), kAgentRadius)) << "by the wall at " << x;
			EXPECT_TRUE(sys.discFitsAt(at(x, 1.5), kAgentRadius)) << "clear of the wall at " << x;
			const std::optional<world::WorldPoint> snapped = sys.nearestPathablePoint(at(x, 0.15), kAgentRadius);
			ASSERT_TRUE(snapped.has_value()) << x;
			EXPECT_GE(frame.meters(*snapped).y, kClearance - kPlaceRoundingMeters) << x;
			EXPECT_NEAR(frame.meters(*snapped).x, x, 0.05) << "straight out from the wall";
		}
		EXPECT_TRUE(sys.isAreaBuildableNow({at(-1.0, -6.0), at(1.0, -6.0), at(1.0, -4.0), at(-1.0, -4.0)}));

		// All of the wall, 4 m by 0.2 m, found from west of the line.
		const nav::globe::GroundNear near = sys.groundNear(frame, {-3.0F, -1.0F}, {3.0F, 1.0F}, {at(-1.0, -0.8)}, {});
		double						 blockedArea = 0.0;
		for (const geometry::Ring& face : near.blocked) {
			blockedArea += geometry::signedAreaSquareMeters(face);
			for (const Vec2i64& corner : face) {
				EXPECT_LE(std::abs(corner.x), 2000 + ecs::test::kPlaceRoundingMillimeters);
				EXPECT_LE(std::abs(corner.y), 100 + ecs::test::kPlaceRoundingMillimeters);
			}
		}
		EXPECT_NEAR(blockedArea, 4.0 * 0.2, 8.4 * static_cast<double>(kPlaceRoundingMeters));

		[[maybe_unused]] const auto wallsBoxes = sys.takeLandedPatchBoxes();
		const OpeningId				door = cw.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, kInvalidOpening);
		ASSERT_TRUE(cw.setOpeningState(door, FoundationState::Built));
		settle(sys);
		const std::vector<geometry::globe::SpaceBox> boxes = sys.takeLandedPatchBoxes();
		const auto									 inABox = [&](const world::WorldPoint& point) {
			 const geometry::globe::SpaceBox spot = geometry::globe::boxAt(world::WorldGrid::active().planet(), geometry::globe::directionOf(point.place()));
			 return std::ranges::any_of(boxes, [&](const geometry::globe::SpaceBox& box) { return box.meets(spot); });
		};
		for (const double x : {-0.4, 0.4}) {
			EXPECT_TRUE(inABox(at(x, 0.0))) << "the doorway at " << x;
		}
		EXPECT_FALSE(inABox(at(0.0, 5000.0)));
	}
}

// A target inside a built wall (a door not yet built in a sealed room's wall, a thick wall's centreline)
// is stood beside, one spot each side of the wall, nearest the asker first, each clear of the wall as
// the recovery snap reads it. Open ground the disc fits, a wall still a blueprint's included, is its own stand
// point; floor the disc does not fit is stood beside where it does, on its side of every wall.
TEST_F(NavigationSystemTest, StandPointsBesideATargetInABuiltWall) {
	ConstructionWorld cw;
	const SegmentId	  north = buildRoom(cw, /*withOpening=*/false, /*pathableOpening=*/false);
	ASSERT_NE(cw.addOpening(north, 0.5F, "Door", "Wood", "Regular"), kInvalidOpening);
	const SegmentCommitResult heavy = cw.commitSegment(construction::test::landingFrame(), {0, -6000}, {4000, -6000}, "Wood", "Heavy", kInvalidFoundation, cw.version());
	ASSERT_TRUE(heavy.ok());
	for (const SegmentId id : heavy.createdSegments) {
		cw.setSegmentState(id, FoundationState::Built);
	}
	const SegmentCommitResult blueprintWall = cw.commitSegment(construction::test::landingFrame(), {0, -12000}, {4000, -12000}, "Wood", "Standard", kInvalidFoundation, cw.version());
	ASSERT_TRUE(blueprintWall.ok());
	buildWall(cw, {6000, -9000}, {9000, -9000});
	buildWall(cw, {6000, -9700}, {9000, -9700});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh()) << "navmesh never built";

	const glm::vec2 doorAt{2.0F, 0.0F};
	const auto		expectBeside = [&](const std::vector<glm::vec2>& stands, glm::vec2 target, float halfThickness, const char* what) {
		 ASSERT_EQ(stands.size(), 2U) << what << ": a spot each side";
		 for (std::size_t side = 0; side < stands.size(); ++side) {
			 const glm::vec2 stand = stands[side];
			 EXPECT_TRUE(sys.isValidPosition(kLanding + stand)) << what << " side " << side;
			 EXPECT_GE(std::abs(stand.y - target.y), halfThickness + kAgentRadius) << what << ": clear of the wall, side " << side;
			 EXPECT_LT(glm::distance(stand, target), halfThickness + 2.0F * kAgentRadius) << what << ": beside it, side " << side;
			 EXPECT_TRUE(isNear(sys.nearestPathablePoint(kLanding + stand, kAgentRadius).value(), stand)) << what << ": the snap keeps it, side " << side;
		 }
		 EXPECT_LT((stands[0].y - target.y) * (stands[1].y - target.y), 0.0F) << what << ": one each side";
	};

	const std::vector<glm::vec2> fromOutside = standsFromLanding(sys.standPointsBeside(kLanding + doorAt, fromLanding(2.0F, -3.0F), kAgentRadius));
	expectBeside(fromOutside, doorAt, 0.10F, "the door");
	ASSERT_EQ(fromOutside.size(), 2U);
	EXPECT_LT(fromOutside[0].y, 0.0F) << "asked from outside, the outside first";
	const std::vector<glm::vec2> fromInside = standsFromLanding(sys.standPointsBeside(kLanding + doorAt, fromLanding(2.0F, 1.5F), kAgentRadius));
	ASSERT_EQ(fromInside.size(), 2U);
	EXPECT_GT(fromInside[0].y, 0.0F) << "asked from inside, the inside first";

	expectBeside(standsFromLanding(sys.standPointsBeside(fromLanding(2.0F, -6.0F), fromLanding(2.0F, -8.0F), kAgentRadius)), {2.0F, -6.0F}, 0.15F, "the heavy wall");

	const glm::vec2 open{2.0F, -3.0F};
	const glm::vec2 blueprint{2.0F, -12.0F};
	for (const glm::vec2 target : {open, blueprint}) {
		const std::vector<glm::vec2> stands = standsFromLanding(sys.standPointsBeside(kLanding + target, fromLanding(2.0F, -9.0F), kAgentRadius));
		ASSERT_EQ(stands.size(), 1U);
		EXPECT_TRUE(isNear(stands[0], target)) << "ground he can stand on is its own stand point";
	}

	// Floor 6 cm from the heavy wall's face: his disc does not fit there, so he stands where it does (WOR-1244).
	const float		  heavyFace = -6.0F + 0.15F;
	const glm::vec2	  againstFace{1.0F, heavyFace + 0.06F};
	const std::vector<glm::vec2> atFace = standsFromLanding(sys.standPointsBeside(kLanding + againstFace, fromLanding(1.0F, -3.0F), kAgentRadius));
	ASSERT_EQ(atFace.size(), 1U);
	EXPECT_GE(atFace[0].y - heavyFace, kAgentRadius) << "the disc clears the wall's face";
	EXPECT_LT(glm::distance(atFace[0], againstFace), 2.0F * kAgentRadius) << "beside the target";
	EXPECT_TRUE(isNear(sys.nearestPathablePoint(kLanding + atFace[0], kAgentRadius).value(), atFace[0])) << "the snap keeps it";
	EXPECT_FALSE(sys.discFitsAt(kLanding + againstFace, kAgentRadius)) << "the disc does not fit against the face";
	EXPECT_TRUE(sys.discFitsAt(kLanding + atFace[0], kAgentRadius));
	EXPECT_TRUE(sys.discFitsAt(kLanding + open, kAgentRadius));

	// Floor in the room's inner corner, 5 cm from both faces: stood at where the disc clears both walls, inside the room.
	const glm::vec2	  inCorner{4.0F - 0.15F, 3.0F - 0.15F};
	const std::vector<glm::vec2> atCorner = standsFromLanding(sys.standPointsBeside(kLanding + inCorner, fromLanding(2.0F, 1.5F), kAgentRadius));
	ASSERT_EQ(atCorner.size(), 1U);
	EXPECT_GE(4.0F - 0.10F - atCorner[0].x, kAgentRadius) << "clear of the east wall";
	EXPECT_GE(3.0F - 0.10F - atCorner[0].y, kAgentRadius) << "clear of the south wall";
	EXPECT_LT(glm::distance(atCorner[0], inCorner), 2.0F * kAgentRadius) << "beside the target";

	// Floor 5 cm past the heavy wall's free end: stood further out past its flat cap, not round on either face.
	const glm::vec2	  pastTheEnd{4.0F + 0.05F, -6.0F};
	const std::vector<glm::vec2> atEnd = standsFromLanding(sys.standPointsBeside(kLanding + pastTheEnd, fromLanding(6.0F, -6.0F), kAgentRadius));
	ASSERT_EQ(atEnd.size(), 1U);
	EXPECT_GE(atEnd[0].x - 4.0F, kAgentRadius) << "clear of the wall's end";
	EXPECT_LT(glm::distance(atEnd[0], pastTheEnd), 2.0F * kAgentRadius) << "beside the target";
	EXPECT_TRUE(sys.discFitsAt(kLanding + atEnd[0], kAgentRadius));

	// discFitsAt is the no-search form of asking whether nearestPathablePoint keeps a point: the same answer on a grid
	// round the room's south-east corner and the heavy wall's free end.
	for (const glm::vec2 centre : {glm::vec2{4.0F, 3.0F}, glm::vec2{4.0F, -6.0F}}) {
		for (int i = -10; i <= 10; ++i) {
			for (int j = -10; j <= 10; ++j) {
				const glm::vec2 point = centre + 0.07F * glm::vec2{static_cast<float>(i), static_cast<float>(j)};
				EXPECT_EQ(sys.discFitsAt(kLanding + point, kAgentRadius), sys.nearestPathablePoint(kLanding + point, kAgentRadius) == std::optional<world::WorldPoint>(kLanding + point))
					<< "at (" << point.x << ", " << point.y << ")";
			}
		}
	}

	// Floor in a gap between two walls too narrow for his disc: the nearest place the disc fits is past a
	// wall, and a floor target is never worked through a wall, so it has no stand point.
	const glm::vec2				   inGap{7.5F, -9.0F - 0.15F};
	const std::optional<glm::vec2> pastAWall = test::metersFromLanding(sys.nearestPathablePoint(kLanding + inGap, kAgentRadius));
	ASSERT_TRUE(pastAWall.has_value());
	ASSERT_LT(glm::distance(*pastAWall, inGap), 2.0F * kAgentRadius) << "test setup: the disc fits within its width, past the wall";
	EXPECT_TRUE(sys.standPointsBeside(kLanding + inGap, fromLanding(7.5F, -3.0F), kAgentRadius).empty());

	// The blueprint wall built: floor beside it, its own stand point while the wall was a blueprint, is now stood off it.
	const glm::vec2 besideBlueprint{1.0F, -12.0F + 0.15F};
	EXPECT_TRUE(isNear(sys.standPointsBeside(kLanding + besideBlueprint, fromLanding(1.0F, -10.0F), kAgentRadius).nearest().value(), besideBlueprint));
	for (const SegmentId id : blueprintWall.createdSegments) {
		cw.setSegmentState(id, FoundationState::Built);
	}
	settle(sys);
	const std::optional<glm::vec2> besideBuilt = test::metersFromLanding(sys.standPointsBeside(kLanding + besideBlueprint, fromLanding(1.0F, -10.0F), kAgentRadius).nearest());
	ASSERT_TRUE(besideBuilt.has_value());
	EXPECT_GE(besideBuilt->y - (-12.0F + 0.10F), kAgentRadius) << "the walls it reads follow the construction world";
}

// A colonist off meshed ground is left exactly where it stands.
TEST_F(NavigationSystemTest, UnmeshedColonistNotRelocated) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& nav = world.registerSystem<NavigationSystem>();
	wireArea(world, nav);
	nav.setConstructionWorld(&cw);
	settle(nav);
	ASSERT_TRUE(nav.hasMesh()) << "navmesh never built";

	AIDecisionSystem& ai = world.registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
	ai.setNavigationSystem(&nav);

	ASSERT_FALSE(nav.inSimArea(kLanding + kUnmeshed));
	EntityID colonist = spawnRecoverableColonist(world, kUnmeshed);
	ai.update(0.016F);

	const auto* location = world.getComponent<Location>(colonist);
	ASSERT_NE(location, nullptr);
	EXPECT_TRUE(isNear(location->point, kUnmeshed)) << "a colonist off meshed ground must NOT be relocated";
}

// --- nearestPathablePoint: where the dev spawn puts a thing asked for at a point ------

TEST_F(NavigationSystemTest, NearestPathablePointOfClearGroundIsThePointItself) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);

	const glm::vec2 origin{2.0F, 2.0F};
	ASSERT_TRUE(meshClear(sys, origin));
	const std::optional<glm::vec2> result = test::metersFromLanding(sys.nearestPathablePoint(kLanding + origin));
	ASSERT_TRUE(result.has_value());
	EXPECT_TRUE(isNear(*result, origin));
}

// A point in the pond: the nearest shore, on the mesh.
TEST_F(NavigationSystemTest, NearestPathablePointInAPondIsOnTheShore) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wirePondLand(world, sys, cw);
	settle(sys);

	const glm::vec2 origin{40.0F, 40.0F};
	ASSERT_FALSE(meshClear(sys, origin));
	const std::optional<glm::vec2> result = test::metersFromLanding(sys.nearestPathablePoint(kLanding + origin));
	ASSERT_TRUE(result.has_value());
	EXPECT_TRUE(meshClear(sys, *result));
}

// With nothing pending finishPendingBuilds changes nothing; after an edit it returns with the
// patch applied.
TEST_F(NavigationSystemTest, FinishPendingBuildsIsANoOpUntilAnInputChanges) {
	ConstructionWorld cw;

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	addColonist(world, {6.0F, 6.0F}, "Anchor");
	sys.setConstructionWorld(&cw);
	wireArea(world, sys);
	settle(sys);
	ASSERT_TRUE(sys.hasMesh());

	const std::uint64_t settled = sys.generation();
	settle(sys);
	EXPECT_FALSE(sys.isBuilding());
	EXPECT_EQ(sys.generation(), settled) << "nothing pending: nothing patched";

	buildWall(cw, {5000, 5000}, {8000, 5000});
	settle(sys);
	EXPECT_FALSE(sys.isBuilding());
	EXPECT_GT(sys.generation(), settled) << "the wall edit's patch landed before returning";
}

// --- Forward snap -------------------------------------------------------------------

namespace {
	// A colonist (with the Colonist tag) on a route, or none when `route` is empty.
	EntityID routedColonist(World& world, glm::vec2 at, const std::vector<glm::vec2>& route, std::size_t current = 1) {
		const EntityID e = addColonist(world, at, "Snap");
		if (!route.empty()) {
			NavPath path;
			path.waypoints = test::pointsFromLanding(route);
			path.current   = current;
			path.valid	   = true;
			world.addComponent<NavPath>(e, std::move(path));
		}
		return e;
	}

	class ForwardSnapTest : public NavigationSystemTest {
	  protected:
		void SetUp() override {
			NavigationSystemTest::SetUp();
			registerObstacle("Test_NavSnapObstacle", 0.8F);
			world.registerSystem<TimeSystem>(testPlanetClock());
			sys = &world.registerSystem<NavigationSystem>();
			sys->setGround(openLand());
			meshAround(world, {0.0F, 0.0F}, 60.0F);
			sys->setPlacementData(&executor);
			sys->setConstructionWorld(&cw);
			placeObstacles(executor, "Test_NavSnapObstacle", {kObstacle});
			settle(*sys);
			ASSERT_FALSE(meshClear(*sys, kObstacle));
		}

		static constexpr glm::vec2 kObstacle{10.0F, 10.0F};

		PlacementExecutor					executor{AssetRegistry::Get()};
		ConstructionWorld					cw;
		World								world;
		NavigationSystem*					sys = nullptr;
	};
} // namespace

// On walkable ground with a route clear of obstacles, nothing moves and the route is kept.
TEST_F(ForwardSnapTest, ClearRouteOnWalkableGroundIsKept) {
	const glm::vec2 at{0.0F, 0.0F};
	const EntityID	colonist = routedColonist(world, at, {at, {5.0F, 0.0F}});
	step(world, *sys);
	EXPECT_TRUE(isNear(world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point), at));
	EXPECT_EQ(world.getComponent<NavPath>(colonist)->current, 1u);
}

// On walkable ground with a wall built across the route ahead, the AI replans from where it stands: a
// route stamped with the new generation that goes round the wall.
TEST_F(ForwardSnapTest, RouteBlockedAheadIsReplannedFromWhereItStands) {
	AIDecisionSystem& ai =
		world.registerSystem<AIDecisionSystem>(AssetRegistry::Get(), assets::RecipeRegistry::Get());
	ai.setNavigationSystem(sys);
	const glm::vec2 at{-16.0F, 20.0F};
	const glm::vec2 goal{-4.0F, 20.0F};
	const glm::vec2 across{-10.0F, 20.0F};
	const EntityID	colonist = spawnRecoverableColonist(world, at);
	world.addComponent<Colonist>(colonist, Colonist{"Replanner"});
	ai.enterControl(colonist);
	ASSERT_TRUE(ai.issuePlayerMoveOrder(colonist, kLanding + goal).has_value());
	const auto routed = [&] {
		const NavPath* p = world.getComponent<NavPath>(colonist);
		return p != nullptr && p->valid && p->builtNavVersion == sys->generation();
	};
	for (int i = 0; i < 10 && !routed(); ++i) {
		step(world, *sys);
	}
	ASSERT_TRUE(routed()) << "no route";
	const NavPath& path = *world.getComponent<NavPath>(colonist);
	ASSERT_EQ(path.waypoints.size(), 2u) << "straight through where the wall will stand";

	// Routes are planned over what the colonist knows: he sees the wall go up.
	const SegmentId wall = buildWall(cw, mm((across - glm::vec2{0.0F, 3.0F})), mm((across + glm::vec2{0.0F, 3.0F})));
	world.getComponent<Memory>(colonist)->rememberSegment(wall);
	for (int i = 0; i < 10; ++i) {
		step(world, *sys);
	}
	ASSERT_TRUE(wallAt(*sys, across)) << "the wall across the route is in";
	EXPECT_TRUE(isNear(world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point), at));
	ASSERT_TRUE(path.valid);
	EXPECT_EQ(path.builtNavVersion, sys->generation()) << "not replanned";
	EXPECT_TRUE(isNear(path.waypoints[0], at)) << "replanned from where it stands";
	for (std::size_t k = 0; k + 1 < path.waypoints.size(); ++k) {
		for (int i = 0; i <= 20; ++i) {
			const glm::vec2 p = world::offset(kLanding, path.waypoints[k]) + (world::offset(kLanding, path.waypoints[k + 1]) - world::offset(kLanding, path.waypoints[k])) * (static_cast<float>(i) / 20.0F);
			EXPECT_TRUE(meshClear(*sys, p) && !wallAt(*sys, p)) << "the new route crosses the wall at (" << p.x << ", " << p.y << ")";
		}
	}
}

// Inside an obstacle with a route, it moves to the first point along the rest of the route that is
// walkable with its clearance: ahead of where it stood, never behind.
TEST_F(ForwardSnapTest, InsideObstacleWithRouteMovesForward) {
	const glm::vec2 at{9.7F, 10.0F};
	const EntityID	colonist = routedColonist(world, at, {{6.0F, 10.0F}, {14.0F, 10.0F}, {14.0F, 16.0F}});
	step(world, *sys);
	const glm::vec2 now = world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point);
	EXPECT_TRUE(meshClear(*sys, now));
	EXPECT_NEAR(now.y, 10.0F, test::kPlaceRoundingMeters) << "on the route";
	EXPECT_GT(now.x, kObstacle.x + 0.8F + kAgentRadius) << "past the obstacle with its clearance";
	EXPECT_LT(now.x, kObstacle.x + 0.8F + kAgentRadius + 0.3F) << "the first clear point, not a later one";
	EXPECT_EQ(world.getComponent<NavPath>(colonist)->current, 1u);
}

// A wall the mover hasn't seen runs across its route just past the obstacle. No point before the wall
// clears, and nothing past it is a candidate, so it stays where it is and its route goes stale.
TEST_F(ForwardSnapTest, WallBeyondTheObstacleStopsTheWalk) {
	buildWall(cw, {11300, 7000}, {11300, 13000});
	settle(*sys);
	const glm::vec2 at{9.7F, 10.0F};
	const EntityID	colonist = routedColonist(world, at, {{6.0F, 10.0F}, {14.0F, 10.0F}, {14.0F, 16.0F}});
	world.getComponent<NavPath>(colonist)->builtNavVersion = sys->generation();
	step(world, *sys);
	EXPECT_TRUE(isNear(world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point), at));
	EXPECT_EQ(world.getComponent<NavPath>(colonist)->current, 1u);
	EXPECT_NE(world.getComponent<NavPath>(colonist)->builtNavVersion, sys->generation()) << "the route isn't stale";
}

// The rest of the route lies inside the obstacle: no point ahead clears, so it stays and its route goes
// stale; the nearest walkable point, which may be behind it, is only for a mover with no route.
TEST_F(ForwardSnapTest, RouteEndingInsideTheObstacleStays) {
	const glm::vec2 at{9.7F, 10.0F};
	const EntityID	colonist = routedColonist(world, at, {{6.0F, 10.0F}, {9.9F, 10.0F}});
	world.getComponent<NavPath>(colonist)->builtNavVersion = sys->generation();
	step(world, *sys);
	EXPECT_TRUE(isNear(world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point), at));
	EXPECT_NE(world.getComponent<NavPath>(colonist)->builtNavVersion, sys->generation()) << "the route isn't stale";
}

// Inside an obstacle with no route, it goes to the nearest walkable point.
TEST_F(ForwardSnapTest, InsideObstacleWithoutRouteTakesNearestWalkable) {
	const glm::vec2 at{9.7F, 10.0F};
	const EntityID	colonist = routedColonist(world, at, {});
	step(world, *sys);
	const glm::vec2 now = world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point);
	EXPECT_TRUE(meshClear(*sys, now));
	EXPECT_LT(glm::distance(now, at), 1.5F) << "the nearest walkable point, not a far one";
}

// Any mover is snapped, not only a colonist: an entity with a position and a radius and nothing
// else, inside the obstacle on a route, moves forward along it like a colonist does.
TEST_F(ForwardSnapTest, MoverThatIsNotAColonistMovesForward) {
	const glm::vec2 at{9.7F, 10.0F};
	const EntityID	mover = world.createEntity();
	ecs::setPosition(world, mover, kLanding + at);
	world.addComponent<AgentRadius>(mover, AgentRadius{});
	NavPath path;
	path.waypoints = test::pointsFromLanding({{6.0F, 10.0F}, {14.0F, 10.0F}});
	path.current   = 1;
	path.valid	   = true;
	world.addComponent<NavPath>(mover, std::move(path));
	step(world, *sys);
	const glm::vec2 now = world::offset(kLanding, world.getComponent<ecs::Location>(mover)->point);
	EXPECT_TRUE(meshClear(*sys, now));
	EXPECT_NEAR(now.y, 10.0F, test::kPlaceRoundingMeters) << "on the route";
	EXPECT_GT(now.x, kObstacle.x + 0.8F + kAgentRadius) << "past the obstacle, ahead";
}

// Inside an obstacle with no route but moving east, it steps out ahead of itself, though the nearest
// clear ground is west, behind it.
TEST_F(ForwardSnapTest, MovingWithoutRouteNeverStepsBehind) {
	const glm::vec2 at{9.7F, 10.0F};
	const EntityID	colonist = routedColonist(world, at, {});
	world.addComponent<Velocity>(colonist, Velocity{{2.0F, 0.0F}});
	step(world, *sys);
	const glm::vec2 now = world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point);
	EXPECT_NE(now, at) << "snapped out of the obstacle";
	EXPECT_TRUE(meshClear(*sys, now));
	EXPECT_GT(now.x, at.x - 1e-3F) << "behind it";
}

// A colonist walking a move order is shoved off his route into a placed obstacle beside it. He is
// moved forward along his route, keeps the order, never steps back and gets there.
TEST_F(NavigationSystemTest, WalkerShovedIntoAnObstacleKeepsItsTask) {
	{
		registerObstacle("Test_NavWalkerObstacle", 0.4F);
		PlacementExecutor					executor(AssetRegistry::Get());
		const glm::vec2						obstacleAt{12.0F, 6.5F}; // clear of the straight route along y = 5
		placeObstacles(executor, "Test_NavWalkerObstacle", {obstacleAt});
		ConstructionWorld					cw;
		World								world;
		NavigationSystem&					nav = world.registerSystem<NavigationSystem>();
		nav.setGround(openLand());
		nav.setPlacementData(&executor);
		nav.setConstructionWorld(&cw);
		settle(nav);

		AIDecisionSystem& ai = world.registerSystem<AIDecisionSystem>(AssetRegistry::Get(), assets::RecipeRegistry::Get());
		ai.setNavigationSystem(&nav);
		world.registerSystem<TimeSystem>(testPlanetClock());
		world.registerSystem<MovementSystem>();
		world.registerSystem<PhysicsSystem>();
		auto& collision = world.registerSystem<PlacedObstacleCollisionSystem>();
		collision.setPlacementData(&executor);
		collision.setDetailSource(&nav);

		const glm::vec2 start{2.0F, 5.0F};
		const glm::vec2 goal{22.0F, 5.0F};
		const EntityID	colonist = spawnRecoverableColonist(world, start);
		world.addComponent<Colonist>(colonist, Colonist{"Walker"});
		world.addComponent<AgentRadius>(colonist, AgentRadius{kAgentRadius, 1.0F});
		settle(nav);
		NeedsComponent& needs = *world.getComponent<NeedsComponent>(colonist);
		for (const std::string_view need : {"hunger", "thirst", "energy", "bladder", "digestion"}) {
			needs.get(need).value = 100.0F;
		}
		ai.enterControl(colonist);
		ASSERT_TRUE(ai.issuePlayerMoveOrder(colonist, kLanding + goal).has_value());

		ASSERT_FALSE(meshClear(nav, obstacleAt)) << "the obstacle came in with the walker's ground";

		constexpr float kTick = 0.1F;
		const Location& position = *world.getComponent<Location>(colonist);
		while (world::offset(kLanding, position.point).x < obstacleAt.x - 0.2F) {
			world.update(kTick);
		}
		ASSERT_LT(std::abs(world::offset(kLanding, position.point).y - start.y), 0.05F) << "walking the straight route";

		const Task& task = *world.getComponent<Task>(colonist);
		ecs::setPosition(world, colonist, kLanding + glm::vec2{world::offset(kLanding, position.point).x, obstacleAt.y});
		ASSERT_FALSE(nav.isValidPosition(kLanding + (world::offset(kLanding, position.point)))) << "shoved into the obstacle";
		float lastX = world::offset(kLanding, position.point).x;

		for (int i = 0; i < 100 && glm::distance(world::offset(kLanding, position.point), goal) > 0.3F; ++i) {
			world.update(kTick);
			expectMeshValid(nav);
			ASSERT_GE(world::offset(kLanding, position.point).x, lastX - 1e-4F) << "tick " << i << ": moved back";
			ASSERT_TRUE(isNear(task.targetPosition, goal)) << "tick " << i << ": the move order was dropped";
			lastX = world::offset(kLanding, position.point).x;
		}
		EXPECT_LT(glm::distance(world::offset(kLanding, position.point), goal), 0.3F) << "never got there";
	}
}

// --- Nothing leaves ------------------------------------------------------------------

// There is no cap on the placed obstacles the mesh holds and no way to trim it: the constructor
// takes no budget. A mover walking the length of a 600 m strip of 2400
// placed obstacles leaves behind it every one it ever brought in, and the count only grows, tick by tick. The strip is more
// than twice as long as the range a mover keeps ground in (kMoverFarFloorMeters), so its start is far out of his.
TEST_F(NavigationSystemTest, NothingIsRemovedHoweverMuchIsMeshed) {
	static_assert(!std::is_constructible_v<NavigationSystem, std::size_t>, "the mesh takes no obstacle budget");
	static_assert(![]<typename T>() { return requires { T::kDetailRingBudget; }; }.template operator()<NavigationSystem>(),
				  "the mesh has no obstacle cap");
	registerObstacle("Test_NavStripObstacle", 0.3F);
	PlacementExecutor					executor(AssetRegistry::Get());
	std::vector<glm::vec2>				obstacles; // one every 4 m, sixteen across, all within his sight as he passes
	for (float x = -200.0F; x < 400.0F; x += 4.0F) {
		for (float y = -22.0F; y < 42.0F; y += 4.0F) {
			obstacles.push_back({x + 2.0F, y});
		}
	}
	placeObstacles(executor, "Test_NavStripObstacle", obstacles);

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	const EntityID mover = addColonist(world, {-190.0F, 8.0F}, "Walker");
	settle(sys);

	const auto		  inMesh = [&](glm::vec2 t) { return sys.inSimArea(kLanding + t) && !meshClear(sys, t); };
	std::vector<bool> was(obstacles.size());
	std::size_t		  count = 0;
	for (const Location& position = *world.getComponent<Location>(mover); world::offset(kLanding, position.point).x < 390.0F;
		 ecs::setPosition(world, mover, kLanding + (world::offset(kLanding, position.point) + glm::vec2{4.0F, 0.0F}))) {
		world.update(0.016F);
		std::size_t now = 0;
		for (std::size_t k = 0; k < obstacles.size(); ++k) {
			const bool in = inMesh(obstacles[k]);
			ASSERT_TRUE(in || !was[k]) << "the obstacle at x = " << obstacles[k].x << " left, mover at " << world::offset(kLanding, position.point).x;
			was[k] = in;
			now += in ? 1 : 0;
		}
		ASSERT_GE(now, count);
		count = now;
	}
	settle(sys);
	EXPECT_EQ(std::count(was.begin(), was.end(), true), static_cast<std::ptrdiff_t>(obstacles.size())) << "the whole strip is meshed";
	EXPECT_TRUE(inMesh(obstacles.front())) << "the far end the mover started at";
}

// Placed obstacles arrive ahead of a mover walking dense ground: at 2 m/s, every tick, every obstacle
// within 3 m of him is already in the mesh.
TEST_F(NavigationSystemTest, ObstaclesArriveAheadOfAWalkingMover) {
	registerObstacle("Test_NavAheadObstacle", 0.3F);
	PlacementExecutor					executor(AssetRegistry::Get());
	std::vector<glm::vec2>				obstacles; // every 3 m, a 60 m band along the walk, rows 1.5 m either side of it
	for (float x = 1.5F; x < 160.0F; x += 3.0F) {
		for (float y = 71.5F; y < 130.0F; y += 3.0F) {
			obstacles.push_back({x, y});
		}
	}
	placeObstacles(executor, "Test_NavAheadObstacle", obstacles);

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	const EntityID mover = addColonist(world, {10.0F, 100.0F}, "Walker");
	settle(sys);

	constexpr float kTick = 1.0F / 60.0F;
	const Location&	position = *world.getComponent<Location>(mover);
	for (int tick = 0; world::offset(kLanding, position.point).x < 100.0F; ++tick) {
		ecs::setPosition(world, mover, kLanding + (world::offset(kLanding, position.point) + glm::vec2{2.0F * kTick, 0.0F}));
		world.update(kTick);
		for (const glm::vec2 t : obstacles) {
			if (glm::distance(t, world::offset(kLanding, position.point)) < 3.0F) {
				ASSERT_FALSE(meshClear(sys, t)) << "tick " << tick << ": the obstacle at (" << t.x << ", " << t.y << ") isn't in yet";
			}
		}
	}
}

// Two movers whose limits overlap add each placed obstacle once: every obstacle in the ground they
// saw is in, those both limits meet among them, and taking each out once leaves its ground clear.
TEST_F(NavigationSystemTest, OverlappingLimitsAddEachObstacleOnce) {
	registerObstacle("Test_NavOverlapObstacle", 0.3F);
	PlacementExecutor					executor(AssetRegistry::Get());
	std::vector<glm::vec2>				obstacles;
	for (float x = -88.0F; x < 120.0F; x += 8.0F) {
		for (float y = -88.0F; y < 120.0F; y += 8.0F) {
			obstacles.push_back({x + 0.5F, y + 0.5F});
		}
	}
	placeObstacles(executor, "Test_NavOverlapObstacle", obstacles);

	const glm::vec2 a{8.0F, 8.0F};
	const glm::vec2 b{30.0F, 12.0F};
	const float		r	 = kDefaultSightRadius + kSightBufferMeters;
	const auto		both = std::count_if(obstacles.begin(), obstacles.end(), [&](glm::vec2 t) { return glm::distance(a, t) < r && glm::distance(b, t) < r; });
	ASSERT_GT(both, 0) << "the limits overlap";

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	addColonist(world, a, "A");
	addColonist(world, b, "B");
	settle(sys);
	std::size_t seen = 0;
	for (const glm::vec2 t : obstacles) {
		if (glm::distance(a, t) < r || glm::distance(b, t) < r) {
			++seen;
			EXPECT_TRUE(obstacleMeshed(sys, t)) << "the obstacle at (" << t.x << ", " << t.y << ")";
		}
	}
	ASSERT_GT(seen, static_cast<std::size_t>(both));

	for (const glm::vec2 t : obstacles) {
		ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(t.x, t.y)).chunk(), kLanding + t, "Test_NavOverlapObstacle"));
	}
	settle(sys);
	for (const glm::vec2 t : obstacles) {
		if (sys.inSimArea(kLanding + t)) {
			EXPECT_TRUE(meshClear(sys, t)) << "a second copy of the obstacle at (" << t.x << ", " << t.y << ") stayed";
		}
	}
}

// --- Ground edge cases ---------------------------------------------------------------

// Water that changes on meshed ground is changed for the new in the mesh in one tick, once: what was there still blocks, what
// has come does, and the land between is walkable.
TEST_F(NavigationSystemTest, WaterThatChangesOnMeshedGroundIsChangedInTheMesh) {
	WateredGround	  ground{[](MadeUpGround& made) { made.addLake(pondRound(kLanding, kPond, 2.0 * kPondShoreMeters)); }};
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	addColonist(world, {20.0F, 20.0F}, "Anchor");
	sys.setGround(&ground.made.keeper());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	const glm::vec2 land{20.0F, 20.0F};
	const glm::vec2 second{20.0F, 40.0F};
	ASSERT_FALSE(meshClear(sys, kPond));
	ASSERT_TRUE(meshClear(sys, land));
	ASSERT_TRUE(meshClear(sys, second));
	const std::uint64_t generation = sys.generation();

	ground.made.addLake(pondRound(kLanding, second, 6.0));
	ground.made.keeper().finish();
	placeEveryChunk(ground.made.keeper());
	step(world, sys);
	EXPECT_EQ(sys.generation(), generation + 1) << "in one tick, once";
	EXPECT_FALSE(sys.isBuilding());
	EXPECT_FALSE(meshClear(sys, kPond)) << "the first pond still blocks";
	EXPECT_FALSE(meshClear(sys, second));
	EXPECT_TRUE(meshClear(sys, land));
	EXPECT_TRUE(meshClear(sys, {27.5F, 40.0F})) << "between the two";
	step(world, sys);
	EXPECT_EQ(sys.generation(), generation + 1);
}

// A chunk whose ground is ready and whose entities are not handed over serves no limit: nav names the placed state,
// not the ground alone. Once they are marked placed, the limit lands.
TEST_F(NavigationSystemTest, GroundWithoutPlacementServesNoLimit) {
	MadeUpGround ground(world::WorldGrid::active().planet());
	ground.stand(kLanding.place(), 600.0);
	PlacementExecutor executor(AssetRegistry::Get());
	placeNothingElsewhere(executor);
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	addColonist(world, {20.0F, 20.0F}, "Anchor");
	sys.setGround(&ground.keeper());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_NE(ground.keeper().groundAt(kLanding.place(), GroundScope::Simulation), nullptr);
	EXPECT_FALSE(sys.hasMesh()) << "ground ready, nothing handed over";

	placeEveryChunk(ground.keeper());
	settle(sys);
	EXPECT_TRUE(sys.hasMesh());
	EXPECT_TRUE(meshClear(sys, {20.0F, 20.0F}));
}

// Water past the obstacle: the pond's west shore is at x = 32 and the obstacle ends just short of it, too
// close for the mover's clearance. The walk stops at the water, so the mover stays and its route goes
// stale rather than landing in or across the pond.
TEST_F(NavigationSystemTest, WaterBeyondTheObstacleStopsTheSnap) {
	registerObstacle("Test_NavShoreObstacle", 0.8F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						obstacleAt{31.0F, 40.0F};
	placeObstacles(executor, "Test_NavShoreObstacle", {obstacleAt});

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(pondLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	meshAround(world, {40.0F, 40.0F}, 60.0F);
	settle(sys);
	ASSERT_FALSE(meshClear(sys, {40.0F, 40.0F})) << "the pond";

	const glm::vec2 at{30.8F, 40.0F};
	const EntityID	colonist = routedColonist(world, at, {{26.0F, 40.0F}, {48.0F, 40.0F}, {54.0F, 40.0F}});
	world.getComponent<NavPath>(colonist)->builtNavVersion = sys.generation();
	step(world, sys);
	EXPECT_TRUE(isNear(world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point), at));
	EXPECT_NE(world.getComponent<NavPath>(colonist)->builtNavVersion, sys.generation()) << "the route isn't stale";
}

// Placed obstacles taken out of the world in one tick, in three groups metres apart, come out of
// the mesh in that tick's one removal patch, touching no ground or wall.
TEST_F(NavigationSystemTest, RemovalsInATickArePatchedOnce) {
	registerObstacle("Test_NavGroupObstacle", 0.3F);
	PlacementExecutor					executor(AssetRegistry::Get());
	std::vector<glm::vec2>				obstacles;
	for (const float x : {4.0F, 20.0F, 36.0F}) {
		for (int i = 0; i < 4; ++i) {
			obstacles.push_back({x + 2.0F * static_cast<float>(i), 6.0F});
		}
	}
	placeObstacles(executor, "Test_NavGroupObstacle", obstacles);

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	ASSERT_TRUE(std::none_of(obstacles.begin(), obstacles.end(), [&](glm::vec2 t) { return meshClear(sys, t); }));

	for (const glm::vec2 t : obstacles) {
		ASSERT_TRUE(executor.removeEntity((kLanding + t).chunk(), kLanding + t, "Test_NavGroupObstacle"));
	}
	const std::uint64_t generation = sys.generation();
	step(world, sys);
	ASSERT_FALSE(sys.isBuilding());
	EXPECT_EQ(sys.generation(), generation) << "a removal patched ground or walls";
	EXPECT_TRUE(std::all_of(obstacles.begin(), obstacles.end(), [&](glm::vec2 t) { return meshClear(sys, t); })) << "all removed";
}

// A placed obstacle felled while the limit it stands in waits its turn never enters the mesh: the
// limit lands without it, and its ground there is walkable.
TEST_F(NavigationSystemTest, FelledWhileItsLimitWaitsNeverEnters) {
	registerObstacle("Test_NavWaitFellObstacle", 0.4F);
	const std::array<glm::vec2, 2> movers{glm::vec2{-200.0F, 100.0F}, glm::vec2{200.0F, 100.0F}};
	const glm::vec2				   band{kColonistRange + 0.5F * kSightGrowthShortOfUrgent, 0.0F};
	const std::array<glm::vec2, 2> obstacles{movers[0] + band, movers[1] + band};
	const std::array<glm::vec2, 2> past{movers[0] - band, movers[1] - band};
	PlacementExecutor				executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavWaitFellObstacle", std::vector<glm::vec2>(obstacles.begin(), obstacles.end()));

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	std::vector<EntityID> lookouts;
	for (const glm::vec2 at : movers) {
		lookouts.push_back(meshDisc(world, at, kColonistRange));
	}
	settle(sys);
	ASSERT_FALSE(sys.inSimArea(kLanding + obstacles[0]));
	ASSERT_FALSE(sys.inSimArea(kLanding + obstacles[1]));
	// Their sight grows: two limits, neither urgent, one a tick.
	for (const EntityID lookout : lookouts) {
		world.getComponent<Memory>(lookout)->sightRadius += kSightGrowthShortOfUrgent;
	}
	ASSERT_EQ(kBudget.grounds, 1U);
	step(world, sys);
	ASSERT_NE(sys.inSimArea(kLanding + past[0]), sys.inSimArea(kLanding + past[1])) << "one limit a tick";
	const std::size_t waiting = sys.inSimArea(kLanding + past[0]) ? 1 : 0;
	ASSERT_TRUE(sys.isBuilding());
	ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(obstacles[waiting].x, obstacles[waiting].y)).chunk(), kLanding + obstacles[waiting], "Test_NavWaitFellObstacle"));

	step(world, sys);
	EXPECT_TRUE(sys.inSimArea(kLanding + past[waiting])) << "the waiting limit went in";
	EXPECT_TRUE(meshClear(sys, obstacles[waiting])) << "the felled obstacle entered";
	const world::WorldPoint felled = kLanding + obstacles[waiting];
	const PlacedEntity		felledObstacle{.defName = "Test_NavWaitFellObstacle", .offset = assets::ChunkOffset::of(felled)};
	EXPECT_FALSE(sys.placedObstacleInNavMesh(felledObstacle.point(felled.chunk()), felledObstacle));
	EXPECT_TRUE(obstacleMeshed(sys, obstacles[1 - waiting])) << "the other stays";
	EXPECT_FALSE(sys.isBuilding());
}

// A placed obstacle felled where no limit has reached changes nothing: no patch, nothing left waiting,
// and a mover arriving later meshes the ground without it.
TEST_F(NavigationSystemTest, FelledOutsideMeshedGroundChangesNothing) {
	registerObstacle("Test_NavUnmeshedFellObstacle", 0.4F);
	const glm::vec2						meshedObstacle{10.0F, 10.0F};
	const glm::vec2						unmeshedObstacle{800.0F, 100.0F};
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavUnmeshedFellObstacle", {meshedObstacle, unmeshedObstacle});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	addColonist(world, {0.0F, 0.0F}, "Here");
	settle(sys);
	ASSERT_TRUE(obstacleMeshed(sys, meshedObstacle));
	ASSERT_FALSE(sys.inSimArea(kLanding + unmeshedObstacle));
	const std::uint64_t epoch = sys.navMesh().epoch();

	ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(unmeshedObstacle.x, unmeshedObstacle.y)).chunk(), kLanding + unmeshedObstacle, "Test_NavUnmeshedFellObstacle"));
	step(world, sys);
	EXPECT_EQ(sys.navMesh().epoch(), epoch);
	EXPECT_FALSE(sys.isBuilding()) << "an entry was left behind";

	addColonist(world, unmeshedObstacle - glm::vec2{10.0F, 0.0F}, "There");
	settle(sys);
	EXPECT_TRUE(meshClear(sys, unmeshedObstacle)) << "the felled obstacle came in with the ground";
	EXPECT_TRUE(obstacleMeshed(sys, meshedObstacle));
}

// Swapping the ConstructionWorld for another at the same version still re-reads the walls: the old
// world's wall leaves the mesh and the new one's comes in.
TEST_F(NavigationSystemTest, ConstructionWorldSwapRereadsWalls) {
	ConstructionWorld first;
	ConstructionWorld second;
	buildWall(first, {10000, 0}, {10000, 20000});
	buildWall(second, {30000, 0}, {30000, 20000});
	ASSERT_EQ(first.version(), second.version()) << "the swap has to be caught by more than the version";

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&first);
	settle(sys);
	const auto straight = [&](float x) {
		const auto path = routeBetween(sys, {x - 5.0F, 10.0F}, {x + 5.0F, 10.0F});
		return path.has_value() && path->size() == 2;
	};
	ASSERT_FALSE(straight(10.0F)) << "the first world's wall is in";
	ASSERT_TRUE(straight(30.0F));

	sys.setConstructionWorld(&second);
	settle(sys);
	EXPECT_TRUE(straight(10.0F)) << "the old world's wall is gone";
	EXPECT_FALSE(straight(30.0F)) << "the new world's wall is in";
}

// --- Placed obstacles block routes ----------------------------------------------------------

namespace {
	// The world a walking colonist needs: nav over open land, meshed round `meshAt` (and
	// round every walker), the real AI on move orders, movement, physics and placed obstacle collision.
	struct WalkRig {
		PlacementExecutor					executor{AssetRegistry::Get()};
		ConstructionWorld					cw;
		// The shipped chains, wired once a colonist the AI drives on its own is added (needyColonist); the decision and
		// the actions hold them, so they go after the world.
		ecs::testing::WiredChains			chains;
		World								world;
		TimeSystem&							clock = world.registerSystem<TimeSystem>(testPlanetClock());
		NavigationSystem&					nav = world.registerSystem<NavigationSystem>();
		AIDecisionSystem*					ai	= nullptr;

		explicit WalkRig(glm::vec2 meshAt, GroundKeeper* ground = openLand()) {
			nav.setGround(ground);
			placeNothingElsewhere(executor);
			nav.setPlacementData(&executor);
			nav.setConstructionWorld(&cw);
			meshAround(world, meshAt, 30.0F);
		}

		// Registers the AI and the movers once the obstacles placed so far are in.
		void start() {
			settle(nav);
			ai = &world.registerSystem<AIDecisionSystem>(AssetRegistry::Get(), assets::RecipeRegistry::Get());
			ai->setNavigationSystem(&nav);
			world.registerSystem<MovementSystem>();
			world.registerSystem<PhysicsSystem>();
			auto& collision = world.registerSystem<PlacedObstacleCollisionSystem>();
			collision.setPlacementData(&executor);
			collision.setDetailSource(&nav);
		}

		// Built walls hold the walkers, and MovementSystem sees them.
		void addWallCollision() {
			world.getSystem<MovementSystem>().setConstructionWorld(&cw);
			world.registerSystem<WallCollisionSystem>().setConstructionWorld(&cw);
		}

		EntityID walker(glm::vec2 from, glm::vec2 to) {
			const EntityID colonist = spawnRecoverableColonist(world, from);
			world.addComponent<Colonist>(colonist, Colonist{"Walker"});
			world.addComponent<AgentRadius>(colonist, AgentRadius{kAgentRadius, 1.0F});
			NeedsComponent& needs = *world.getComponent<NeedsComponent>(colonist);
			for (const std::string_view need : {"hunger", "thirst", "energy", "bladder", "digestion"}) {
				needs.get(need).value = 100.0F;
			}
			ai->enterControl(colonist);
			EXPECT_TRUE(ai->issuePlayerMoveOrder(colonist, kLanding + to).has_value());
			return colonist;
		}
	};

	// The places a mover has no way to from `from`, told at once; none where he can't stand there.
	std::optional<std::vector<world::WorldPoint>> wholeLook(
		const NavigationSystem&				  nav,
		const std::vector<world::WorldPoint>& places,
		world::WorldPoint					  from,
		const geometry::nav::BeliefFilter&	  belief = {},
		EntityID							  mover = kInvalidEntity
	) {
		WayLook look(nav, from, kAgentRadius, mover);
		look.lookFor(places);
		std::size_t steps = std::numeric_limits<std::size_t>::max();
		if (look.goOn(belief, from, steps) != WayLook::Progress::Done) {
			return std::nullopt;
		}
		return std::vector<world::WorldPoint>{look.noWayTo().begin(), look.noWayTo().end()};
	}

	// Obstacle centres on a circle, close enough that no gap admits a 0.6 m disc.
	std::vector<glm::vec2> obstacleRing(glm::vec2 centre, float radius) {
		std::vector<glm::vec2> obstacles;
		const int			   count = static_cast<int>(std::ceil(6.2831853F * radius / 0.55F));
		for (int i = 0; i < count; ++i) {
			const float angle = 6.2831853F * static_cast<float>(i) / static_cast<float>(count);
			obstacles.push_back(centre + radius * glm::vec2{std::cos(angle), std::sin(angle)});
		}
		return obstacles;
	}

	NavPath routeOf(const std::vector<glm::vec2>& waypoints) {
		NavPath path;
		path.waypoints = test::pointsFromLanding(waypoints);
		path.valid	   = true;
		return path;
	}

	float lengthOf(const std::vector<glm::vec2>& waypoints) {
		float length = 0.0F;
		for (std::size_t k = 1; k < waypoints.size(); ++k) {
			length += glm::distance(waypoints[k - 1], waypoints[k]);
		}
		return length;
	}
} // namespace

// A goal ringed by obstacles so close no 0.6 m disc gets between them has no known way: the route
// answers so, and a walker ordered there never walks through the ring, collision and all.
TEST_F(NavigationSystemTest, GoalRingedByObstaclesHasNoKnownWay) {
	registerObstacle("Test_NavRingObstacle", 0.3F);
	const glm::vec2 goal{20.0F, 20.0F};
	const glm::vec2 from{10.0F, 20.0F};
	WalkRig			rig(goal);
	placeObstacles(rig.executor, "Test_NavRingObstacle", obstacleRing(goal, 3.0F));
	settle(rig.nav);
	ASSERT_FALSE(meshClear(rig.nav, obstacleRing(goal, 3.0F).front())) << "the ring is in";
	const nav::RouteTicket						 ticket = test::requestRouteMeters(rig.nav, from, std::array{goal}, kAgentRadius);
	std::optional<NavigationSystem::RouteAnswer> answer;
	for (int i = 0; i < 60 && !answer.has_value(); ++i) {
		answer = rig.nav.takeRouteAnswer(ticket);
		rig.nav.update(0.016F);
		rig.nav.endTick();
	}
	ASSERT_TRUE(answer.has_value());
	EXPECT_EQ(answer->outcome, nav::RouteOutcome::NoKnownWay);

	rig.start();
	const EntityID	colonist = rig.walker(from, goal);
	const Location& position = *rig.world.getComponent<Location>(colonist);
	for (int i = 0; i < 100; ++i) {
		rig.world.update(0.1F);
		ASSERT_GT(glm::distance(world::offset(kLanding, position.point), goal), 3.0F) << "walked into the ring at tick " << i;
	}
}

// A colonist's route runs through a built wall he has never seen. Held against it, he learns it is there and walks round it,
// at the slowest and the fastest speed.
TEST_F(NavigationSystemTest, HeldByAWallHeDoesNotKnowHeLearnsItAndWalksRound) {
	const glm::vec2 from{15.0F, 20.0F};
	const glm::vec2 goal{25.0F, 20.0F};
	for (const GameSpeed speed : {GameSpeed::Normal, GameSpeed::VeryFast}) {
		SCOPED_TRACE(static_cast<int>(speed));
		WalkRig			rig({20.0F, 20.0F});
		const SegmentId wall = buildWall(rig.cw, {20000, 16000}, {20000, 24000});
		rig.start();
		rig.addWallCollision();
		rig.clock.setSpeed(speed);
		const EntityID colonist = rig.walker(from, goal);
		const Memory&  memory = *rig.world.getComponent<Memory>(colonist);
		ASSERT_FALSE(memory.knowsSegment(wall));

		const auto at = [&] { return world::offset(kLanding, rig.world.getComponent<Location>(colonist)->point); };
		for (int i = 0; i < 1800 && glm::distance(at(), goal) > 0.2F; ++i) {
			rig.world.update(1.0F / 60.0F);
		}
		EXPECT_TRUE(memory.knowsSegment(wall));
		EXPECT_LT(glm::distance(at(), goal), 0.2F) << "stood at (" << at().x << ", " << at().y << ")";
	}
}

// Shoved back out of a corridor he was walking into, to beside its mouth, he still makes for the far end and is held on the
// flat end of a wall he knows. He asks for his route again and walks in by the mouth.
TEST_F(NavigationSystemTest, ShovedOntoAKnownWallsEndHeAsksForHisRouteAgainAndWalksOn) {
	const glm::vec2 before{20.0F, 15.5F};
	const glm::vec2 goal{20.0F, 22.3F};
	WalkRig			rig({20.0F, 20.0F});
	const std::array walls{buildWall(rig.cw, {19550, 18000}, {19550, 22000}), buildWall(rig.cw, {20450, 18000}, {20450, 22000})};
	rig.start();
	rig.addWallCollision();
	int held = 0;
	for (int x = 19380; x <= 19440; x += 5) {
		SCOPED_TRACE(x);
		const EntityID colonist = rig.walker(before, goal);
		for (const SegmentId wall : walls) {
			rig.world.getComponent<Memory>(colonist)->rememberSegment(wall);
		}
		const Task& task = *rig.world.getComponent<Task>(colonist);
		const auto	tick = [&](int count, auto&& until) {
			 for (int i = 0; i < count && !until(); ++i) {
				 rig.world.update(1.0F / 60.0F);
			 }
			 return until();
		};
		const auto at = [&] { return world::offset(kLanding, rig.world.getComponent<Location>(colonist)->point); };
		ASSERT_TRUE(tick(600, [&] { return rig.world.getComponent<MovementTarget>(colonist)->active; }));
		tick(60, [] { return false; }); // by the route he was given once he knew the walls
		ecs::setPosition(rig.world, colonist, kLanding + glm::vec2{static_cast<float>(x) / 1000.0F, 17.68F});
		const bool wasHeld = tick(360, [&] { return rig.world.getComponent<MovementTarget>(colonist)->progress.askedAgain; });
		held += wasHeld ? 1 : 0;
		EXPECT_TRUE(!wasHeld || at().y < 17.8F) << "held at (" << at().x << ", " << at().y << "), not at the wall's end";
		EXPECT_TRUE(tick(1200, [&] { return task.state == TaskState::Arrived; })) << (wasHeld ? "held" : "not held") << ", stands at (" << at().x << ", " << at().y << ")";
		rig.world.destroyEntity(colonist);
	}
	EXPECT_GT(held, 0) << "he was held from none of them, which shows nothing";
}

// A mover nobody can shift stands in the only doorway, and the colonist knows the room: collision keeps him from the waypoint
// past the door and there is nothing to learn. He asks for his route again and, held again,
// gives it up as one with no known way, which is not held against the goal: the mover may go. Once the doorway is free the
// same order is walked.
TEST_F(NavigationSystemTest, HeldFromAWaypointWithNothingToLearnHeGivesTheRouteUp) {
	WalkRig rig(kInside);
	buildRoom(rig.cw, /*withOpening=*/true, /*pathableOpening=*/true);
	rig.start();
	rig.addWallCollision();
	rig.world.registerSystem<CollisionSystem>();
	const EntityID blocker = rig.world.createEntity();
	ecs::setPosition(rig.world, blocker, kLanding + glm::vec2{2.0F, 0.0F});
	rig.world.addComponent<AgentRadius>(blocker, AgentRadius{kAgentRadius, 0.0F});

	const EntityID colonist = rig.walker(kOutside + glm::vec2{0.0F, -2.0F}, kInside);
	Memory&		   memory = *rig.world.getComponent<Memory>(colonist);
	for (const std::uint64_t wall : allSegmentIds(rig.cw)) {
		memory.rememberSegment(wall);
	}
	for (const auto& opening : rig.cw.openings()) {
		memory.rememberOpening(opening.id);
	}
	const std::uint64_t belief = memory.beliefVersion;
	const Task&			task = *rig.world.getComponent<Task>(colonist);
	const auto			walks = [&] { return rig.world.getComponent<MovementTarget>(colonist)->active; };
	const auto			tick = [&](int count, auto&& until) {
		 for (int i = 0; i < count && !until(); ++i) {
			 rig.world.update(1.0F / 60.0F);
		 }
	};
	const auto never = [] { return false; };

	tick(120, never); // up against the blocker
	ASSERT_TRUE(walks());

	const std::uint64_t asked = rig.nav.routeStats().requests;
	tick(1200, [&] { return task.navState == NavState::CantFindWayTo; });
	EXPECT_EQ(task.navState, NavState::CantFindWayTo);
	EXPECT_FALSE(walks());
	EXPECT_EQ(memory.beliefVersion, belief);
	EXPECT_EQ(rig.nav.routeStats().requests - asked, 2U) << "asked again once, then answered no known way";
	EXPECT_FALSE(rig.world.getComponent<SourceReachMemo>(colonist)->hasVerdict(placeKey(kLanding + kInside, 0)));

	rig.world.destroyEntity(blocker);
	ASSERT_TRUE(rig.ai->issuePlayerMoveOrder(colonist, kLanding + kInside).has_value());
	tick(1200, [&] { return task.state == TaskState::Arrived; });
	EXPECT_EQ(task.state, TaskState::Arrived);
}

// Held where he is by nothing he can learn and no other mover, he gives the route up, and that is held against the goal.
// What he was held for on the way to one goal is not counted against the next: ordered the other way, he walks there.
TEST_F(NavigationSystemTest, BeingHeldCountsAgainstTheGoalHeWalksToAlone) {
	const glm::vec2 from{20.0F, 20.0F};
	const glm::vec2 goal{28.0F, 20.0F};
	const glm::vec2 other{12.0F, 20.0F};
	WalkRig			rig({20.0F, 14.0F}); // whoever meshes the ground stands clear of him
	rig.start();
	const EntityID colonist = rig.walker(from, goal);
	const Task&	   task = *rig.world.getComponent<Task>(colonist);
	const auto	   progress = [&] { return rig.world.getComponent<MovementTarget>(colonist)->progress; };
	const auto	   holdUntil = [&](auto&& until) {
		for (int i = 0; i < 3600 && !until(); ++i) {
			rig.world.update(1.0F / 60.0F);
			ecs::setPosition(rig.world, colonist, kLanding + from);
		}
		return until();
	};

	ASSERT_TRUE(holdUntil([&] { return progress().askedAgain && progress().looksHeld == 5 && progress().orderedMeters > 0.8F; }));
	ASSERT_TRUE(rig.ai->issuePlayerMoveOrder(colonist, kLanding + other).has_value());
	for (int i = 0; i < 1200 && task.state == TaskState::Moving && task.navState != NavState::CantFindWayTo; ++i) {
		rig.world.update(1.0F / 60.0F);
	}
	EXPECT_EQ(task.state, TaskState::Arrived) << "refused for what held him on the way to another goal";

	ecs::setPosition(rig.world, colonist, kLanding + from);
	ASSERT_TRUE(rig.ai->issuePlayerMoveOrder(colonist, kLanding + goal).has_value());
	EXPECT_TRUE(holdUntil([&] { return task.navState == NavState::CantFindWayTo; }));
	EXPECT_TRUE(rig.world.getComponent<SourceReachMemo>(colonist)->hasVerdict(placeKey(kLanding + goal, 0)));
}

// Rows of obstacles are gone round, never through: a short one with a way round a few metres off, and one too
// long for that, whose way round is long.
TEST_F(NavigationSystemTest, ObstacleRowsAreGoneRoundNeverThrough) {
	registerObstacle("Test_NavRowObstacle", 0.3F);
	PlacementExecutor					executor(AssetRegistry::Get());
	std::vector<glm::vec2>				shortRow;
	std::vector<glm::vec2>				longRow;
	for (float y = 2.0F; y <= 8.0F; y += 0.5F) {
		shortRow.push_back({20.0F, y});
	}
	for (float y = 2.0F; y <= 60.0F; y += 0.5F) {
		longRow.push_back({40.0F, y});
	}
	std::vector<glm::vec2> obstacles = shortRow;
	obstacles.insert(obstacles.end(), longRow.begin(), longRow.end());
	placeObstacles(executor, "Test_NavRowObstacle", obstacles);

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	meshAround(world, {30.0F, 30.0F}, 60.0F);
	settle(sys);

	const auto round = routeBetween(sys, {17.0F, 5.0F}, {23.0F, 5.0F});
	ASSERT_TRUE(round.has_value());
	EXPECT_GT(lengthOf(*round), 7.0F);
	EXPECT_LT(lengthOf(*round), 20.0F);

	const auto longWay = routeBetween(sys, {37.0F, 30.0F}, {43.0F, 30.0F});
	ASSERT_TRUE(longWay.has_value());
	EXPECT_GT(lengthOf(*longWay), 50.0F) << "through the long row";
}

// --- Staleness: a blocker marks only the routes it lands on -------------------------------------

namespace {
	// A mover that asks for nothing of its own, on a straight route stamped current.
	EntityID routedMover(World& world, const NavigationSystem& nav, glm::vec2 from, glm::vec2 to) {
		const EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + from);
		world.addComponent<AgentRadius>(e, AgentRadius{});
		NavPath path	   = routeOf({from, to});
		path.current	   = 1;
		path.builtNavVersion = nav.generation();
		world.addComponent<NavPath>(e, std::move(path));
		return e;
	}

	bool stale(World& world, const NavigationSystem& nav, EntityID e) {
		return world.getComponent<NavPath>(e)->builtNavVersion != nav.generation();
	}
} // namespace

// A wall built across one route marks it stale, and so does one built beside a route, its segment
// never touching the route, whose band comes within the mover's radius of it; a route passing
// farther from the wall's band, or a few metres off its end, stays current through the generation
// the wall moves.
TEST_F(NavigationSystemTest, WallLandingMarksOnlyTheRoutesItCrosses) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	const float		radius = AgentRadius{}.radiusMeters;
	const float		halfThickness = 0.1F; // a Standard wall is 0.2 m thick
	const float		wallX		  = 16.0F;
	const EntityID	across		  = routedMover(world, sys, {1.0F, 8.0F}, {31.0F, 8.0F});
	const EntityID	beside		  = routedMover(world, sys, {wallX - halfThickness - radius * 0.5F, 0.5F}, {wallX - halfThickness - radius * 0.5F, 15.0F});
	const EntityID	clear		  = routedMover(world, sys, {wallX + halfThickness + radius * 2.0F, 0.5F}, {wallX + halfThickness + radius * 2.0F, 15.0F});
	const EntityID	offTheEnd	  = routedMover(world, sys, {1.0F, 18.0F}, {31.0F, 18.0F});
	const std::uint64_t generation = sys.generation();

	buildWall(cw, mm(glm::vec2{wallX, 4.0F}), mm(glm::vec2{wallX, 12.0F}));
	step(world, sys);
	step(world, sys);
	ASSERT_TRUE(wallAt(sys, {wallX, 8.0F})) << "the wall is in";
	EXPECT_GT(sys.generation(), generation);
	EXPECT_TRUE(stale(world, sys, across)) << "a wall across the route didn't mark it";
	EXPECT_TRUE(stale(world, sys, beside)) << "a wall within the mover's radius of the route didn't mark it";
	EXPECT_FALSE(stale(world, sys, clear)) << "a wall clear of the route by more than the mover's radius marked it";
	EXPECT_FALSE(stale(world, sys, offTheEnd)) << "a wall 6 m off the route marked it";
}

// A placed obstacle back in the world over ground already meshed (felled, then regenerated as its
// chunk reloads) comes in with the next limit that reaches past the meshed ground over it, and marks
// the routes it lands across as a wall does: one crossing it goes stale and is replanned round it from
// where its mover stands; one clear of it stays current.
TEST_F(NavigationSystemTest, ObstacleBackOverMeshedGroundMarksOnlyTheRoutesItCrosses) {
	registerObstacle("Test_NavRegrownObstacle", 1.0F);
	const glm::vec2						obstacleAt{10.0F, 0.0F};
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavRegrownObstacle", {obstacleAt});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	constexpr float kMeshedRange = 2.0F * kColonistRange;
	meshDisc(world, {0.0F, 0.0F}, kMeshedRange);
	settle(sys);
	ASSERT_TRUE(obstacleMeshed(sys, obstacleAt));
	ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(obstacleAt.x, obstacleAt.y)).chunk(), kLanding + obstacleAt, "Test_NavRegrownObstacle"));
	settle(sys);
	ASSERT_TRUE(meshClear(sys, obstacleAt));

	const glm::vec2 crossFrom = obstacleAt - glm::vec2{0.0F, 6.0F};
	const glm::vec2 crossTo	  = obstacleAt + glm::vec2{0.0F, 6.0F};
	const EntityID	across	  = routedMover(world, sys, crossFrom, crossTo);
	const EntityID	clear	  = routedMover(world, sys, crossFrom - glm::vec2{20.0F, 0.0F}, crossTo - glm::vec2{20.0F, 0.0F});
	settle(sys);
	ASSERT_FALSE(stale(world, sys, across)) << "their own limits lie in meshed ground";
	ASSERT_FALSE(stale(world, sys, clear));

	placeObstacles(executor, "Test_NavRegrownObstacle", {obstacleAt});
	addColonist(world, obstacleAt + glm::vec2{0.9F * kColonistRange, 0.0F}, "Past the edge");
	settle(sys);
	ASSERT_TRUE(obstacleMeshed(sys, obstacleAt)) << "the next limit over it brought it in";
	EXPECT_TRUE(stale(world, sys, across)) << "it landed across a route and left it current";
	EXPECT_FALSE(stale(world, sys, clear)) << "it marked a route 20 m off";
	const auto replanned = routeBetween(sys, crossFrom, crossTo);
	ASSERT_TRUE(replanned.has_value());
	EXPECT_GT(lengthOf(*replanned), glm::distance(crossFrom, crossTo)) << "the new route goes round it";
}

namespace {
	// The placed obstacle rings whose cover holds the mesh's triangle at `meters`.
	std::vector<geometry::nav::RingId> placedRingsAt(const NavigationSystem& sys, glm::vec2 meters) {
		const PatchableMesh& mesh = sys.navMesh();
		const std::int32_t					tri	 = mesh.locate((kLanding + meters).place());
		std::vector<geometry::nav::RingId>	rings;
		if (tri < 0) {
			return rings;
		}
		for (const geometry::nav::RingId r : mesh.cover(tri)) {
			if (r != geometry::nav::kGroundToken && mesh.outline(r).provenanceId == nav::kProvenancePlaced) {
				rings.push_back(r);
			}
		}
		return rings;
	}
} // namespace

// A placed obstacle whose footprint crosses the edge of the meshed area blocks inside the union and adds
// no triangle outside it; once a later limit covers the rest, the whole footprint blocks, under the one
// ring it went in as.
TEST_F(NavigationSystemTest, ObstacleStraddlingTheEdgeBlocksInsideOnly) {
	registerObstacle("Test_NavStraddlingObstacle", 1.5F);
	const glm::vec2				 lookout{0.0F, 0.0F};
	const std::vector<Place> outline =
		nav::globe::groundRound(world::WorldGrid::active().planet(), (kLanding + lookout).place(), kColonistRange).ring;
	const glm::vec2 edgeAt	= 0.5F * (metersOf(outline[0]) + metersOf(outline[1]));
	const glm::vec2 outward = glm::normalize(edgeAt - lookout);
	const glm::vec2 inside	= edgeAt - 0.75F * outward;
	const glm::vec2 outside = edgeAt + 0.75F * outward;
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavStraddlingObstacle", {edgeAt});

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	addColonist(world, lookout, "Lookout");
	settle(sys);
	ASSERT_TRUE(sys.inSimArea(kLanding + inside));
	EXPECT_TRUE(obstacleMeshed(sys, inside)) << "it blocks inside the meshed area";
	EXPECT_FALSE(sys.inSimArea(kLanding + outside)) << "it added mesh outside the meshed area";
	const std::vector<geometry::nav::RingId> ring = placedRingsAt(sys, inside);
	ASSERT_EQ(ring.size(), 1U);

	addColonist(world, lookout + kColonistRange * outward, "Beyond");
	settle(sys);
	EXPECT_TRUE(obstacleMeshed(sys, outside)) << "the rest of its footprint blocks once meshed";
	EXPECT_EQ(placedRingsAt(sys, inside), ring);
	EXPECT_EQ(placedRingsAt(sys, outside), ring) << "it went in again";
}

namespace {
	// The disc of `r` round `p` is clear ground: `p`, and points round two rims (half `r` and `r`), each
	// pass isValidPosition, so it is in no water or placed obstacle and inside the mesh's edge.
	bool discClear(const NavigationSystem& sys, glm::vec2 p, float r) {
		constexpr int kRimPoints = 32;
		if (!sys.isValidPosition(kLanding + p)) {
			return false;
		}
		for (const float f : {0.5F, 1.0F}) {
			for (int k = 0; k < kRimPoints; ++k) {
				const float angle = 6.2831853F * static_cast<float>(k) / static_cast<float>(kRimPoints);
				if (!sys.isValidPosition(kLanding + (p + f * r * glm::vec2{std::cos(angle), std::sin(angle)}))) {
					return false;
				}
			}
		}
		return true;
	}
} // namespace

// A move order clicked on a placed obstacle snaps its goal to ground beside it where the mover's whole
// disc stands clear: the walker goes round on a route that crosses no placed obstacle, stops beside it
// and stays there.
TEST_F(NavigationSystemTest, MoveOrderOntoAPlacedObstacleEndsBesideIt) {
	registerObstacle("Test_NavOrderObstacle", 0.4F);
	const glm::vec2 obstacleAt{10.0F, 5.0F};
	WalkRig			rig(obstacleAt);
	placeObstacles(rig.executor, "Test_NavOrderObstacle", {obstacleAt});
	rig.start();
	const EntityID	colonist = rig.walker({2.0F, 5.0F}, obstacleAt);
	const glm::vec2 goal	 = world::offset(kLanding, rig.world.getComponent<Task>(colonist)->targetPosition);
	EXPECT_TRUE(discClear(rig.nav, goal, kAgentRadius)) << "the mover's disc at the goal overlaps the placed obstacle";
	EXPECT_LT(glm::distance(goal, obstacleAt), 1.0F) << "beside it";

	const Location&		   position = *rig.world.getComponent<Location>(colonist);
	std::vector<glm::vec2> settled;
	for (int i = 0; i < 120; ++i) {
		rig.world.update(0.1F);
		if (i >= 100) {
			settled.push_back(world::offset(kLanding, position.point));
		}
	}
	for (const glm::vec2 p : settled) {
		EXPECT_EQ(p, settled.front()) << "still moving";
	}
	EXPECT_LT(glm::distance(world::offset(kLanding, position.point), goal), 0.1F) << "stopped on its goal";
}

// Without it a strip that ends at a trunk, or in the band of a wall he stands outside of, is taken for shut off; or one
// inside is taken for open.
TEST_F(NavigationSystemTest, APlaceHeCanStandBesideIsOneHeHasAWayTo) {
	registerObstacle("Test_NavTrunk", 0.4F);
	constexpr glm::vec2 kTrunkOutside{10.0F, 15.0F};
	constexpr glm::vec2 kTrunkInside{20.0F, 24.0F};
	WalkRig				rig(glm::vec2{20.0F, 20.0F});
	placeObstacles(rig.executor, "Test_NavTrunk", {kTrunkOutside, kTrunkInside});
	buildWall(rig.cw, {17000, 20000}, {23000, 20000});
	buildWall(rig.cw, {23000, 20000}, {23000, 26000});
	buildWall(rig.cw, {23000, 26000}, {17000, 26000});
	buildWall(rig.cw, {17000, 26000}, {17000, 20000});
	settle(rig.nav);
	const std::vector<world::WorldPoint> open{fromLanding(20.0F, 16.0F), kLanding + kTrunkOutside, fromLanding(20.0F, 20.0F)};
	const std::vector<world::WorldPoint> shut{fromLanding(21.5F, 22.0F), kLanding + kTrunkInside};
	std::vector<world::WorldPoint>		 places = open;
	places.insert(places.end(), shut.begin(), shut.end());
	EXPECT_EQ(wholeLook(rig.nav, places, fromLanding(20.0F, 15.0F)), std::optional(shut));
	const world::WorldPoint inTheWall = fromLanding(19.3F, 20.0F);
	ASSERT_NE(rig.nav.componentAt(inTheWall), geometry::nav::kNoComponent) << "test setup: with no label he is taken to stand beside it";
	EXPECT_EQ(wholeLook(rig.nav, places, inTheWall), std::nullopt) << "from where he can't stand nothing is known";
}

// A few steps at a time, with the ground or a lock, what he knows, and where he stands changed in the middle, singly and
// together. Whoever asks begins another look for other knowledge, and where the look says he is on other ground. In some
// rounds he begins beside a doorway as it is locked, which lets him through until he has left it.
TEST_F(NavigationSystemTest, ALookTakenInStepsTellsWhatAWholeOneDoesInTheLastState) {
	registerObstacle("Test_NavCrate", 0.6F);
	WalkRig								 rig(glm::vec2{23.0F, 22.0F});
	std::vector<SegmentId>				 walls;
	std::vector<construction::OpeningId> doors;
	for (std::int64_t west = 12'000; west <= 28'000; west += 8'000) {
		const std::array<Vec2i64, 4> corners{{{west, 20'000}, {west + 6'000, 20'000}, {west + 6'000, 26'000}, {west, 26'000}}};
		for (std::size_t corner = 0; corner < corners.size(); ++corner) {
			walls.push_back(buildWall(rig.cw, corners[corner], corners[(corner + 1) % corners.size()]));
		}
		const SegmentId				  front = walls[walls.size() - 4];
		const construction::OpeningId door = rig.cw.addOpening(front, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, kInvalidOpening);
		ASSERT_TRUE(rig.cw.setOpeningState(door, FoundationState::Built));
		doors.push_back(door);
	}
	settle(rig.nav);
	std::mt19937_64 random(1969);
	const auto		anywhere = [&random] {
		 return fromLanding(10.0F + static_cast<float>(random() % 260) * 0.1F, 17.0F + static_cast<float>(random() % 120) * 0.1F);
	};
	std::array<std::vector<world::WorldPoint>, 2> lists;
	for (std::vector<world::WorldPoint>& list : lists) {
		std::ranges::generate_n(std::back_inserter(list), 30, anywhere);
	}

	std::unordered_set<std::uint64_t> knownWalls;
	std::unordered_set<std::uint64_t> knownDoors;
	std::vector<EntityID>			  crates;
	const auto						  changeGround = [&] {
		   switch (random() % 3) {
			   case 0: {
				   const construction::OpeningId door = doors[random() % doors.size()];
				   ASSERT_TRUE(rig.cw.setDoorSetting(
					   door, rig.cw.getOpening(door)->setting == DoorSetting::LockedClosed ? DoorSetting::Ordinary : DoorSetting::LockedClosed
				   ));
				   break;
			   }
			   case 1:
				   if (!crates.empty() && random() % 2 == 0) {
					   rig.world.destroyEntity(crates.back());
					   crates.pop_back();
				   } else {
					   crates.push_back(rig.world.createEntity());
					   ecs::setPosition(rig.world, crates.back(), anywhere());
					   rig.world.addComponent<Appearance>(crates.back(), Appearance{"Test_NavCrate"});
				   }
				   break;
			   default: {
				   const SegmentId wall = walls[random() % 4 == 0 ? 1 : 5 + random() % 3];
				   const bool	   isBuilt = rig.cw.getSegment(wall)->state == FoundationState::Built;
				   rig.cw.setSegmentState(wall, isBuilt ? FoundationState::Blueprint : FoundationState::Built);
				   break;
			   }
		   }
		   step(rig.world, rig.nav);
		   step(rig.world, rig.nav);
		   settle(rig.nav);
	};
	const auto learn = [&] {
		knownWalls.clear();
		knownDoors.clear();
		for (const SegmentId wall : walls) {
			if (random() % 4 != 0) {
				knownWalls.insert(static_cast<std::uint64_t>(wall));
			}
		}
		for (const construction::OpeningId door : doors) {
			if (random() % 4 != 0) {
				knownDoors.insert(static_cast<std::uint64_t>(door));
			}
		}
	};

	const EntityID mover = rig.world.createEntity();
	rig.world.addComponent<AgentRadius>(mover, AgentRadius{kAgentRadius, 1.0F});
	ecs::setPosition(rig.world, mover, anywhere());
	settle(rig.nav);

	constexpr std::uint32_t kGround = 1;
	constexpr std::uint32_t kKnowledge = 2;
	constexpr std::uint32_t kStand = 4;
	int						compared = 0;
	int						changes = 0;
	int						otherGrounds = 0;
	int						closedBehind = 0;
	for (std::uint32_t changed = 1; changed < 8; ++changed) {
		for (int round = 0; round < 12; ++round) {
			SCOPED_TRACE("changed " + std::to_string(changed) + ", round " + std::to_string(round));
			learn();
			const geometry::nav::BeliefFilter belief{&knownWalls, &knownDoors};
			world::WorldPoint				  from = anywhere();
			world::WorldPoint				  stand = from;
			const auto						  standAt = [&](const world::WorldPoint& point) {
				   stand = point;
				   ecs::setPosition(rig.world, mover, point);
			};
			standAt(from);
			const bool isInDoorway = (changed & kStand) != 0 && round % 2 == 0;
			if (isInDoorway) {
				knownWalls.insert(walls.begin(), walls.end());
				knownDoors.insert(doors.begin(), doors.end());
				const std::size_t which = random() % doors.size();
				(void)rig.cw.setDoorSetting(doors[which], DoorSetting::Ordinary);
				step(rig.world, rig.nav);
				standAt(fromLanding(15.0F + (8.0F * static_cast<float>(which)), random() % 2 == 0 ? 19.75F : 20.25F));
				ASSERT_TRUE(rig.cw.setDoorSetting(doors[which], DoorSetting::LockedClosed));
				step(rig.world, rig.nav);
			}
			std::optional<WayLook>			  look;
			const auto						  begin = [&](const std::vector<world::WorldPoint>& places) {
				   from = stand;
				   look.emplace(rig.nav, from, kAgentRadius, mover);
				   look->lookFor(places);
			};
			begin(lists.front());
			int slicesBefore = static_cast<int>(random() % 30);
			for (std::size_t list = 0; list < lists.size();) {
				if (slicesBefore-- == 0) {
					++changes;
					if ((changed & kStand) != 0) {
						const auto before = wholeLook(rig.nav, lists[list], from, belief, mover);
						standAt(anywhere());
						step(rig.world, rig.nav);
						closedBehind += isInDoorway && wholeLook(rig.nav, lists[list], from, belief, mover) != before ? 1 : 0;
					}
					if ((changed & kGround) != 0) {
						ASSERT_NO_FATAL_FAILURE(changeGround());
					}
					if ((changed & kKnowledge) != 0) {
						learn();
						begin(lists[list]);
					}
				}
				std::size_t				steps = 1 + random() % 4; // few, so that it is still looking when something changes
				const WayLook::Progress progress = look->goOn(belief, stand, steps);
				if (progress == WayLook::Progress::Looking) {
					continue;
				}
				if (progress == WayLook::Progress::OnOtherGround) {
					ASSERT_NE(from, stand);
					++otherGrounds;
					begin(lists[list]);
					continue;
				}
				const std::optional<std::vector<world::WorldPoint>> whole = wholeLook(rig.nav, lists[list], from, belief, mover);
				ASSERT_EQ(whole.has_value(), progress == WayLook::Progress::Done);
				if (whole.has_value()) {
					++compared;
					ASSERT_TRUE(std::ranges::equal(look->noWayTo(), *whole));
				}
				if (++list < lists.size()) {
					look->lookFor(lists[list]);
				}
			}
		}
	}
	EXPECT_GT(compared, 50);
	EXPECT_GT(changes, 50) << "most looks were over before anything changed";
	EXPECT_GT(otherGrounds, 0);
	EXPECT_GT(closedBehind, 0) << "no door that closed behind him took a way from him";
}

// A point inside the mesh's edge by less than a mover's radius snaps to where his disc stands inside
// it; a point off the mesh has nowhere to snap to.
TEST_F(NavigationSystemTest, NearestPathablePointStandsClearOfTheMeshEdge) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	meshDisc(world, {0.0F, 0.0F}, kColonistRange);
	settle(sys);
	// Through the middle of an edge of the limit's polygon, which lies kColonistRange out.
	const std::vector<Place> outline = nav::globe::groundRound(world::WorldGrid::active().planet(), kLanding.place(), kColonistRange).ring;
	const glm::vec2			 out = glm::normalize(0.5F * (metersOf(outline[0]) + metersOf(outline[1])));
	const glm::vec2 nearEdge = out * (kColonistRange - kAgentRadius * 0.5F);
	ASSERT_TRUE(sys.isValidPosition(kLanding + nearEdge));
	ASSERT_FALSE(discClear(sys, nearEdge, kAgentRadius)) << "the point's disc already stands inside";

	const std::optional<glm::vec2> stand = test::metersFromLanding(sys.nearestPathablePoint(kLanding + nearEdge, kAgentRadius));
	ASSERT_TRUE(stand.has_value());
	EXPECT_TRUE(discClear(sys, *stand, kAgentRadius));
	EXPECT_LT(glm::distance(*stand, nearEdge), kAgentRadius) << "not the nearest such point";
	EXPECT_FALSE(sys.nearestPathablePoint(kLanding + (out * (kColonistRange + kAgentRadius * 4.0F)), kAgentRadius).has_value()) << "off the mesh";
}

// A route through a wall that was already there isn't news when another wall is built off the
// route: only the walls just built are checked.
TEST_F(NavigationSystemTest, OldWallOnARouteIsNoNewsWhenAnotherLands) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	const glm::vec2 old{1.0F, 8.0F};
	buildWall(cw, mm((old - glm::vec2{3.0F, 0.0F})), mm((old + glm::vec2{3.0F, 0.0F})));
	settle(sys);
	ASSERT_TRUE(wallAt(sys, old)) << "the old wall is in";
	const EntityID		mover	   = routedMover(world, sys, {1.0F, 0.5F}, {1.0F, 15.0F});
	const std::uint64_t generation = sys.generation();

	buildWall(cw, {12000, 1000}, {12000, 15000});
	step(world, sys);
	step(world, sys);
	ASSERT_TRUE(wallAt(sys, {12.0F, 8.0F})) << "the new wall is in";
	ASSERT_GT(sys.generation(), generation);
	EXPECT_FALSE(stale(world, sys, mover)) << "a wall built off the route replanned it";
}

// An idle colonist (no route) an obstacle lands on, beside a wall: the snap takes it to clear ground on
// its own side of the wall and out of the wall's band, never into or past the wall.
TEST_F(ForwardSnapTest, IdleColonistBesideAWallStaysOnItsSide) {
	buildWall(cw, {10900, 5000}, {10900, 15000});
	settle(*sys);
	const glm::vec2 at{10.6F, 10.0F}; // in the obstacle (9.15 to 10.85), the wall 0.3 m east
	const EntityID	colonist = routedColonist(world, at, {});
	world.addComponent<AgentRadius>(colonist, AgentRadius{kAgentRadius, 1.0F});
	step(world, *sys);
	const glm::vec2 now = world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point);
	EXPECT_NE(now, at) << "snapped out of the obstacle";
	EXPECT_TRUE(meshClear(*sys, now));
	EXPECT_LT(now.x, 10.9F - 0.1F - kAgentRadius) << "on its own side and out of the wall's band";
}

// An obstacle lands on two movers with a route asked for, one of them walking an older one: both are moved out and their
// tickets dropped, as they were asked from inside it. One it misses keeps his.
TEST_F(ForwardSnapTest, AMoverMovedOutLosesTheRouteHeAskedFor) {
	struct Asker {
		glm::vec2			   at{0.0F, 0.0F};
		bool				   walks = false;
		EntityID			   mover = ecs::kInvalidEntity;
		nav::RouteTicket	   ticket = nav::kNoRouteTicket;
	};
	std::array<Asker, 3> askers{Asker{.at = {20.0F, 0.0F}}, Asker{.at = {20.0F, 20.0F}, .walks = true}, Asker{.at = {0.0F, 20.0F}}};
	for (Asker& asker : askers) {
		const glm::vec2 ahead = asker.at + glm::vec2{6.0F, 0.0F};
		asker.mover = routedColonist(world, asker.at, asker.walks ? std::vector<glm::vec2>{asker.at, ahead} : std::vector<glm::vec2>{});
	}
	settle(*sys);
	for (Asker& asker : askers) {
		const glm::vec2 goal = asker.at + glm::vec2{6.0F, 3.0F};
		asker.ticket = sys->requestRoute(kLanding + asker.at, std::array{kLanding + goal}, kAgentRadius, {}, asker.mover);
	}
	const auto whereIs = [this](const Asker& asker) { return world::offset(kLanding, world.getComponent<ecs::Location>(asker.mover)->point); };
	const auto isMoved = [&](const Asker& asker) { return !isNear(whereIs(asker), asker.at); };
	for (const Asker& asker : {askers[0], askers[1]}) {
		spawnThing(world, "Test_NavSnapObstacle", asker.at + glm::vec2{0.3F, 0.0F});
	}
	for (int tick = 0; tick < 5 && !(isMoved(askers[0]) && isMoved(askers[1])); ++tick) {
		step(world, *sys);
	}
	ASSERT_TRUE(isMoved(askers[0]) && isMoved(askers[1])) << "nothing landed on them";
	EXPECT_FALSE(sys->routeTicketLive(askers[0].ticket));
	EXPECT_FALSE(sys->routeTicketLive(askers[1].ticket));
	EXPECT_FALSE(isMoved(askers[2]));
	EXPECT_TRUE(sys->routeTicketLive(askers[2].ticket));
	EXPECT_FALSE(sys->canStartFrom(kLanding + askers[0].at, {}, askers[0].mover));
	EXPECT_TRUE(sys->canStartFrom(kLanding + whereIs(askers[0]), {}, askers[0].mover));
}

// --- Colonists away from the others, and colonists moved off their routes -------------------

namespace {
	constexpr std::uint32_t kTestWaterDefId = 1002;

	// A Human the real AI drives on its own (no move order), offered the shipped chains: needs met but the one given.
	EntityID needyColonist(WalkRig& rig, glm::vec2 at, std::string_view need, float value) {
		if (rig.chains.evaluator == nullptr) {
			rig.world.registerSystem<ActionSystem>(ecs::testing::shippedActions());
			rig.chains = ecs::testing::WiredChains::of(
				ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
			);
			EXPECT_TRUE(rig.chains.errors.empty()) << ::testing::PrintToString(rig.chains.errors);
			ecs::testing::wireChains(rig.world, ecs::testing::shippedEntries(), rig.chains);
		}
		const EntityID	colonist = spawnRecoverableColonist(rig.world, at);
		rig.world.addComponent<Colonist>(colonist, Colonist{"Far"});
		rig.world.addComponent<AgentRadius>(colonist, AgentRadius{kAgentRadius, 1.0F});
		rig.world.addComponent<Appearance>(colonist, Appearance{"Human"});
		rig.world.addComponent<Action>(colonist, Action{});
		NeedsComponent& needs = *rig.world.getComponent<NeedsComponent>(colonist);
		for (const std::string_view other : {"hunger", "thirst", "energy", "bladder", "digestion"}) {
			needs.get(other).value = other == need ? value : 100.0F;
		}
		return colonist;
	}
} // namespace

// A thirsty colonist 110 m from the others and the view, knowing water 90 m on across open ground
// with placed obstacles in it, all of it walked out from Home: the mesh covers both ends wherever they
// are, so it gets a route and walks to the water, and never holds for an off-area endpoint (the old
// regions' failure).
TEST_F(NavigationSystemTest, FarColonistReachesWaterItKnows) {
	registerObstacle("Test_NavFarObstacle", 0.3F);
	WalkRig rig({0.0F, 0.0F});
	std::vector<glm::vec2> obstacles;
	for (float x = 120.0F; x < 190.0F; x += 7.0F) {
		obstacles.push_back({x, -3.0F + std::fmod(x, 6.0F)});
	}
	placeObstacles(rig.executor, "Test_NavFarObstacle", obstacles);
	const glm::vec2 home{0.0F, 0.0F};
	const glm::vec2 water{200.0F, 0.0F};
	addColonist(rig.world, home, "Home");
	meshBand(rig.world, {home, water});
	rig.start();

	const EntityID	colonist = needyColonist(rig, {110.0F, 0.0F}, "thirst", 10.0F);
	rig.world.getComponent<Memory>(colonist)->rememberWorldEntity(
		kLanding + water, kTestWaterDefId, static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Drinkable)));

	const Location& position = *rig.world.getComponent<Location>(colonist);
	const Task&		task	 = *rig.world.getComponent<Task>(colonist);
	float			nearest	 = glm::distance(world::offset(kLanding, position.point), water);
	bool			routed	 = false;
	for (int i = 0; i < 800 && nearest > 0.5F; ++i) {
		rig.world.update(0.1F);
		ASSERT_NE(task.navState, NavState::AwaitingMesh) << "tick " << i << ": held for an off-area endpoint";
		routed	= routed || (task.state == TaskState::Moving && isNear(task.targetPosition, water));
		nearest = std::min(nearest, glm::distance(world::offset(kLanding, position.point), water));
	}
	EXPECT_TRUE(routed) << "it never set off for the water";
	EXPECT_LT(nearest, 0.5F) << "never got to the water";
}

// The twin with nothing walked out from Home: the water 90 m on lies in no limit, so no known way
// joins him to it. The thirst option is not Selected, he never sets off for it, and he never waits
// for ground there (none is coming).
TEST_F(NavigationSystemTest, FarColonistDoesNotHoldForWaterNobodyWalkedTo) {
	WalkRig			rig({0.0F, 0.0F});
	const glm::vec2 water{200.0F, 0.0F};
	addColonist(rig.world, {0.0F, 0.0F}, "Home");
	rig.start();

	const EntityID colonist = needyColonist(rig, {110.0F, 0.0F}, "thirst", 10.0F);
	rig.world.getComponent<Memory>(colonist)->rememberWorldEntity(
		kLanding + water, kTestWaterDefId, static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Drinkable)));
	const Task& task = *rig.world.getComponent<Task>(colonist);
	for (int i = 0; i < 40; ++i) {
		rig.world.update(0.1F);
		ASSERT_NE(task.navState, NavState::AwaitingMesh) << "tick " << i << ": held for ground that is not coming";
		ASSERT_NE(task.targetPosition, kLanding + water) << "tick " << i << ": set off for water it has no known way to";
	}
	ASSERT_FALSE(rig.nav.inSimArea(kLanding + water));
	const EvaluatedOption* thirst = nullptr;
	for (const EvaluatedOption& option : rig.world.getComponent<DecisionTrace>(colonist)->options) {
		if (option.needSlot == ecs::testing::shippedNeedSlot("thirst")) {
			thirst = &option;
		}
	}
	ASSERT_NE(thirst, nullptr);
	EXPECT_NE(thirst->status, OptionStatus::Selected);
}

// A colonist walking a move order is moved 60 m (a dev teleport sets Location and nothing else). Its
// route is marked stale and replanned from where it now stands, so it walks to its goal instead of
// steering straight back at its old waypoint; with a wall it knows between the two it goes round.
TEST_F(NavigationSystemTest, ColonistMovedOffItsRouteReplansFromWhereItIs) {
	for (const bool wallBetween : {false, true}) {
		const char* where = wallBetween ? "wall between" : "open ground";
		WalkRig		rig({0.0F, 0.0F});
		if (wallBetween) {
			buildWall(rig.cw, {30000, -20000}, {30000, 50000}); // between the jump and the old route
		}
		rig.start();
		const glm::vec2 goal{20.0F, 5.0F};
		const EntityID	colonist = rig.walker({0.0F, 5.0F}, goal);
		for (const std::uint64_t id : allSegmentIds(rig.cw)) {
			rig.world.getComponent<Memory>(colonist)->rememberSegment(id);
		}
		for (int i = 0; i < 20; ++i) {
			rig.world.update(0.1F);
		}
		ecs::setPosition(rig.world, colonist, fromLanding(50.0F, 30.0F)); // what the dev teleport does
		const Location& position = *rig.world.getComponent<Location>(colonist);
		const Task& task = *rig.world.getComponent<Task>(colonist);
		for (int i = 0; i < 600 && glm::distance(world::offset(kLanding, position.point), goal) > 0.3F; ++i) {
			rig.world.update(0.1F);
			if (wallBetween) {
				ASSERT_FALSE(std::abs(world::offset(kLanding, position.point).x - 30.0F) < 0.15F && world::offset(kLanding, position.point).y > -20.0F && world::offset(kLanding, position.point).y < 50.0F)
					<< where << ", tick " << i << ": in the wall at " << world::offset(kLanding, position.point).x << ", " << world::offset(kLanding, position.point).y;
			}
		}
		EXPECT_TRUE(isNear(task.targetPosition, goal)) << where << ": the order was dropped";
		EXPECT_LT(glm::distance(world::offset(kLanding, position.point), goal), 0.3F) << where << ": never got back to its goal";
	}
}

// A colonist put on ground no mover has meshed (what the dev teleport does) has it meshed under him on
// the next tick: his limit there is urgent, so it goes in outside every budget.
TEST_F(NavigationSystemTest, TeleportOntoUnmeshedGroundMeshesOnArrival) {
	WalkRig rig({0.0F, 0.0F});
	rig.start();
	const EntityID colonist = needyColonist(rig, {0.0F, 0.0F}, "thirst", 100.0F);
	rig.world.update(0.1F);
	const glm::vec2 unmeshed{300.0F, 300.0F};
	ASSERT_FALSE(rig.nav.inSimArea(kLanding + unmeshed));
	ecs::setPosition(rig.world, colonist, kLanding + unmeshed);
	rig.world.update(0.1F);
	const glm::vec2 at = world::offset(kLanding, rig.world.getComponent<ecs::Location>(colonist)->point);
	EXPECT_TRUE(rig.nav.isValidPosition(kLanding + at)) << "not meshed a tick after the teleport";
	EXPECT_TRUE(rig.nav.inSimArea(kLanding + (at + glm::vec2{kDefaultSightRadius, 0.0F}))) << "what he sees is not meshed";
}

// In open water with no ground meshed round him, a colonist stands where he is, however much ground there is elsewhere in the
// mesh: nothing carries him to it. Once there is ground by him, he is set down on that.
TEST_F(NavigationSystemTest, AColonistInOpenWaterIsCarriedNowhere) {
	const world::WorldPoint sea = world::WorldPoint(geometry::globe::placeAtLatitudeLongitude(world::WorldGrid::active().planet(), -31.0, 171.0));
	WateredGround			ground{[&](MadeUpGround& made) {
		   made.addLake(pondRound(sea, {0.0, 0.0}, 400.0));
		   made.stand(sea.place(), 600.0);
	   }};
	WalkRig rig({0.0F, 0.0F}, &ground.made.keeper());
	placeNothingElsewhere(rig.executor, world::test::chunksAround(sea.chunk(), kFixtureChunkReach));
	rig.start();
	const EntityID colonist = needyColonist(rig, {0.0F, 0.0F}, "thirst", 100.0F);
	rig.world.update(0.1F);
	ASSERT_TRUE(rig.nav.isOnMesh(kLanding));

	ecs::setPosition(rig.world, colonist, sea);
	for (int tick = 0; tick < 20; ++tick) {
		rig.world.update(0.1F);
	}
	ASSERT_TRUE(rig.nav.inSimArea(sea)) << "the water round him isn't meshed";
	ASSERT_FALSE(rig.nav.isOnMesh(sea));
	EXPECT_EQ(rig.world.getComponent<Location>(colonist)->point, sea);

	const world::WorldPoint byTheShore = sea + glm::dvec2{195.0, 0.0};
	ecs::setPosition(rig.world, colonist, byTheShore);
	for (int tick = 0; tick < 20; ++tick) {
		rig.world.update(0.1F);
	}
	const world::WorldPoint ashore = rig.world.getComponent<Location>(colonist)->point;
	EXPECT_TRUE(rig.nav.isOnMesh(ashore));
	EXPECT_LT(world::distanceMeters(byTheShore, ashore), 20.0);
}

// The ground nearest a colonist in water is the nearest by true distance, over a border between chunks and over the pole.
TEST_F(NavigationSystemTest, AColonistInWaterGoesToTheNearestGroundOverABorderAndThePole) {
	const auto				 planet = world::WorldGrid::active().planet();
	world::WorldPoint border = world::WorldPoint(geometry::globe::placeAtLatitudeLongitude(planet, -31.0, 171.0));
	while ((border + glm::dvec2{1.0, 0.0}).chunk() == border.chunk()) {
		border = border + glm::dvec2{1.0, 0.0};
	}
	const world::WorldPoint pole = world::WorldPoint(geometry::globe::placeAtLatitudeLongitude(planet, 90.0, 0.0));
	for (const world::WorldPoint& middle : {border, pole}) {
		SCOPED_TRACE(middle == pole ? "the pole" : "a border");
		// The shore is 4 m past the middle one way, 12 m the other, and 8 m to the sides.
		WateredGround ground{[&](MadeUpGround& made) {
			made.addLake(pondRound(middle, {-4.0, 0.0}, 16.0));
			made.stand(middle.place(), 600.0);
		}};
		WalkRig rig({0.0F, 0.0F}, &ground.made.keeper());
		placeNothingElsewhere(rig.executor, world::test::chunksAround(middle.chunk(), kFixtureChunkReach));
		rig.start();
		const EntityID colonist = needyColonist(rig, {0.0F, 0.0F}, "thirst", 100.0F);
		rig.world.update(0.1F);

		const world::WorldPoint inWater = middle + glm::dvec2{-1.0, 0.0};
		ecs::setPosition(rig.world, colonist, inWater);
		world::WorldPoint now = inWater;
		for (int tick = 0; tick < 50 && now == inWater; ++tick) {
			rig.world.update(0.1F);
			now = rig.world.getComponent<Location>(colonist)->point;
		}
		EXPECT_TRUE(rig.nav.isOnMesh(now));
		const glm::dvec2 moved = world::offsetExact(middle, now) - world::offsetExact(middle, inWater);
		EXPECT_NEAR(moved.x, 5.0 + kAgentRadius, 0.15);
		EXPECT_NEAR(moved.y, 0.0, 0.15);
	}
}

// Points a few millimetres into a pond on the other side of the planet from the landing: the
// mesh test and the searches agree that each is off the mesh and where the nearest ground is, and a
// colonist set down on one is moved onto ground.
TEST_F(NavigationSystemTest, FarPointsJustOffTheMeshAreSnappedOnto) {
	const world::WorldPoint base = world::WorldPoint(geometry::globe::placeAtLatitudeLongitude(world::WorldGrid::active().planet(), -31.0, 171.0));
	WateredGround			ground{[&](MadeUpGround& made) {
		   made.addLake(pondRound(base, {40.0, 40.0}, 16.0));
		   made.stand(base.place(), 600.0);
	   }};
	WalkRig rig({0.0F, 0.0F}, &ground.made.keeper());
	placeNothingElsewhere(rig.executor, world::test::chunksAround(base.chunk(), kFixtureChunkReach));
	rig.start();
	const EntityID colonist = needyColonist(rig, {0.0F, 0.0F}, "thirst", 100.0F);
	rig.world.update(0.1F);
	const auto				at	 = [&base](std::int64_t xMillimeters, double y) {
		  return base + glm::dvec2{static_cast<double>(xMillimeters) / 1000.0, y};
	};
	ecs::setPosition(rig.world, colonist, at(20000, 40.0));
	rig.world.update(0.1F);
	ASSERT_TRUE(rig.nav.isOnMesh(at(20000, 40.0))) << "not meshed a tick after the teleport";

	std::optional<world::WorldPoint> firstOff;
	for (int row = 0; row < 9; ++row) {
		const double y = 36.0 + 0.5 * row;
		// The shore along this row: the first millimetre off the mesh walking east from land.
		std::int64_t land  = 20000;
		std::int64_t water = 40000;
		ASSERT_FALSE(rig.nav.isOnMesh(at(water, y))) << "the pond's centre row " << y;
		while (water - land > 1) {
			const std::int64_t mid = (land + water) / 2;
			(rig.nav.isOnMesh(at(mid, y)) ? land : water) = mid;
		}
		const world::WorldPoint off = at(water + 3, y);
		SCOPED_TRACE(::testing::Message() << "row " << y << ", " << water + 3 << " mm east");
		ASSERT_FALSE(rig.nav.isOnMesh(off));
		const std::optional<world::WorldPoint> snapped = rig.nav.nearestPathablePoint(off, kAgentRadius);
		ASSERT_TRUE(snapped.has_value());
		EXPECT_NE(*snapped, off);
		EXPECT_TRUE(rig.nav.isOnMesh(*snapped));
		EXPECT_LT(glm::length(world::offset(off, *snapped)), 2.0F * kAgentRadius);
		const std::optional<world::WorldPoint> ground = rig.nav.nearestPathablePoint(off);
		ASSERT_TRUE(ground.has_value());
		EXPECT_NE(*ground, off);
		EXPECT_TRUE(rig.nav.isOnMesh(*ground));
		EXPECT_LT(glm::length(world::offset(off, *ground)), 0.05F);
		firstOff = firstOff.value_or(off);
	}

	ecs::setPosition(rig.world, colonist, *firstOff);
	rig.world.update(0.1F);
	const world::WorldPoint after = rig.world.getComponent<Location>(colonist)->point;
	EXPECT_NE(after, *firstOff) << "the snap left him in the pond";
	EXPECT_TRUE(rig.nav.isOnMesh(after));
}

// A walker's route is restamped as ground lands round it, never asked for again: his own limits go
// in as he walks past what the lookout meshed, and a lookout's far off, and the order is his only
// request.
TEST_F(NavigationSystemTest, WalkingRouteIsNotAskedAgainAsLimitsLand) {
	WalkRig				rig({0.0F, 0.0F});
	rig.start();
	const std::uint64_t asked	   = rig.nav.routeStats().requests;
	const std::uint64_t generation = rig.nav.generation();
	const glm::vec2		goal{20.0F, 0.0F};
	const EntityID		colonist = rig.walker({-20.0F, 0.0F}, goal);
	const auto			at		 = [&rig, colonist] { return world::offset(kLanding, rig.world.getComponent<ecs::Location>(colonist)->point); };
	for (int i = 0; i < 600 && glm::distance(at(), goal) > 0.3F; ++i) {
		if (i == 10) {
			meshDisc(rig.world, {0.0F, 300.0F}, kColonistRange);
		}
		rig.world.update(0.1F);
	}
	EXPECT_LT(glm::distance(at(), goal), 0.3F) << "never arrived";
	EXPECT_GE(rig.nav.generation() - generation, 3U) << "too little ground landed during the walk to tell";
	EXPECT_EQ(rig.nav.routeStats().requests - asked, 1U) << "his route was asked for again as ground landed";
}

// --- Goals in ground that isn't coming ------------------------------------------------------

namespace {
	const EvaluatedOption* thirstOption(World& world, EntityID colonist) {
		for (const EvaluatedOption& option : world.getComponent<DecisionTrace>(colonist)->options) {
			if (option.needSlot == ecs::testing::shippedNeedSlot("thirst")) {
				return &option;
			}
		}
		return nullptr;
	}

	void rememberWater(World& world, EntityID colonist, glm::vec2 at) {
		world.getComponent<Memory>(colonist)->rememberWorldEntity(
			kLanding + at, kTestWaterDefId, static_cast<std::uint16_t>(1U << static_cast<std::size_t>(assets::CapabilityType::Drinkable)));
	}
} // namespace

// A thirsty colonist whose only known water lies in ground that is neither meshed nor loaded (a
// chunk dropped long ago, or never visited): the water reads unreachable, so the colonist doesn't
// hold for it; the thirst option finds no reachable source, as for any unreachable one.
TEST_F(NavigationSystemTest, WaterInGroundThatIsntComingIsSkipped) {
	WalkRig rig({0.0F, 0.0F});
	rig.start();
	ASSERT_FALSE(rig.nav.inSimArea(kLanding + kUnmeshed));
	EXPECT_FALSE(rig.nav.connected(fromLanding(0.0F, 0.0F), kLanding + kUnmeshed));

	const EntityID colonist = needyColonist(rig, {0.0F, 0.0F}, "thirst", 10.0F);
	rememberWater(rig.world, colonist, kUnmeshed);
	const Task& task = *rig.world.getComponent<Task>(colonist);
	for (int i = 0; i < 20; ++i) {
		rig.world.update(0.1F);
		ASSERT_NE(task.navState, NavState::AwaitingMesh) << "tick " << i << ": held for water in ground that isn't coming";
		ASSERT_NE(world::offset(kLanding, task.targetPosition), kUnmeshed) << "tick " << i;
	}
	const EvaluatedOption* thirst = thirstOption(rig.world, colonist);
	ASSERT_NE(thirst, nullptr);
	EXPECT_NE(thirst->status, OptionStatus::Selected) << "no reachable source";
}

// Knowing nearer water in ground no mover wants (so it isn't coming) and a farther source on ground
// walked to, the colonist takes the farther.
TEST_F(NavigationSystemTest, FartherReachableWaterBeatsNearerWaterInGroundThatIsntComing) {
	const glm::vec2 at{350.0F, 10.0F};
	const glm::vec2 gone{440.0F, 10.0F};	// beyond every limit, 90 m off
	const glm::vec2 meshed{250.0F, 10.0F}; // 100 m off
	WalkRig			rig(meshed);
	meshBand(rig.world, {meshed, at});
	rig.start();
	ASSERT_TRUE(rig.nav.inSimArea(kLanding + meshed));

	const EntityID colonist = needyColonist(rig, at, "thirst", 10.0F);
	rememberWater(rig.world, colonist, gone);
	rememberWater(rig.world, colonist, meshed);
	rig.world.update(0.1F);
	const EvaluatedOption* thirst = thirstOption(rig.world, colonist);
	ASSERT_NE(thirst, nullptr);
	EXPECT_EQ(thirst->status, OptionStatus::Selected);
	ASSERT_TRUE(thirst->targetPosition.has_value());
	EXPECT_TRUE(isNear(*thirst->targetPosition, meshed));
	EXPECT_NE(rig.world.getComponent<Task>(colonist)->navState, NavState::AwaitingMesh);
}

// --- What a structural change re-requests -----------------------------------------------------

// A wall built in an anchored chunk, far from a mover's route, moves generation() (so a goal waiting
// for its ground is asked again) but restamps the route, so nobody replans; a wall across the route
// makes that one stale.
TEST_F(NavigationSystemTest, StructuralChangesReRequestOnlyTheRoutesTheyCross) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	// Wider than the walker's own limit, so the ground he would take is meshed already.
	meshDisc(world, {0.0F, 0.0F}, 2.0F * (kDefaultSightRadius + kSightBufferMeters));
	settle(sys);
	const EntityID		walker	   = routedMover(world, sys, {0.0F, 0.0F}, {60.0F, 0.0F});
	const std::uint64_t generation = sys.generation();

	buildWall(cw, {20000, 40000}, {40000, 40000}); // 40 m off the route, in the walker's chunk
	step(world, sys);
	settle(sys);
	EXPECT_NE(sys.generation(), generation) << "a waiting goal here would be asked again";
	EXPECT_FALSE(stale(world, sys, walker)) << "a wall off the route replanned it";

	buildWall(cw, {30000, -5000}, {30000, 5000}); // across it
	step(world, sys);
	settle(sys);
	EXPECT_TRUE(stale(world, sys, walker)) << "a wall across the route didn't";
}

// --- Doors by their settings ---------------------------------------------------------------------

namespace {
	// The landing's room with a door, and whoever walks near it, by nav and the doors alone: nobody moves.
	struct DoorRig {
		PlacementExecutor executor{AssetRegistry::Get()};
		ConstructionWorld cw;
		World			  world;
		TimeSystem&		  clock = world.registerSystem<TimeSystem>(testPlanetClock());
		DoorSystem&		  doors = world.registerSystem<DoorSystem>();
		NavigationSystem& nav = world.registerSystem<NavigationSystem>();
		OpeningId		  door = kInvalidOpening;

		DoorRig() {
			buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);
			door = cw.openings().front().id;
			placeNothingElsewhere(executor);
			nav.setGround(openLand());
			nav.setPlacementData(&executor);
			nav.setConstructionWorld(&cw);
			doors.setConstructionWorld(&cw);
			// Wider than any walker's own limit, so the ground he would take is meshed already.
			meshDisc(world, {2.0F, 10.0F}, 2.0F * (kDefaultSightRadius + kSightBufferMeters));
			settle(nav);
		}

		// Somebody on a straight route, his task to walk it.
		EntityID walking(glm::vec2 from, glm::vec2 to) {
			const EntityID mover = routedMover(world, nav, from, to);
			world.addComponent<MovementTarget>(mover, MovementTarget{.target = kLanding + to, .active = true});
			Task task;
			task.state = TaskState::Moving;
			world.addComponent<Task>(mover, std::move(task));
			return mover;
		}

		[[nodiscard]] bool isWalking(EntityID mover) {
			return world.getComponent<NavPath>(mover)->valid && world.getComponent<MovementTarget>(mover)->active && !stale(world, nav, mover);
		}

		void set(DoorSetting setting) {
			ASSERT_TRUE(cw.setDoorSetting(door, setting));
			step(world, nav);
		}

		// The length of his way, or none.
		std::optional<float> wayOf(EntityID mover, glm::vec2 from, glm::vec2 to) {
			const std::array<world::WorldPoint, 1> goal{kLanding + to};
			const nav::RouteTicket				   ticket = nav.requestRoute(kLanding + from, goal, kAgentRadius, {}, mover);
			for (int tick = 0; tick < 100; ++tick) {
				if (const std::optional<NavigationSystem::RouteAnswer> answer = nav.takeRouteAnswer(ticket)) {
					return answer->outcome == nav::RouteOutcome::Routed ? std::optional<float>(answer->lengthMeters) : std::nullopt;
				}
				step(world, nav);
			}
			ADD_FAILURE() << "no answer";
			return std::nullopt;
		}
	};
} // namespace

// A lock stops whoever is walking through the door and nobody else, and moves no wall, no mesh, and no label; the unlocking
// lets every "no known way" lapse.
TEST_F(NavigationSystemTest, ALockStopsOnlyThoseWhoseRouteGoesThroughTheDoor) {
	DoorRig		   rig;
	const EntityID through = rig.walking({2.0F, -4.0F}, kInside);
	const EntityID past = rig.walking({-6.0F, -4.0F}, {10.0F, -4.0F});
	const EntityID gone = rig.walking({2.0F, -4.0F}, {2.0F, 2.0F});
	settle(rig.nav);
	step(rig.world, rig.nav);
	ecs::setPosition(rig.world, gone, kLanding + glm::vec2{2.0F, 1.0F}); // through it already
	step(rig.world, rig.nav);
	ASSERT_EQ(rig.doors.doorsOnRoute(gone).size(), 1U);
	for (const EntityID mover : {through, past, gone}) {
		ASSERT_TRUE(rig.isWalking(mover));
	}
	ASSERT_EQ(rig.doors.doorsOnRoute(through).size(), 1U);
	(void)rig.nav.takeLandedPatchBoxes();

	const auto untouched = [&rig] {
		return std::array<std::uint64_t, 3>{rig.cw.version(), rig.nav.navMesh().epoch(), rig.nav.navMesh().components().epoch()};
	};
	const auto			before = untouched();
	const std::uint64_t connectivity = rig.nav.connectivityEpoch();
	const std::uint64_t generation = rig.nav.generation();

	EXPECT_FALSE(rig.nav.wallBlocksReach(kLanding + glm::vec2{2.0F, -0.5F}, kLanding + glm::vec2{2.0F, 0.5F}));

	rig.set(DoorSetting::LockedClosed);
	EXPECT_FALSE(rig.world.getComponent<NavPath>(through)->valid);
	EXPECT_FALSE(rig.world.getComponent<MovementTarget>(through)->active) << "he would walk straight at his goal";
	EXPECT_EQ(rig.world.getComponent<Task>(through)->navState, NavState::AwaitingRoute);
	EXPECT_TRUE(rig.isWalking(past));
	EXPECT_TRUE(rig.isWalking(gone));
	EXPECT_EQ(rig.nav.generation(), generation + 1);
	EXPECT_EQ(rig.nav.connectivityEpoch(), connectivity) << "a lock opens no way";
	EXPECT_EQ(rig.nav.takeLandedPatchBoxes().size(), 1U);
	EXPECT_TRUE(rig.nav.wallBlocksReach(kLanding + glm::vec2{2.0F, -0.5F}, kLanding + glm::vec2{2.0F, 0.5F}));
	EXPECT_FALSE(rig.wayOf(through, kOutside, kInside).has_value());

	rig.set(DoorSetting::Ordinary);
	EXPECT_NE(rig.nav.connectivityEpoch(), connectivity);
	EXPECT_TRUE(rig.isWalking(past));
	EXPECT_TRUE(rig.wayOf(through, kOutside, kInside).has_value());
	EXPECT_EQ(untouched(), before);
}

// A door opening or closing is nothing to nav, and an ordinary one costs a person nothing over one always open. An animal
// opens none: only an always-open door is a way for it, but for the doorway it is in.
TEST_F(NavigationSystemTest, AnAnimalGoesOnlyThroughADoorSetAlwaysOpen) {
	DoorRig		   rig;
	const EntityID person = rig.walking({-6.0F, -4.0F}, {10.0F, -4.0F});
	const EntityID animal = rig.world.createEntity();
	ecs::setPosition(rig.world, animal, kLanding + kOutside);
	rig.world.addComponent<AgentRadius>(animal, AgentRadius{});
	rig.world.addComponent<WildAnimal>(animal, ecs::test::testAnimal());
	settle(rig.nav);
	step(rig.world, rig.nav);

	const std::optional<float> ordinary = rig.wayOf(person, kOutside, kInside);
	EXPECT_TRUE(ordinary.has_value());
	EXPECT_FALSE(rig.wayOf(animal, kOutside, kInside).has_value());
	const std::uint64_t generation = rig.nav.generation();
	ecs::setPosition(rig.world, person, kLanding + glm::vec2{2.0F, 0.0F});
	step(rig.world, rig.nav);
	ASSERT_TRUE(rig.doors.stateOf(rig.door)->isOpen);
	EXPECT_EQ(rig.nav.generation(), generation);
	EXPECT_FALSE(rig.wayOf(animal, kOutside, kInside).has_value()) << "it stands open, but not for good";
	ecs::setPosition(rig.world, person, kLanding + glm::vec2{-6.0F, -4.0F});

	rig.set(DoorSetting::AlwaysOpen);
	EXPECT_EQ(rig.wayOf(person, kOutside, kInside), ordinary);
	EXPECT_TRUE(rig.wayOf(animal, kOutside, kInside).has_value());

	ecs::setPosition(rig.world, animal, kLanding + glm::vec2{2.0F, 0.0F});
	rig.set(DoorSetting::Ordinary);
	EXPECT_TRUE(rig.wayOf(animal, {2.0F, 0.0F}, kOutside).has_value());
	EXPECT_TRUE(rig.wayOf(animal, {2.0F, 0.0F}, kInside).has_value());
	ecs::setPosition(rig.world, animal, kLanding + kOutside);
	step(rig.world, rig.nav);
	EXPECT_FALSE(rig.wayOf(animal, kOutside, kInside).has_value()) << "it is out of the doorway";

	const EntityID thing = rig.world.createEntity();
	ecs::setPosition(rig.world, thing, kLanding + glm::vec2{2.0F, 0.0F});
	rig.world.addComponent<ecs::ResourceStack>(thing, ecs::ResourceStack{.quantity = 1});
	step(rig.world, rig.nav);
	step(rig.world, rig.nav);
	EXPECT_TRUE(rig.wayOf(animal, kOutside, kInside).has_value()) << "what lies in it holds it open";
	rig.world.destroyEntity(thing);
	step(rig.world, rig.nav);
	step(rig.world, rig.nav);
	EXPECT_FALSE(rig.wayOf(animal, kOutside, kInside).has_value());
}

// On its way through a door left always open, an animal stands once the door is an ordinary one, and a person walks on.
TEST_F(NavigationSystemTest, AnAnimalIsStoppedByADoorNoLongerAlwaysOpen) {
	DoorRig		   rig;
	const EntityID animal = rig.walking({2.0F, -4.0F}, kInside);
	rig.world.addComponent<WildAnimal>(animal, ecs::test::testAnimal());
	const EntityID person = rig.walking({2.2F, -4.0F}, kInside);
	settle(rig.nav);
	rig.set(DoorSetting::AlwaysOpen);
	step(rig.world, rig.nav);
	ASSERT_TRUE(rig.isWalking(animal));
	rig.set(DoorSetting::Ordinary);
	EXPECT_FALSE(rig.world.getComponent<NavPath>(animal)->valid);
	EXPECT_TRUE(rig.isWalking(person));
}

// A straight walk is clear up to where his disc is against the first wall he knows: square on, aslant, at a joined corner, and
// at a wall's free end. One that starts with him against a wall is clear away from it and along it. It goes through a door only
// if he knows it and it isn't locked.
TEST_F(NavigationSystemTest, AStraightWalkIsClearUpToTheFirstWallHeKnows) {
	DoorRig rig;
	buildWall(rig.cw, {6000, -4000}, {8000, -4000});
	const std::unordered_set<std::uint64_t> walls = allSegmentIds(rig.cw);
	const std::unordered_set<std::uint64_t> none;
	const std::unordered_set<std::uint64_t> doors{rig.door};
	const auto clear = [&](glm::vec2 from, glm::vec2 way, const std::unordered_set<std::uint64_t>& knownWalls,
						   const std::unordered_set<std::uint64_t>& knownDoors) {
		const geometry::nav::BeliefFilter belief{.knownSegments = &knownWalls, .knownOpenings = &knownDoors};
		const world::WorldPoint start = kLanding + from;
		const world::WorldPoint end = kLanding + (from + way);
		const float meters = rig.nav.clearWalkFrom(start, glm::length(way), kAgentRadius, belief)(end);
		EXPECT_EQ(rig.nav.wallBlocksWalking(start, end, belief), meters < glm::length(way) - 0.01F);
		return meters;
	};
	constexpr glm::vec2 kMiddle{2.0F, 2.0F};
	constexpr glm::vec2 kThroughTheDoor{0.0F, -8.0F};
	constexpr float		kWhole = 8.0F;
	constexpr float		kNear = 1e-3F;
	constexpr float		kClearance = kAgentRadius + NavigationSystem::kStandMarginMeters;
	constexpr float		kToWall = 2.0F - 0.1F - kClearance;
	EXPECT_NEAR(clear(kMiddle, kThroughTheDoor, walls, none), kToWall, kNear) << "a door he doesn't know is wall";
	EXPECT_NEAR(clear(kMiddle, kThroughTheDoor, walls, doors), kWhole, kNear);
	EXPECT_NEAR(clear(kMiddle, kThroughTheDoor, none, none), kWhole, kNear) << "a wall he doesn't know shortened his walk";
	EXPECT_NEAR(clear(kMiddle, {8.0F, 0.0F}, walls, doors), kToWall, kNear);
	EXPECT_NEAR(clear(kMiddle, {8.0F, -2.0F}, walls, doors), kToWall * std::sqrt(1.0625F), kNear) << "aslant";
	EXPECT_NEAR(clear(kMiddle, {1.0F, 0.0F}, walls, doors), 1.0F, kNear) << "short of the wall";

	// Across the room's corner at the landing from outside, 3 m from where it passes nearest: through the round of the joint
	// alone, past the faces of both walls.
	const glm::vec2 acrossTheCorner = glm::vec2{1.0F, -1.0F} / std::sqrt(2.0F);
	const glm::vec2 nearestTheCorner{-0.06F, -0.06F};
	const float		halfAcross = std::sqrt((0.1F + kClearance) * (0.1F + kClearance) - glm::dot(nearestTheCorner, nearestTheCorner));
	EXPECT_NEAR(clear(nearestTheCorner - 3.0F * acrossTheCorner, 8.0F * acrossTheCorner, walls, doors), 3.0F - halfAcross, kNear) << "a joined corner";

	EXPECT_NEAR(clear({3.0F, -4.0F}, {8.0F, 0.0F}, walls, doors), 3.0F - kClearance, kNear) << "a free end";
	EXPECT_NEAR(clear({5.8F, -6.0F}, {0.0F, 4.0F}, walls, doors), 4.0F, kNear) << "past a free end";

	constexpr glm::vec2 kAgainstTheWall{2.0F, 2.7F};
	EXPECT_EQ(clear(kAgainstTheWall, {0.0F, 2.0F}, walls, doors), 0.0F);
	EXPECT_NEAR(clear(kAgainstTheWall, {0.0F, -1.0F}, walls, doors), 1.0F, kNear) << "away from it";
	EXPECT_NEAR(clear(kAgainstTheWall, {1.0F, 0.0F}, walls, doors), 1.0F, kNear) << "along it";

	rig.set(DoorSetting::LockedClosed);
	EXPECT_NEAR(clear(kMiddle, kThroughTheDoor, walls, doors), kToWall, kNear);
}

// With another construction world, whose door has the same id and isn't locked, no lock of the old one holds, nor any search
// asked under it.
TEST_F(NavigationSystemTest, AnotherConstructionWorldHasNoneOfTheLocksOfTheLast) {
	ConstructionWorld other;
	buildRoom(other, /*withOpening=*/true, /*pathableOpening=*/true);
	DoorRig rig;
	ASSERT_EQ(other.openings().front().id, rig.door);
	const EntityID person = rig.walking({-6.0F, -4.0F}, {10.0F, -4.0F});
	settle(rig.nav);
	rig.set(DoorSetting::LockedClosed);
	const auto isBlocked = [&rig] { return rig.nav.wallBlocksReach(kLanding + glm::vec2{2.0F, -0.5F}, kLanding + glm::vec2{2.0F, 0.5F}); };
	ASSERT_TRUE(isBlocked());
	const std::uint64_t					   revision = rig.nav.closedDoorsRevision();
	const std::array<world::WorldPoint, 1> goal{kLanding + kInside};
	const nav::RouteTicket				   ticket = rig.nav.requestRoute(kLanding + kOutside, goal, kAgentRadius, {}, person);

	rig.nav.setConstructionWorld(&other);
	EXPECT_NE(rig.nav.closedDoorsRevision(), revision);
	EXPECT_FALSE(isBlocked()) << "before a tick has run";
	step(rig.world, rig.nav);
	EXPECT_FALSE(rig.nav.routeTicketLive(ticket)) << "searched for by the old world's locks";
	EXPECT_TRUE(rig.wayOf(person, kOutside, kInside).has_value());
}

namespace {
	// Colonists the player sends through the room's door, who know it and its walls, with the doors and the walls solid.
	struct LockRig : WalkRig {
		DoorSystem& doors = world.registerSystem<DoorSystem>();
		OpeningId	door = kInvalidOpening;

		LockRig()
			: WalkRig({2.0F, 12.0F}) {
			buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);
			door = cw.openings().front().id;
			doors.setConstructionWorld(&cw);
			start();
			addWallCollision();
		}

		EntityID sent(glm::vec2 from, glm::vec2 to) {
			const EntityID mover = walker(from, to);
			Memory&		   memory = *world.getComponent<Memory>(mover);
			for (const std::uint64_t wall : allSegmentIds(cw)) {
				memory.rememberSegment(wall);
			}
			memory.rememberOpening(door);
			return mover;
		}

		[[nodiscard]] glm::vec2 at(EntityID mover) { return world::offset(kLanding, world.getComponent<Location>(mover)->point); }
		[[nodiscard]] bool		isTold(EntityID mover) { return world.getComponent<MovementTarget>(mover)->active; }
		[[nodiscard]] bool		isInDoorway(EntityID mover) { return std::abs(at(mover).y) < kInDoorway - kTolerance; }

		// One tick, in which nobody goes farther than he walks, and the door shuts on nobody.
		void tick(const std::vector<EntityID>& movers) {
			constexpr float		   kTick = 1.0F / 60.0F;
			std::vector<glm::vec2> before;
			for (const EntityID mover : movers) {
				before.push_back(at(mover));
			}
			world.update(kTick);
			for (std::size_t index = 0; index < movers.size(); ++index) {
				const EntityID mover = movers[index];
				const float	   stride = world.getComponent<MovementTarget>(mover)->speed * clock.speedScale() * kTick;
				EXPECT_LT(glm::distance(at(mover), before[index]), stride + kTolerance) << "pushed at (" << at(mover).x << ", " << at(mover).y << ")";
				EXPECT_TRUE(doors.stateOf(door)->isOpen || !isInDoorway(mover)) << "shut on at y " << at(mover).y;
			}
		}

		// He is in it from his own radius short of the wall's face, 0.1 m off its middle.
		static constexpr float kInDoorway = 0.1F + kAgentRadius;
		static constexpr float kTolerance = 0.01F; // more than a place's rounding
	};
} // namespace

// Locked with no more than his leading edge in the doorway, he goes through all the same, or back out if he is sent there.
TEST_F(NavigationSystemTest, WhoeverIsInADoorwayAsItLocksLeavesItEitherWay) {
	for (const GameSpeed speed : {GameSpeed::Normal, GameSpeed::VeryFast}) {
		for (const bool isSentBack : {false, true}) {
			SCOPED_TRACE(::testing::Message() << "speed " << static_cast<int>(speed) << (isSentBack ? ", sent back" : ", going on"));
			LockRig		   rig;
			const EntityID mover = rig.sent({2.0F, -2.0F}, {1.0F, 2.0F});
			rig.clock.setSpeed(speed);
			for (int tick = 0; tick < 600 && !rig.isInDoorway(mover); ++tick) {
				rig.tick({mover});
			}
			ASSERT_TRUE(rig.isInDoorway(mover));
			if (speed == GameSpeed::Normal) {
				ASSERT_LT(rig.at(mover).y, -0.1F) << "only his edge is to be in it";
			}
			ASSERT_TRUE(rig.cw.setDoorSetting(rig.door, DoorSetting::LockedClosed));
			if (isSentBack) {
				ASSERT_TRUE(rig.ai->issuePlayerMoveOrder(mover, fromLanding(6.0F, -2.0F)).has_value());
			}
			for (int tick = 0; tick < 600; ++tick) {
				rig.tick({mover});
			}
			const glm::vec2 stands = rig.at(mover);
			const glm::vec2 goal = isSentBack ? glm::vec2{6.0F, -2.0F} : glm::vec2{1.0F, 2.0F};
			EXPECT_LT(glm::distance(stands, goal), 0.5F) << "he stands at (" << stands.x << ", " << stands.y << ")";

			// Out of it, the door is locked to him as to anyone.
			const bool wasInside = stands.y > 0.0F;
			ASSERT_TRUE(rig.ai->issuePlayerMoveOrder(mover, kLanding + (wasInside ? kOutside : kInside)).has_value());
			for (int tick = 0; tick < 300; ++tick) {
				rig.tick({mover});
			}
			EXPECT_EQ(rig.at(mover).y > 0.0F, wasInside);
			EXPECT_FALSE(rig.isTold(mover)) << "left walking at the shut door";
		}
	}
}

// Standing in the doorway with nowhere to go as it locks, he steps out of it by the nearer side at his walking pace, and it
// shuts behind him. So does one shoved in before the first is out. An unlocked doorway he may stand in.
TEST_F(NavigationSystemTest, WhoeverStandsInADoorwayAsItLocksStepsOutOfIt) {
	for (const GameSpeed speed : {GameSpeed::Normal, GameSpeed::VeryFast}) {
		for (const float off : {-0.2F, 0.1F}) {
			SCOPED_TRACE(::testing::Message() << "speed " << static_cast<int>(speed) << ", standing at y " << off);
			LockRig				 rig;
			const EntityID		 first = rig.sent({2.0F, -3.0F}, {2.0F, -3.0F});
			const EntityID		 second = rig.sent({5.0F, -3.0F}, {5.0F, -3.0F});
			const std::vector	 both{first, second};
			const auto			 setAt = [&rig](EntityID mover, glm::vec2 at) { ecs::setPosition(rig.world, mover, kLanding + at); };
			for (int tick = 0; tick < 60; ++tick) {
				rig.tick(both);
			}
			ASSERT_FALSE(rig.isTold(first) || rig.isTold(second));
			setAt(first, {2.0F, off});
			rig.clock.setSpeed(speed);
			for (int tick = 0; tick < 60; ++tick) {
				rig.tick(both);
			}
			EXPECT_LT(glm::distance(rig.at(first), {2.0F, off}), LockRig::kTolerance) << "moved from an unlocked doorway";

			ASSERT_TRUE(rig.cw.setDoorSetting(rig.door, DoorSetting::LockedClosed));
			rig.tick(both);
			EXPECT_GT(std::abs(rig.at(first).y), std::abs(off)) << "he waits";
			const bool isShovedIn = speed == GameSpeed::Normal;
			if (isShovedIn) {
				ASSERT_TRUE(rig.doors.stateOf(rig.door)->isOpen);
				setAt(second, {1.7F, -off});
			}
			for (int tick = 0; tick < 60; ++tick) {
				rig.tick(both);
			}
			EXPECT_FALSE(rig.isInDoorway(first)) << "at y " << rig.at(first).y;
			EXPECT_EQ(rig.at(first).y > 0.0F, off > 0.0F);
			if (isShovedIn) {
				EXPECT_FALSE(rig.isInDoorway(second)) << "at y " << rig.at(second).y;
			}
			EXPECT_FALSE(rig.doors.stateOf(rig.door)->isOpen);
			const glm::vec2 stands = rig.at(first);
			for (int tick = 0; tick < 60; ++tick) {
				rig.tick(both);
			}
			EXPECT_LT(glm::distance(rig.at(first), stands), LockRig::kTolerance) << "he goes on past it";
		}
	}
}

// Unlocking the door lets him stay in the doorway where he has got to on his way out.
TEST_F(NavigationSystemTest, HeStaysInADoorwayOnceItIsUnlocked) {
	LockRig		   rig;
	const EntityID mover = rig.sent({2.0F, -3.0F}, {2.0F, -3.0F});
	for (int tick = 0; tick < 60; ++tick) {
		rig.tick({mover});
	}
	ecs::setPosition(rig.world, mover, kLanding + glm::vec2{2.0F, -0.05F});
	rig.tick({mover});
	ASSERT_TRUE(rig.cw.setDoorSetting(rig.door, DoorSetting::LockedClosed));
	const glm::vec2 stood = rig.at(mover);
	for (int tick = 0; tick < 3; ++tick) {
		rig.tick({mover});
	}
	EXPECT_LT(rig.at(mover).y, stood.y);
	ASSERT_TRUE(rig.isInDoorway(mover));
	ASSERT_TRUE(rig.cw.setDoorSetting(rig.door, DoorSetting::Ordinary));
	rig.tick({mover});
	const glm::vec2 stands = rig.at(mover);
	for (int tick = 0; tick < 30; ++tick) {
		rig.tick({mover});
	}
	EXPECT_LT(glm::distance(rig.at(mover), stands), LockRig::kTolerance);
	EXPECT_TRUE(rig.doors.stateOf(rig.door)->isOpen);
}

// A thing lying in a locked doorway keeps it open and in everybody's ways, until it is gone.
TEST_F(NavigationSystemTest, AThingInALockedDoorwayLetsPeopleThrough) {
	LockRig rig;
	ASSERT_TRUE(rig.cw.setDoorSetting(rig.door, DoorSetting::LockedClosed));
	const EntityID thing = rig.world.createEntity();
	ecs::setPosition(rig.world, thing, kLanding + glm::vec2{2.0F, 0.0F});
	rig.world.addComponent<ecs::ResourceStack>(thing, ecs::ResourceStack{.quantity = 1});
	const auto isBlocked = [&rig] { return rig.nav.wallBlocksReach(kLanding + glm::vec2{2.0F, -0.5F}, kLanding + glm::vec2{2.0F, 0.5F}); };
	const EntityID mover = rig.sent({2.0F, -3.0F}, {2.0F, 2.0F});
	for (int tick = 0; tick < 600 && rig.at(mover).y < 1.5F; ++tick) {
		rig.tick({mover});
	}
	EXPECT_GE(rig.at(mover).y, 1.5F) << "through it";
	EXPECT_TRUE(rig.doors.stateOf(rig.door)->isOpen);
	EXPECT_FALSE(isBlocked());

	rig.world.destroyEntity(thing);
	for (int tick = 0; tick < 5; ++tick) {
		rig.tick({mover});
	}
	EXPECT_FALSE(rig.doors.stateOf(rig.door)->isOpen);
	EXPECT_TRUE(isBlocked());
}

// With no room beside the wall on the nearer side, he steps out by the other.
TEST_F(NavigationSystemTest, HeStepsOutOfALockedDoorwayWhereThereIsRoom) {
	LockRig		   rig;
	const auto	   wall = rig.cw.commitSegment(construction::test::landingFrame(), {0, -500}, {4000, -500}, "Wood", "Standard", construction::kInvalidFoundation, rig.cw.version());
	ASSERT_TRUE(wall.ok());
	ASSERT_TRUE(rig.cw.setSegmentState(wall.id, construction::FoundationState::Built));
	settle(rig.nav);
	const EntityID mover = rig.sent({2.0F, 1.5F}, {2.0F, 1.5F});
	for (int tick = 0; tick < 60; ++tick) {
		rig.tick({mover});
	}
	ecs::setPosition(rig.world, mover, kLanding + glm::vec2{2.0F, -0.05F});
	rig.tick({mover});
	ASSERT_TRUE(rig.cw.setDoorSetting(rig.door, DoorSetting::LockedClosed));
	for (int tick = 0; tick < 60; ++tick) {
		rig.tick({mover});
	}
	EXPECT_GT(rig.at(mover).y, LockRig::kInDoorway - LockRig::kTolerance);
	EXPECT_FALSE(rig.doors.stateOf(rig.door)->isOpen);
}

// A stride short of a doorway somebody ahead of him holds open as it locks, he stops there, and neither follows him in nor
// walks at the door once it is shut.
TEST_F(NavigationSystemTest, NobodyFollowsAnotherThroughADoorLockedWhileItIsHeldOpen) {
	for (const GameSpeed speed : {GameSpeed::Normal, GameSpeed::VeryFast}) {
		SCOPED_TRACE(::testing::Message() << "speed " << static_cast<int>(speed));
		LockRig		   rig;
		const EntityID leader = rig.sent({2.0F, -3.0F}, {1.0F, 2.0F});
		const EntityID follower = rig.sent({2.0F, -3.65F}, {3.0F, 2.0F});
		for (int tick = 0; tick < 60 && !(rig.isTold(leader) && rig.isTold(follower)); ++tick) {
			rig.tick({leader, follower});
		}
		ASSERT_TRUE(rig.isTold(leader) && rig.isTold(follower));

		rig.clock.setSpeed(speed);
		const auto isAStrideOff = [&rig, follower] {
			const float stride = rig.world.getComponent<MovementTarget>(follower)->speed * rig.clock.speedScale() / 60.0F;
			return rig.at(follower).y + stride > -LockRig::kInDoorway;
		};
		for (int tick = 0; tick < 600 && !isAStrideOff(); ++tick) {
			rig.tick({leader, follower});
		}
		ASSERT_TRUE(isAStrideOff());
		ASSERT_FALSE(rig.isInDoorway(follower));
		ASSERT_LT(rig.at(follower).y, 0.0F);
		ASSERT_TRUE(rig.isInDoorway(leader)) << "at y " << rig.at(leader).y;
		ASSERT_TRUE(rig.doors.stateOf(rig.door)->isOpen);
		ASSERT_TRUE(rig.cw.setDoorSetting(rig.door, DoorSetting::LockedClosed));

		float	   farthest = rig.at(follower).y;
		const auto standsOutside = [&] {
			for (int tick = 0; tick < 600; ++tick) {
				rig.tick({leader, follower});
				farthest = std::max(farthest, rig.at(follower).y);
			}
			EXPECT_LT(farthest, LockRig::kTolerance - LockRig::kInDoorway) << "he went in after the lock";
			EXPECT_FALSE(rig.isTold(follower)) << "left walking at the shut door";
		};
		standsOutside();
		EXPECT_LT(glm::distance(rig.at(leader), {1.0F, 2.0F}), 0.5F) << "whoever held it open goes on";
		EXPECT_FALSE(rig.doors.stateOf(rig.door)->isOpen);

		ASSERT_TRUE(rig.ai->issuePlayerMoveOrder(follower, kLanding + kInside).has_value());
		standsOutside();
	}
}

// --- Anchored ground stays -----------------------------------------------------------------------

// A player sends a colonist 300 m east over ground a lookout has meshed and since left, then the
// camera pans 2 km away and wanders on over ten more. The colonist anchors the ground within his
// own range as he walks, so it is kept and the nav mesh keeps it meshed, and
// he arrives.
TEST_F(NavigationSystemTest, LongMoveOrderKeepsItsGroundWhileTheCameraWanders) {
	HeldGround		  ground;
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& nav = world.registerSystem<NavigationSystem>();
	nav.setGround(&ground.keeper());
	wireEmptyPlacement(nav);
	nav.setConstructionWorld(&cw);
	const glm::vec2 from{-150.0F, 0.0F};
	const glm::vec2 to{150.0F, 0.0F};
	const EntityID	colonist = spawnRecoverableColonist(world, from);
	world.addComponent<Colonist>(colonist, Colonist{"Walker"});
	world.addComponent<AgentRadius>(colonist, AgentRadius{kAgentRadius, 1.0F});
	const EntityID lookout = meshAround(world, {0.0F, 0.0F}, 200.0F);
	constexpr double kLookMeters = 50.0; // each stop's chunks are made for it, and dropped at the next
	ground.look(from, kLookMeters);
	step(world, nav);
	ground.load();
	settle(nav);
	world.destroyEntity(lookout);
	auto& ai =
		world.registerSystem<AIDecisionSystem>(AssetRegistry::Get(), assets::RecipeRegistry::Get());
	ai.setNavigationSystem(&nav);
	world.registerSystem<MovementSystem>();
	world.registerSystem<PhysicsSystem>();
	NeedsComponent& needs = *world.getComponent<NeedsComponent>(colonist);
	for (const std::string_view need : {"hunger", "thirst", "energy", "bladder", "digestion"}) {
		needs.get(need).value = 100.0F;
	}
	ai.enterControl(colonist);
	ASSERT_TRUE(ai.issuePlayerMoveOrder(colonist, kLanding + to).has_value());
	const auto routed = [&] {
		const NavPath* path = world.getComponent<NavPath>(colonist);
		return path != nullptr && path->valid;
	};
	for (int i = 0; i < 10 && !routed(); ++i) {
		world.update(0.05F);
	}
	ASSERT_TRUE(routed()) << "no route east";

	Location&						 position = *world.getComponent<Location>(colonist);
	for (int tick = 0; tick < 12000 && glm::distance(world::offset(kLanding, position.point), to) > 0.3F; ++tick) {
		// A stop for every twenty metres he walks, two to twelve kilometres east.
		ground.look({2000.0F + 700.0F * static_cast<float>((tick / 200) % 15), 0.0F}, kLookMeters);
		ground.load();
		world.update(0.05F);
		ASSERT_TRUE(nav.inSimArea(fromLanding(world::offset(kLanding, position.point).x + 20.0F, 0.0F)) || glm::distance(world::offset(kLanding, position.point), to) < 20.0F)
			<< "the ground ahead was dropped at tick " << tick;
		// The mesh keeps what it has, so it can't show a hold let go.
		ASSERT_TRUE(ground.isThere(world::offset(kLanding, position.point), GroundScope::Simulation)) << "his ground was let go at tick " << tick;
	}
	EXPECT_LT(glm::distance(world::offset(kLanding, position.point), to), 0.3F) << "never arrived";
}

// --- What the camera can't move ---------------------------------------------------------------

// --- Stale stays stale ---------------------------------------------------------------------------

// A route a wall was built across is stale; an unrelated wall job, which restamps the routes it
// doesn't cross, leaves it stale.
TEST_F(NavigationSystemTest, StaleRouteStaysStaleThroughAnUnrelatedWallJob) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);
	const EntityID hit	  = routedMover(world, sys, {1.0F, 40.0F}, {31.0F, 40.0F});
	const EntityID missed = routedMover(world, sys, {1.0F, 10.0F}, {31.0F, 10.0F});
	buildWall(cw, {10000, 37000}, {10000, 43000});
	step(world, sys);
	settle(sys);
	ASSERT_TRUE(stale(world, sys, hit));
	ASSERT_FALSE(stale(world, sys, missed));

	const std::uint64_t before = sys.generation();
	buildWall(cw, {-40000, -40000}, {-36000, -40000}); // far from both routes
	step(world, sys);
	settle(sys);
	ASSERT_NE(sys.generation(), before) << "the wall job is anchored";
	EXPECT_TRUE(stale(world, sys, hit)) << "the restamp read the stale mark as current";
	EXPECT_FALSE(stale(world, sys, missed));
}

// A collider set off its entity's centre and mirrored by a negative scale is meshed on the mirrored side.
TEST_F(NavigationSystemTest, MirroredColliderIsMeshedOnItsMirroredSide) {
	AssetDefinition obstacle;
	obstacle.defName					 = "Test_NavMirroredObstacle";
	obstacle.setCollision(0, {.type = CollisionShapeType::Rect, .offsetMeters = {0.8F, 0.0F}, .halfExtentsMeters = {0.3F, 0.3F}});
	AssetRegistry::Get().registerTestDefinition(obstacle);
	PlacementExecutor					executor(AssetRegistry::Get());
	assets::AsyncChunkPlacementResult	placed{};
	placed.coord = (fromLanding(20.0F, 20.0F)).chunk();
	PlacedEntity mirrored;
	mirrored.defName  = "Test_NavMirroredObstacle";
	mirrored.offset	  = assets::ChunkOffset::of(fromLanding(20.0F, 20.0F));
	mirrored.scale	  = -1.0F;
	placed.spatialIndex.insert(mirrored);
	executor.storeChunkResult(std::move(placed));
	placeNothingElsewhere(executor);

	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	settle(sys);
	EXPECT_FALSE(sys.isValidPosition(fromLanding(19.2F, 20.0F))) << "the mirrored collider is in the mesh";
	EXPECT_TRUE(sys.isValidPosition(fromLanding(20.8F, 20.0F))) << "and not where the unmirrored one would be";
}

// A sapling 0.04 m across, 0.2 m off the straight line, is gone round however narrow: the route
// bends round it, and no leg passes as near it as the straight line does.
TEST_F(NavigationSystemTest, NarrowObstacleIsGoneRound) {
	registerObstacle("Test_NavSapling", 0.02F);
	const glm::vec2 sapling{20.03F, 20.2F};
	WalkRig			rig({20.0F, 20.0F});
	placeObstacles(rig.executor, "Test_NavSapling", {sapling});
	settle(rig.nav);
	ASSERT_FALSE(meshClear(rig.nav, sapling)) << "the sapling is in the mesh";
	const auto route = routeBetween(rig.nav, {2.0F, 20.0F}, {38.0F, 20.0F});
	ASSERT_TRUE(route.has_value());
	EXPECT_GT(route->size(), 2U) << "straight past the sapling";
	for (std::size_t k = 1; k < route->size(); ++k) {
		const glm::vec2 a  = (*route)[k - 1];
		const glm::vec2 ab = (*route)[k] - a;
		const float		t  = std::clamp(glm::dot(sapling - a, ab) / std::max(glm::dot(ab, ab), 1e-9F), 0.0F, 1.0F);
		EXPECT_GT(glm::distance(a + t * ab, sapling), 0.25F) << "leg " << k << " passes through the sapling";
	}
}

// --- Movers hold chunks, each by its own range ---------------------------------------------------

// A mover is Location + AgentRadius, and holds chunks. A Location + Task without
// AgentRadius is no mover and holds nothing.
TEST_F(NavigationSystemTest, OnlyMoversHoldChunks) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	const EntityID plain = world.createEntity();
	ecs::setPosition(world, plain, fromLanding(10.0F, 0.0F));
	world.addComponent<AgentRadius>(plain, AgentRadius{});
	const EntityID farSighted = addColonist(world, {20.0F, 0.0F}, "Lookout");
	Memory		   memory;
	memory.sightRadius = 200.0F;
	world.addComponent<Memory>(farSighted, memory);
	const EntityID notMover = world.createEntity();
	ecs::setPosition(world, notMover, fromLanding(30.0F, 0.0F));
	world.addComponent<Task>(notMover, Task{});
	settle(sys);

	EXPECT_TRUE(world.chunkHolds().holds(plain));
	EXPECT_TRUE(world.chunkHolds().holds(farSighted));
	EXPECT_FALSE(world.chunkHolds().holds(notMover));
	world.removeComponent<AgentRadius>(plain);
	settle(sys);
	EXPECT_FALSE(world.chunkHolds().holds(plain)) << "no longer a mover, it gives its chunks back";
}

// A colonist walking a long route whose goal waits for its ground: only the colonist holds chunks, so the
// chunks under the route's rest and at the goal are not held by those alone.
TEST_F(NavigationSystemTest, RouteRestAndWaitingGoalHoldNoChunk) {
	HeldGround		  ground;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys	   = world.registerSystem<NavigationSystem>();
	sys.setGround(&ground.keeper());
	wireEmptyPlacement(sys);
	const glm::vec2	  at	   = {0.0F, 0.0F};
	const glm::vec2	  goal	   = {5000.0F, 0.0F};
	const EntityID	  colonist = addColonist(world, at, "Walker");
	Task&			  task	   = *world.getComponent<Task>(colonist);
	task.state				   = TaskState::Moving;
	task.navState			   = NavState::AwaitingMesh;
	task.targetPosition		   = kLanding + goal;
	NavPath path;
	path.waypoints = test::pointsFromLanding({at, {2600.0F, 0.0F}, goal});
	path.current   = 1;
	path.valid	   = true;
	world.addComponent<NavPath>(colonist, path);
	settle(sys);
	ground.load();

	EXPECT_TRUE(ground.isThere(at));
	EXPECT_FALSE(ground.isThere({2600.0F, 0.0F})) << "the route's rest held ground";
	EXPECT_FALSE(ground.isThere(goal)) << "the waiting goal held ground";
}

// --- A shore point among obstacles ------------------------------------------------------------------

namespace {
	// Placed obstacles about every 3.5 m (80 per 1,000 m2), each sapling, mature or veteran by
	// the oak's weights, with that class's collision rect.
	void registerAgedObstacle(const std::string& defName) {
		AssetDefinition obstacle;
		obstacle.defName	= defName;
		obstacle.ageClasses = {{.name = "sapling", .weight = 0.15F}, {.name = "mature", .weight = 0.6F}, {.name = "veteran", .weight = 0.25F}};
		const float halfExtents[] = {0.125F, 0.225F, 0.36F};
		for (std::uint8_t a = 0; a < 3; ++a) {
			obstacle.setCollision(a, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {halfExtents[a], halfExtents[a]}});
		}
		AssetRegistry::Get().registerTestDefinition(obstacle);
	}

	void placeAgedObstacles(PlacementExecutor& executor, const std::string& defName,
						const std::vector<std::pair<glm::vec2, std::uint8_t>>& obstacles) {
		std::unordered_map<ChunkCoordinate, assets::AsyncChunkPlacementResult> byChunk;
		for (const auto& [p, ageClass] : obstacles) {
			const ChunkCoordinate coord = (kLanding + p).chunk();
			auto&				  r		= byChunk.try_emplace(coord, assets::AsyncChunkPlacementResult{.coord = coord}).first->second;
			PlacedEntity e;
			e.defName		  = defName;
			e.offset		  = assets::ChunkOffset::of(kLanding + p);
			e.traits.ageClass = ageClass;
			r.spatialIndex.insert(e);
		}
		for (auto& [coord, result] : byChunk) {
			executor.storeChunkResult(std::move(result));
		}
	}
} // namespace

// Two shore points of a pond among placed obstacles at the game's density: A, ringed by six mature ones so close
// no 0.6 m disc gets between them, and B, open. Placed obstacles block, so a route to A has no known
// way, and a route to whichever is nearer on foot goes to B.
TEST_F(NavigationSystemTest, ShorePointRingedByObstaclesHasNoKnownWay) {
	{
		const std::string obstacleDef = "Test_NavShoreObstacle";
		registerAgedObstacle(obstacleDef);

		const glm::vec2 pond   = kPond;
		const float		rim	   = kPondShoreMeters * 1.4143F; // its corners
		const glm::vec2 shoreA = pond + glm::vec2{kPondShoreMeters + 1.0F, 0.0F};
		const glm::vec2 shoreB = pond + glm::vec2{kPondShoreMeters + 0.71F, kPondShoreMeters + 0.71F};
		std::vector<std::pair<glm::vec2, std::uint8_t>> obstacles;
		for (int k = 0; k < 6; ++k) {
			const float angle = 6.2831853F * static_cast<float>(k) / 6.0F;
			obstacles.emplace_back(shoreA + 0.95F * glm::vec2{std::cos(angle), std::sin(angle)}, std::uint8_t{1});
		}
		for (float x = pond.x - 30.0F; x < pond.x + 30.0F; x += 3.54F) {
			for (float y = pond.y - 30.0F; y < pond.y + 30.0F; y += 3.54F) {
				const glm::vec2		p{x + std::fmod(y * 0.37F, 1.4F), y + std::fmod(x * 0.53F, 1.4F)};
				const std::uint32_t h = static_cast<std::uint32_t>(std::abs(p.x * 131.0F + p.y * 7.0F));
				if (glm::distance(p, pond) < rim + 1.5F || glm::distance(p, shoreA) < 2.0F || glm::distance(p, shoreB) < 2.0F) {
					continue;
				}
				obstacles.emplace_back(p, static_cast<std::uint8_t>(h % 100 < 15 ? 0U : h % 100 < 75 ? 1U : 2U));
			}
		}

		WalkRig rig(pond, pondLand());
		placeAgedObstacles(rig.executor, obstacleDef, obstacles);
		settle(rig.nav);
		ASSERT_TRUE(rig.nav.isValidPosition(kLanding + shoreA)) << "the shore point itself is clear ground";
		ASSERT_FALSE(meshClear(rig.nav, obstacles.front().first)) << "the ring is in the mesh";

		const glm::vec2 start{pond.x + 25.0F, pond.y - 4.0F};
		const auto		answer = [&](std::span<const glm::vec2> goals) {
			 const nav::RouteTicket ticket = test::requestRouteMeters(rig.nav, start, goals, kAgentRadius);
			 for (int k = 0; k < 60; ++k) {
				 if (std::optional<NavigationSystem::RouteAnswer> a = rig.nav.takeRouteAnswer(ticket)) {
					 return a;
				 }
				 rig.nav.update(0.016F);
				 rig.nav.endTick();
			 }
			 return std::optional<NavigationSystem::RouteAnswer>{};
		};
		const std::optional<NavigationSystem::RouteAnswer> toA = answer(std::array{shoreA});
		ASSERT_TRUE(toA.has_value());
		EXPECT_EQ(toA->outcome, nav::RouteOutcome::NoKnownWay) << "a route got inside A's ring";
		const std::optional<NavigationSystem::RouteAnswer> toEither = answer(std::array{shoreA, shoreB});
		ASSERT_TRUE(toEither.has_value());
		ASSERT_EQ(toEither->outcome, nav::RouteOutcome::Routed);
		EXPECT_EQ(toEither->goalIndex, 1) << "routed to A";
	}
}

// --- Routes by ticket (requestRoute, takeRouteAnswer, cancelRoute) -------------------------------

namespace {

	using geometry::globe::SearchArgs;
	using geometry::globe::SearchState;
	using RouteAnswer = NavigationSystem::RouteAnswer;

	constexpr float kTick = 0.016F;

	// A field of obstacles 112 m square, an obstacle every 1.6 m, so a long search takes several slices.
	constexpr float		  kFieldLo		 = 8.0F;
	constexpr float		  kFieldPitch	 = 1.6F;
	constexpr int		  kFieldCount	 = 70;
	constexpr float		  kFieldObstacleHalf = 0.25F;
	constexpr const char* kFieldObstacle	 = "Test_NavRouteFieldObstacle";

	// Between four obstacles, at least 1.1 m from each.
	glm::vec2 gapPoint(int i, int j) {
		return {kFieldLo + kFieldPitch * static_cast<float>(i), kFieldLo + kFieldPitch * static_cast<float>(j)};
	}
	glm::vec2 fieldObstacle(int i, int j) {
		return gapPoint(i, j) + glm::vec2{0.5F * kFieldPitch};
	}

	// A built wall across the field along y = 64 m, from x = 20.8 m to 112 m: points either side
	// of its middle are 3.2 m apart in a line and over 80 m apart on foot.
	const glm::vec2 kBarWest{20.8F, 64.0F};
	const glm::vec2 kBarEast{112.0F, 64.0F};
	const glm::vec2 kBarStart = gapPoint(35, 34);
	const glm::vec2 kBarGoal  = gapPoint(35, 36);
	// A 4 x 3 m room of built walls in the field's south-east, no opening; obstacles kept clear of it.
	const glm::vec2				 kRoomLo{96.0F, 96.0F};
	const glm::vec2				 kRoomHi{100.0F, 99.0F};
	const std::vector<glm::vec2> kInRoom{{97.0F, 97.5F}, {99.0F, 97.5F}};
	// Ground no field mover meshes: chunk (1, 0).
	const glm::vec2 kFarGround{700.0F, 64.0F};
	// Placed obstacles no field mover has meshed, and a still lookout beside them (lateLookout, sight 0)
	// whose limit holds them only once his sight grows to kLateSight. That is short of urgent: what he
	// then sees stays inside his first limit, so the wider limit is one a search's hold keeps waiting.
	const glm::vec2 kLateObstacles{300.0F, 300.0F};
	constexpr float kLateSight = kSightBufferMeters - kRetakeStepMeters - 1.0F;
	const glm::vec2 kFarMover  = kLateObstacles + glm::vec2{kSightBufferMeters + kLateSight - 1.0F, 0.0F};

	struct RouteField {
		PlacementExecutor					executor{AssetRegistry::Get()};
		ConstructionWorld					cw;
		World								world;
		TimeSystem&							clock;
		NavigationSystem&					sys;
		SegmentId							roomNorth = 0;

		RouteField()
			: clock(world.registerSystem<TimeSystem>(testPlanetClock()))
			, sys(world.registerSystem<NavigationSystem>()) {
			registerObstacle(kFieldObstacle, kFieldObstacleHalf);
			std::vector<glm::vec2> obstacles;
			for (int j = 0; j < kFieldCount; ++j) {
				for (int i = 0; i < kFieldCount; ++i) {
					const glm::vec2 p = fieldObstacle(i, j);
					if (p.x > kRoomLo.x - 1.2F && p.x < kRoomHi.x + 1.2F && p.y > kRoomLo.y - 1.2F && p.y < kRoomHi.y + 1.2F) {
						continue;
					}
					obstacles.push_back(p);
				}
			}
			for (int k = 0; k < 5; ++k) {
				obstacles.push_back(kLateObstacles + glm::vec2{2.0F * static_cast<float>(k), 0.0F});
			}
			placeObstacles(executor, kFieldObstacle, obstacles);
			buildWall(cw, mm(kBarWest), mm(kBarEast));
			roomNorth = buildWall(cw, mm(kRoomLo), mm({kRoomHi.x, kRoomLo.y}));
			buildWall(cw, mm({kRoomHi.x, kRoomLo.y}), mm(kRoomHi));
			buildWall(cw, mm(kRoomHi), mm({kRoomLo.x, kRoomHi.y}));
			buildWall(cw, mm({kRoomLo.x, kRoomHi.y}), mm(kRoomLo));
			sys.setGround(openLand());
			sys.setPlacementData(&executor);
			sys.setConstructionWorld(&cw);
			meshAround(world, {64.0F, 64.0F}, 64.0F);
			sys.finishPendingBuilds();
		}

		void tick() { world.update(kTick); }

		void fell(glm::vec2 obstacle) { ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(obstacle.x, obstacle.y)).chunk(), kLanding + obstacle, kFieldObstacle)); }

		// Ticks until the answer is takeable, counting them.
		std::optional<RouteAnswer> await(nav::RouteTicket ticket, int& ticks, int limit = 60) {
			for (int i = 0; i < limit; ++i) {
				tick();
				++ticks;
				if (std::optional<RouteAnswer> answer = sys.takeRouteAnswer(ticket)) {
					return answer;
				}
			}
			return std::nullopt;
		}
	};

	// The still lookout at kFarMover, his ground meshed: it stops short of kLateObstacles.
	EntityID lateLookout(RouteField& field) {
		const EntityID lookout = meshDisc(field.world, kFarMover, kSightBufferMeters);
		field.sys.finishPendingBuilds();
		EXPECT_TRUE(field.sys.inSimArea(kLanding + kFarMover));
		EXPECT_FALSE(field.sys.inSimArea(kLanding + kLateObstacles));
		return lookout;
	}

	// The search the route queue runs for a request, run alone to its end on the mesh as it is now.
	SearchState searchAlone(const NavigationSystem& sys, glm::vec2 start, const std::vector<glm::vec2>& goals) {
		SearchArgs args{.start = (kLanding + start).place(), .agentRadiusMm = 300, .belief = geometry::nav::copyBelief({})};
		for (const glm::vec2 g : goals) {
			args.goals.push_back((kLanding + g).place());
		}
		SearchState search(std::move(args));
		search.step(sys.navMesh().view(), geometry::nav::kRunToEnd);
		return search;
	}

	std::vector<Place> pointsOf(const RouteAnswer& answer) {
		std::vector<Place> out;
		for (const world::WorldPoint point : answer.waypoints) {
			out.push_back(point.place());
		}
		return out;
	}
	// What one answer said, without the epochs (process-wide counters, so two runs never share them).
	struct TakenAnswer {
		int					 tick	= 0;
		nav::RouteTicket	 ticket = 0;
		nav::RouteOutcome	 outcome{};
		std::int32_t		 goalIndex	= -1;
		std::vector<Place>	 points;
		std::uint32_t		 restarts	= 0;
		std::int64_t		 expansions = 0;
		bool				 operator==(const TakenAnswer&) const = default;
	};

	TakenAnswer taken(int tick, nav::RouteTicket ticket, const RouteAnswer& a) {
		return {tick, ticket, a.outcome, a.goalIndex, pointsOf(a), a.restarts, a.expansions};
	}

} // namespace

// A route by ticket is the walk a direct search of the mesh finds: through a door, from the start to
// the goal, the same length.
TEST_F(NavigationSystemTest, RouteByTicketIsTheDirectSearch) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);

	const geometry::globe::PathResult walked =
		geometry::globe::pathThrough(sys.navMesh().view(), (kLanding + kOutside).place(), (kLanding + kInside).place(), 300, {});
	ASSERT_TRUE(walked.reachable);
	const nav::RouteTicket	   ticket = test::requestRouteMeters(sys, kOutside, std::array{kInside}, kAgentRadius);
	std::optional<RouteAnswer> answer;
	for (int i = 0; i < 4 && !answer.has_value(); ++i) {
		world.update(kTick);
		answer = sys.takeRouteAnswer(ticket);
	}
	ASSERT_TRUE(answer.has_value());
	ASSERT_EQ(answer->outcome, nav::RouteOutcome::Routed);
	EXPECT_EQ(answer->goalIndex, 0);
	EXPECT_EQ(answer->waypoints.front(), kLanding + kOutside);
	EXPECT_EQ(answer->waypoints.back(), kLanding + kInside);
	EXPECT_NEAR(answer->lengthMeters, static_cast<float>(walked.cost / 1000.0), 0.01F);
	EXPECT_NEAR(answer->lengthMeters, lengthOf(test::metersFromLanding(answer->waypoints)), 0.002F);
	EXPECT_EQ(answer->restarts, 0U);
}

// A short search requested between ticks is takeable after the second update, not before.
TEST_F(NavigationSystemTest, ShortRouteIsTakeableTwoTicksAfterTheRequest) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	settle(sys);

	const nav::RouteTicket ticket = test::requestRouteMeters(sys, {10.0F, 10.0F}, std::array{glm::vec2{40.0F, 25.0F}}, kAgentRadius);
	EXPECT_FALSE(sys.takeRouteAnswer(ticket).has_value()) << "nothing before the first slice";
	world.update(kTick);
	EXPECT_FALSE(sys.takeRouteAnswer(ticket).has_value()) << "searched in this tick's slice, delivered at the next update";
	world.update(kTick);
	const std::optional<RouteAnswer> answer = sys.takeRouteAnswer(ticket);
	ASSERT_TRUE(answer.has_value());
	EXPECT_EQ(answer->outcome, nav::RouteOutcome::Routed);
	EXPECT_FALSE(sys.takeRouteAnswer(ticket).has_value()) << "taken once";
	EXPECT_EQ(sys.routeStats().slices, 1U);
	EXPECT_EQ(sys.routeStats().answered, 1U);
}

// A placed obstacle blocks a route: it goes round, never through it. The funnel turns a corner on
// points a radius off it, so a leg between two of them may pass a little under a radius from the
// corner (at most by a radius times 1 - cos 45 degrees).
TEST_F(NavigationSystemTest, RouteByTicketGoesRoundAPlacedObstacle) {
	registerObstacle("Test_NavRouteRoundObstacle", 1.0F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						obstacleAt{20.0F, 20.0F};
	placeObstacles(executor, "Test_NavRouteRoundObstacle", {obstacleAt});
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	settle(sys);
	ASSERT_FALSE(meshClear(sys, obstacleAt));

	const glm::vec2		   from{15.0F, 20.0F};
	const glm::vec2		   to{25.0F, 20.0F};
	const nav::RouteTicket ticket = test::requestRouteMeters(sys, from, std::array{to}, kAgentRadius);
	world.update(kTick);
	world.update(kTick);
	const std::optional<RouteAnswer> answer = sys.takeRouteAnswer(ticket);
	ASSERT_TRUE(answer.has_value());
	ASSERT_EQ(answer->outcome, nav::RouteOutcome::Routed);
	EXPECT_GT(answer->lengthMeters, 10.05F) << "bent round the obstacle";
	for (std::size_t i = 1; i < answer->waypoints.size(); ++i) {
		for (int k = 0; k <= 100; ++k) {
			const glm::vec2 p	  = glm::mix(world::offset(kLanding, answer->waypoints[i - 1]), world::offset(kLanding, answer->waypoints[i]), static_cast<float>(k) / 100.0F);
			const glm::vec2 apart = glm::max(glm::abs(p - obstacleAt) - glm::vec2{1.0F}, glm::vec2{0.0F});
			EXPECT_GE(glm::length(apart), kAgentRadius * 0.7F) << "the disc enters the obstacle at (" << p.x << ", " << p.y << ")";
		}
	}
}

// Of several goals the answer is the nearest on foot: one 1.5 m away in a line but round a room's
// walls to its door loses to one 4.5 m away in the open.
TEST_F(NavigationSystemTest, NearestOfRouteIsTheNearestOnFoot) {
	ConstructionWorld cw;
	buildRoom(cw, /*withOpening=*/true, /*pathableOpening=*/true);
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setConstructionWorld(&cw);
	settle(sys);

	const glm::vec2				 from{2.0F, 4.0F};
	const std::vector<glm::vec2> goals{{2.0F, 2.5F}, {6.5F, 4.0F}};
	const nav::RouteTicket		 ticket = test::requestRouteMeters(sys, from, goals, kAgentRadius);
	world.update(kTick);
	world.update(kTick);
	const std::optional<RouteAnswer> answer = sys.takeRouteAnswer(ticket);
	ASSERT_TRUE(answer.has_value());
	ASSERT_EQ(answer->outcome, nav::RouteOutcome::Routed);
	EXPECT_EQ(answer->goalIndex, 1);
	EXPECT_EQ(answer->waypoints.back(), kLanding + goals[1]);
}

// A search longer than a slice carries on over ticks and answers what it would run alone.
TEST_F(NavigationSystemTest, LongRouteSpansTicksAndAnswers) {
	RouteField						 field;
	const nav::RouteTicket			 ticket = test::requestRouteMeters(field.sys, kBarStart, std::array{kBarGoal}, kAgentRadius);
	int								 ticks	= 0;
	const std::optional<RouteAnswer> answer = field.await(ticket, ticks);
	ASSERT_TRUE(answer.has_value());
	ASSERT_EQ(answer->outcome, nav::RouteOutcome::Routed);
	EXPECT_GT(answer->expansions, static_cast<std::int64_t>(nav::kRouteWorkPerSlice));
	EXPECT_GT(ticks, 2) << "more than one slice";
	EXPECT_GT(answer->lengthMeters, 80.0F) << "round the bar";
	EXPECT_EQ(answer->restarts, 0U);
	const SearchState alone = searchAlone(field.sys, kBarStart, {kBarGoal});
	EXPECT_EQ(pointsOf(*answer), alone.result().points);
	EXPECT_EQ(answer->expansions, alone.expansions());
}

// While a search spans ticks, only limits that are not urgent wait: a still mover whose sight grows
// short of urgent takes a limit that waits, while a mover's first limit, a felled obstacle, and a
// wall go in at the normal rate. Once it has answered, what waited goes in, all
// of it.
TEST_F(NavigationSystemTest, WhileARouteSpansTicksOnlyLimitsInsideServedGroundWait) {
	RouteField		  field;
	NavigationSystem& sys	   = field.sys;
	const EntityID	  lookout  = lateLookout(field);
	const nav::RouteTicket ticket = test::requestRouteMeters(sys, kBarStart, std::array{kBarGoal}, kAgentRadius);
	field.tick();
	ASSERT_EQ(sys.routeStats().ticksHeld, 0U) << "nothing has run across a tick yet";

	meshAround(field.world, kFarGround, 10.0F);
	field.world.getComponent<Memory>(lookout)->sightRadius = kLateSight;
	const glm::vec2 felled = fieldObstacle(30, 30);
	ASSERT_FALSE(meshClear(sys, felled));
	field.fell(felled);
	const glm::vec2 wallMid{132.0F, 60.0F};
	buildWall(field.cw, mm({130.0F, 60.0F}), mm({134.0F, 60.0F}));
	field.tick();
	ASSERT_EQ(sys.routeStats().ticksHeld, 1U) << "the search ran in the last slice and goes on";
	EXPECT_TRUE(meshClear(sys, felled)) << "the felled obstacle is out at once";
	EXPECT_TRUE(wallAt(sys, wallMid)) << "the wall is in at once";
	EXPECT_TRUE(sys.inSimArea(kLanding + kFarGround)) << "a mover's first limit goes in";
	EXPECT_FALSE(sys.inSimArea(kLanding + kLateObstacles)) << "the still lookout's wider limit waits";

	std::optional<RouteAnswer> answer;
	for (int ticks = 0; ticks < 60 && !answer.has_value(); ++ticks) {
		field.tick();
		answer = sys.takeRouteAnswer(ticket);
		if (!answer.has_value()) {
			EXPECT_FALSE(sys.inSimArea(kLanding + kLateObstacles)) << "tick " << ticks;
		}
	}
	ASSERT_TRUE(answer.has_value());
	EXPECT_EQ(answer->outcome, nav::RouteOutcome::Routed);
	for (int i = 0; i < 60 && sys.isBuilding(); ++i) {
		field.tick();
	}
	EXPECT_FALSE(sys.isBuilding()) << "the held limit went in";
	for (int k = 0; k < 5; ++k) {
		EXPECT_TRUE(obstacleMeshed(sys, kLateObstacles + glm::vec2{2.0F * static_cast<float>(k), 0.0F})) << "held obstacle " << k;
	}
}

// Each search holds the limits of movers inside their served ground for RouteQueue::kMostHeldTicks of its
// life, from the first tick it is still running after a slice, and a restart does not count again.
// Long searches asked back to back over several ticks hold until the last one's window closes and not
// a tick longer, though every one of them still runs; then the held limit goes in.
TEST_F(NavigationSystemTest, EachSearchHoldsLimitsForItsOwnWindowOnly) {
	RouteField		  field;
	NavigationSystem& sys	  = field.sys;
	const EntityID	  lookout = lateLookout(field);
	// Floods of the field (the sealed room: no known way), eight before each of the first updates.
	// Eight first turns fit in a slice, so those asked before update u are running after its slice
	// and open their windows at update u + 1.
	constexpr int				  kBatches	= 8;
	constexpr int				  kPerBatch = 8;
	constexpr int				  kLastHeld = kBatches + 1 + static_cast<int>(nav::globe::RouteQueue::kMostHeldTicks) - 1;
	std::vector<nav::RouteTicket> floods;
	for (int update = 1; update <= kLastHeld + 1; ++update) {
		for (int k = 0; update <= kBatches && k < kPerBatch; ++k) {
			floods.push_back(test::requestRouteMeters(sys, gapPoint(2, 2), kInRoom, kAgentRadius));
		}
		if (update == 3) {
			field.world.getComponent<Memory>(lookout)->sightRadius = kLateSight;
		}
		if (update == 20) {
			field.fell(fieldObstacle(2, 2)); // beside every flood's start: each restarts
		}
		field.tick();
		if (update >= 3 && update <= kLastHeld) {
			ASSERT_FALSE(sys.inSimArea(kLanding + kLateObstacles)) << "update " << update;
		}
	}
	EXPECT_EQ(sys.routeStats().ticksHeld, static_cast<std::uint64_t>(kLastHeld - 1));
	EXPECT_EQ(sys.routeStats().longestHold, static_cast<std::uint32_t>(kLastHeld - 1));

	for (int i = 0; i < 60 && sys.isBuilding(); ++i) {
		field.tick();
	}
	EXPECT_FALSE(sys.isBuilding()) << "the held limit went in";
	for (int k = 0; k < 5; ++k) {
		EXPECT_TRUE(obstacleMeshed(sys, kLateObstacles + glm::vec2{2.0F * static_cast<float>(k), 0.0F})) << "held obstacle " << k;
	}
	EXPECT_EQ(sys.routeStats().ticksHeld, static_cast<std::uint64_t>(kLastHeld - 1)) << "past their windows, running searches hold nothing";
	for (const nav::RouteTicket t : floods) {
		ASSERT_TRUE(sys.routeTicketLive(t));
		ASSERT_FALSE(sys.takeRouteAnswer(t).has_value()) << "every flood still runs";
	}

	// Every one of them ends, however many ticks their shared work takes.
	std::size_t answered = 0;
	for (int ticks = 0; answered < floods.size(); ++ticks) {
		ASSERT_LT(ticks, 5000) << answered << " of the floods ended";
		field.tick();
		for (const nav::RouteTicket t : floods) {
			if (const std::optional<RouteAnswer> answer = sys.takeRouteAnswer(t)) {
				++answered;
				EXPECT_EQ(answer->outcome, nav::RouteOutcome::NoKnownWay);
				EXPECT_GE(answer->restarts, 1U) << "the felled obstacle restarted it";
			}
		}
	}
	EXPECT_EQ(sys.routeStats().ticksHeld, static_cast<std::uint64_t>(kLastHeld - 1));
}

// A mover walking out of meshed ground at the fastest game speed while searches hold every limit
// that is not urgent: each tick what he sees is meshed, because his limit goes in the tick it turns
// urgent, through the hold.
TEST_F(NavigationSystemTest, UrgentLimitLandsThroughAHold) {
	RouteField		  field;
	NavigationSystem& sys = field.sys;
	TimeSystem&		  time = field.world.registerSystem<TimeSystem>(testPlanetClock());
	time.setSpeed(GameSpeed::VeryFast);
	const float		stride = MovementTarget{}.speed * time.speedScale() * kTick;
	const glm::vec2 from{64.0F, 130.0F}; // beside the field, his limit reaching past its meshed ground
	const EntityID	walker = field.world.createEntity();
	ecs::setPosition(field.world, walker, kLanding + from);
	field.world.addComponent<AgentRadius>(walker, AgentRadius{});
	sys.finishPendingBuilds();
	ASSERT_TRUE(sightMeshed(sys, from, kDefaultSightRadius));

	const auto flood = [&] {
		for (int k = 0; k < 8; ++k) {
			static_cast<void>(test::requestRouteMeters(sys, gapPoint(2, 2), kInRoom, kAgentRadius));
		}
	};
	flood();
	field.tick();
	field.tick();
	ASSERT_GT(sys.routeStats().ticksHeld, 0U);

	const Location& position = *field.world.getComponent<Location>(walker);
	for (int tick = 0; world::offset(kLanding, position.point).y < from.y + 4.0F * kSightBufferMeters; ++tick) {
		if (tick % 30 == 0) {
			flood();
		}
		const std::uint64_t held = sys.routeStats().ticksHeld;
		ecs::setPosition(field.world, walker, kLanding + (world::offset(kLanding, position.point) + glm::vec2{0.0F, stride}));
		field.tick();
		ASSERT_EQ(sys.routeStats().ticksHeld, held + 1) << "tick " << tick << ": nothing held";
		ASSERT_TRUE(sightMeshed(sys, world::offset(kLanding, position.point), kDefaultSightRadius)) << "tick " << tick;
	}
}

// A patch that changes a triangle a running search has read restarts it, and the answer is the
// one for the mesh as it now stands.
TEST_F(NavigationSystemTest, PatchUnderARunningRouteRestartsIt) {
	RouteField			   field;
	NavigationSystem&	   sys	  = field.sys;
	const nav::RouteTicket ticket = test::requestRouteMeters(sys, kBarStart, std::array{kBarGoal}, kAgentRadius);
	field.tick();
	field.fell(fieldObstacle(34, 33));
	field.fell(fieldObstacle(35, 33));
	int								 ticks	= 1;
	const std::optional<RouteAnswer> answer = field.await(ticket, ticks);
	ASSERT_TRUE(answer.has_value());
	ASSERT_EQ(answer->outcome, nav::RouteOutcome::Routed);
	EXPECT_GE(answer->restarts, 1U);
	EXPECT_EQ(sys.routeStats().restarts, answer->restarts);
	const SearchState alone = searchAlone(sys, kBarStart, {kBarGoal});
	EXPECT_EQ(pointsOf(*answer), alone.result().points);
	EXPECT_EQ(answer->expansions, alone.expansions());
}

// A door that opens the sealed room while a search for the room runs is seen by it: the room is
// routed to, through the door.
TEST_F(NavigationSystemTest, DoorAddedWhileARouteRunsIsSeen) {
	RouteField			   field;
	NavigationSystem&	   sys	  = field.sys;
	const nav::RouteTicket ticket = test::requestRouteMeters(sys, gapPoint(2, 2), kInRoom, kAgentRadius);
	field.tick();
	const OpeningId door = field.cw.addOpening(field.roomNorth, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_TRUE(field.cw.setOpeningState(door, FoundationState::Built));
	int								 ticks	= 1;
	const std::optional<RouteAnswer> answer = field.await(ticket, ticks);
	ASSERT_TRUE(answer.has_value());
	ASSERT_EQ(answer->outcome, nav::RouteOutcome::Routed) << "the door is in the answer";
	EXPECT_GE(answer->restarts, 1U);
	const glm::vec2 end = world::offset(kLanding, answer->waypoints.back());
	EXPECT_TRUE(end.x > kRoomLo.x && end.x < kRoomHi.x && end.y > kRoomLo.y && end.y < kRoomHi.y);

	// Locked or unlocked while a search runs, the door is not in it as it is now: that search never answers, and one asked
	// for after it does, a "no known way" holding until the door is unlocked.
	field.tick();
	for (const DoorSetting setting : {DoorSetting::LockedClosed, DoorSetting::Ordinary, DoorSetting::LockedClosed}) {
		SCOPED_TRACE(static_cast<int>(setting));
		const bool			   isLocked = setting == DoorSetting::LockedClosed;
		const std::uint64_t	   connectivity = sys.connectivityEpoch();
		const nav::RouteTicket overtaken = test::requestRouteMeters(sys, gapPoint(2, 2), kInRoom, kAgentRadius);
		field.tick();
		ASSERT_TRUE(sys.routeTicketLive(overtaken));
		ASSERT_TRUE(field.cw.setDoorSetting(door, setting));
		field.tick();
		EXPECT_FALSE(sys.routeTicketLive(overtaken));
		EXPECT_EQ(sys.connectivityEpoch() == connectivity, isLocked);
		const nav::RouteTicket			 next = test::requestRouteMeters(sys, gapPoint(2, 2), kInRoom, kAgentRadius);
		const std::optional<RouteAnswer> now = field.await(next, ticks);
		ASSERT_TRUE(now.has_value());
		EXPECT_EQ(now->outcome, isLocked ? nav::RouteOutcome::NoKnownWay : nav::RouteOutcome::Routed);
		EXPECT_EQ(now->labelEpoch, sys.connectivityEpoch());
	}
}

// The same room with no door: the search explores all the start can reach and answers no known way.
TEST_F(NavigationSystemTest, SealedRoomRouteExploresAndAnswersNoKnownWay) {
	RouteField						 field;
	const nav::RouteTicket			 ticket = test::requestRouteMeters(field.sys, gapPoint(2, 2), kInRoom, kAgentRadius);
	int								 ticks	= 0;
	const std::optional<RouteAnswer> answer = field.await(ticket, ticks);
	ASSERT_TRUE(answer.has_value());
	EXPECT_EQ(answer->outcome, nav::RouteOutcome::NoKnownWay);
	EXPECT_GT(answer->expansions, static_cast<std::int64_t>(nav::kRouteWorkPerSlice));
	EXPECT_EQ(answer->goalIndex, -1);
	EXPECT_TRUE(answer->waypoints.empty());
}

// A cancelled request is never answered, before or during its search, and its search stops.
TEST_F(NavigationSystemTest, CancelledRouteIsNeverAnswered) {
	RouteField		  field;
	NavigationSystem& sys = field.sys;

	const nav::RouteTicket before = test::requestRouteMeters(sys, kBarStart, std::array{kBarGoal}, kAgentRadius);
	sys.cancelRoute(before);
	const nav::RouteTicket during = test::requestRouteMeters(sys, kBarStart, std::array{kBarGoal}, kAgentRadius);
	field.tick();
	sys.cancelRoute(during);
	const std::uint64_t slices = sys.routeStats().slices;
	for (int i = 0; i < 10; ++i) {
		field.tick();
		EXPECT_FALSE(sys.takeRouteAnswer(before).has_value());
		EXPECT_FALSE(sys.takeRouteAnswer(during).has_value());
	}
	EXPECT_EQ(sys.routeStats().slices, slices + 1) << "no slice after the one the cancel found running";

	const nav::RouteTicket atOnce = test::requestRouteMeters(sys, kUnmeshed, std::array{kBarGoal}, kAgentRadius);
	sys.cancelRoute(atOnce);
	EXPECT_FALSE(sys.takeRouteAnswer(atOnce).has_value());
	EXPECT_EQ(sys.routeStats().answered, 0U);
}

// The outstanding count is the tickets requested and not yet taken or cancelled, at once or searched.
TEST_F(NavigationSystemTest, OutstandingTicketsAreCounted) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	settle(sys);
	const nav::RouteTicket atOnce	= test::requestRouteMeters(sys, kUnmeshed, std::array{kOutside}, kAgentRadius);
	const nav::RouteTicket searched = test::requestRouteMeters(sys, kOutside, std::array{glm::vec2{30.0F, 20.0F}}, kAgentRadius);
	const nav::RouteTicket dropped	= test::requestRouteMeters(sys, kOutside, std::array{glm::vec2{-30.0F, 20.0F}}, kAgentRadius);
	EXPECT_EQ(sys.routeStats().outstanding, 3U);
	ASSERT_TRUE(sys.takeRouteAnswer(atOnce).has_value());
	EXPECT_EQ(sys.routeStats().outstanding, 2U);
	sys.cancelRoute(dropped);
	EXPECT_EQ(sys.routeStats().outstanding, 1U);
	std::optional<RouteAnswer> answer;
	for (int i = 0; i < 10 && !answer.has_value(); ++i) {
		sys.update(kTick);
		sys.endTick();
		EXPECT_EQ(sys.routeStats().outstanding, 1U) << "an answer waiting to be taken is still out";
		answer = sys.takeRouteAnswer(searched);
	}
	ASSERT_TRUE(answer.has_value());
	EXPECT_EQ(sys.routeStats().outstanding, 0U);
}

// An answer nobody takes (its asker is gone) is dropped kUntakenAnswerTicks updates after it became
// takeable, not one sooner: answered at once or searched, nothing of it stays.
TEST_F(NavigationSystemTest, AnswerNotTakenWithinItsTicksIsDropped) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	settle(sys);
	const nav::RouteTicket atOnce	= test::requestRouteMeters(sys, kUnmeshed, std::array{kOutside}, kAgentRadius);
	const nav::RouteTicket searched = test::requestRouteMeters(sys, kOutside, std::array{glm::vec2{30.0F, 20.0F}}, kAgentRadius);
	const auto			   tick		= [&] {
		  sys.update(kTick);
		  sys.endTick();
	};
	for (std::uint64_t i = 1; i < NavigationSystem::kUntakenAnswerTicks; ++i) {
		tick();
	}
	EXPECT_EQ(sys.routeStats().outstanding, 2U) << "dropped before its ticks were up";
	EXPECT_EQ(sys.routeStats().dropped, 0U);
	EXPECT_TRUE(sys.routeTicketLive(atOnce));
	tick();
	EXPECT_EQ(sys.routeStats().outstanding, 1U) << "the answer given at once was kept past its ticks";
	EXPECT_EQ(sys.routeStats().dropped, 1U);
	EXPECT_FALSE(sys.routeTicketLive(atOnce)) << "dropped";
	EXPECT_TRUE(sys.routeTicketLive(searched));
	EXPECT_FALSE(sys.takeRouteAnswer(atOnce).has_value());
	for (int i = 0; i < 4; ++i) {
		tick();
	}
	EXPECT_EQ(sys.routeStats().outstanding, 0U) << "the searched answer was kept past its ticks";
	EXPECT_EQ(sys.routeStats().dropped, 2U);
	EXPECT_FALSE(sys.routeTicketLive(searched)) << "dropped";
	EXPECT_FALSE(sys.takeRouteAnswer(searched).has_value());
	EXPECT_EQ(sys.routeStats().answered, 0U);
}

// A start on no meshed ground and in no limit on its way is no known way, at once, with no search:
// nothing says ground is coming there, so nothing waits for it.
TEST_F(NavigationSystemTest, RouteFromGroundNotComingIsNoKnownWay) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	settle(sys);
	const nav::RouteTicket			 ticket = test::requestRouteMeters(sys, kUnmeshed, std::array{glm::vec2{10.0F, 10.0F}}, kAgentRadius);
	const std::optional<RouteAnswer> answer = sys.takeRouteAnswer(ticket);
	ASSERT_TRUE(answer.has_value()) << "answered at once";
	EXPECT_EQ(answer->outcome, nav::RouteOutcome::NoKnownWay);
	EXPECT_EQ(answer->expansions, 0);
	EXPECT_EQ(answer->patchEpoch, sys.navMesh().epoch());
}

namespace {
	// The outcome of a route asked between ticks, answered at once.
	nav::RouteOutcome outcomeAtOnce(NavigationSystem& sys, glm::vec2 from, glm::vec2 to) {
		const nav::RouteTicket			 ticket = test::requestRouteMeters(sys, from, std::array{to}, kAgentRadius);
		const std::optional<RouteAnswer> answer = sys.takeRouteAnswer(ticket);
		EXPECT_TRUE(answer.has_value()) << "not answered at once";
		return answer.has_value() ? answer->outcome : nav::RouteOutcome::Routed;
	}
} // namespace

// A start or goal off meshed ground inside a limit on its way in (gathered this tick, or queued behind
// the per-tick budget) waits for it (AwaitingMesh); one in no limit is no known way. Once the limits
// land, the same goals route.
TEST_F(NavigationSystemTest, GoalInQueuedLimitAwaitsMesh) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	const glm::vec2 home{0.0F, 0.0F};
	meshDisc(world, home, kColonistRange);
	settle(sys);

	const glm::vec2 east{kColonistRange, 0.0F};
	const glm::vec2 south{0.0F, kColonistRange};
	meshDisc(world, east, kColonistRange);
	meshDisc(world, south, kColonistRange);
	const glm::vec2 eastGoal  = east + glm::vec2{kColonistRange * 0.75F, 0.0F};
	const glm::vec2 southGoal = south + glm::vec2{0.0F, kColonistRange * 0.75F};
	const glm::vec2 nowhere{-2.0F * kColonistRange, -2.0F * kColonistRange};
	for (const glm::vec2 p : {eastGoal, southGoal, nowhere}) {
		ASSERT_FALSE(sys.inSimArea(kLanding + p)) << p.x << ", " << p.y;
	}

	sys.update(0.016F);
	EXPECT_EQ(outcomeAtOnce(sys, home, eastGoal), nav::RouteOutcome::AwaitingMesh);
	EXPECT_EQ(outcomeAtOnce(sys, home, southGoal), nav::RouteOutcome::AwaitingMesh);
	EXPECT_EQ(outcomeAtOnce(sys, eastGoal, home), nav::RouteOutcome::AwaitingMesh) << "a start in ground on its way";
	EXPECT_EQ(outcomeAtOnce(sys, home, nowhere), nav::RouteOutcome::NoKnownWay) << "a goal in no limit";
	EXPECT_EQ(outcomeAtOnce(sys, nowhere, home), nav::RouteOutcome::NoKnownWay) << "a start in no limit";
	sys.endTick();

	settle(sys);
	EXPECT_TRUE(routeBetween(sys, home, eastGoal).has_value());
	EXPECT_TRUE(routeBetween(sys, home, southGoal).has_value());
	EXPECT_EQ(outcomeAtOnce(sys, home, nowhere), nav::RouteOutcome::NoKnownWay);
}

// A goal waiting in a queued limit whose mover walks off before it goes in: the limit can never go in
// and is dropped, and awaitedGroundEpoch moves with no ground landing, so the waiter asks again and
// reads no known way. Nothing waits for ground that is not coming.
TEST_F(NavigationSystemTest, DroppedLimitReleasesItsWaiters) {
	const glm::vec2						home{0.0F, 0.0F};
	const glm::vec2						away{600.0F, 0.0F};
	const glm::vec2						awayAgain{-600.0F, 0.0F};
	PlacementExecutor					executor(AssetRegistry::Get());
	placeNothingElsewhere(executor);
	// The walker's limits wait for their chunks' placement.
	executor.unloadChunk((kLanding + glm::vec2(away.x, away.y)).chunk());
	executor.unloadChunk((kLanding + glm::vec2(awayAgain.x, awayAgain.y)).chunk());

	HeldGround		  ground;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(&ground.keeper());
	sys.setPlacementData(&executor);
	meshDisc(world, home, kColonistRange);
	step(world, sys);
	ground.load();
	settle(sys);

	const EntityID	walker = meshDisc(world, away, kColonistRange);
	const glm::vec2 goal   = away + glm::vec2{kColonistRange * 0.5F, 0.0F};
	step(world, sys);
	ground.load();
	step(world, sys);
	const std::uint64_t generation = sys.generation();
	const std::uint64_t epoch	   = sys.awaitedGroundEpoch();
	ASSERT_EQ(outcomeAtOnce(sys, home, goal), nav::RouteOutcome::AwaitingMesh) << "the walker's limit is still queued";

	ecs::setPosition(world, walker, kLanding + awayAgain);
	step(world, sys);
	ground.load();
	sys.update(0.016F);
	EXPECT_EQ(sys.generation(), generation) << "no ground went in";
	EXPECT_NE(sys.awaitedGroundEpoch(), epoch) << "the dropped limit released nobody";
	EXPECT_EQ(outcomeAtOnce(sys, home, goal), nav::RouteOutcome::NoKnownWay);
	sys.endTick();
}

// A goal in a pocket of meshed ground sealed by placed obstacles, or off meshed ground, is no known
// way at once: no search, no slice.
TEST_F(NavigationSystemTest, RouteToAnotherComponentIsNoKnownWayAtOnce) {
	registerObstacle("Test_NavPocketObstacle", 0.6F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						pocket{200.0F, 20.0F};
	std::vector<glm::vec2>				ring;
	for (int k = -3; k <= 3; ++k) {
		const auto d = static_cast<float>(k);
		ring.insert(ring.end(), {pocket + glm::vec2{d, -3.0F}, pocket + glm::vec2{d, 3.0F}});
		if (k > -3 && k < 3) {
			ring.insert(ring.end(), {pocket + glm::vec2{-3.0F, d}, pocket + glm::vec2{3.0F, d}});
		}
	}
	placeObstacles(executor, "Test_NavPocketObstacle", ring);
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	settle(sys);
	ASSERT_TRUE(meshClear(sys, pocket)) << "the pocket is meshed ground";

	for (const glm::vec2 goal : {pocket, kUnmeshed}) {
		const nav::RouteTicket			 ticket = test::requestRouteMeters(sys, {180.0F, 20.0F}, std::array{goal}, kAgentRadius);
		const std::optional<RouteAnswer> answer = sys.takeRouteAnswer(ticket);
		ASSERT_TRUE(answer.has_value()) << "answered at once";
		EXPECT_EQ(answer->outcome, nav::RouteOutcome::NoKnownWay);
		EXPECT_EQ(answer->expansions, 0);
		EXPECT_EQ(answer->labelEpoch, sys.navMesh().components().epoch());
	}
	world.update(kTick);
	world.update(kTick);
	EXPECT_EQ(sys.routeStats().slices, 0U);
	EXPECT_EQ(sys.routeStats().answeredAtOnce, 2U);
}

// The at-once label check stands each end where the search does: a goal on the edge of a placed
// obstacle, located in the obstacle's face, stands on the free face beside it and is routed to; a
// goal deep inside one is no known way at once.
TEST_F(NavigationSystemTest, GoalOnAPlacedObstaclesEdgeIsRoutedToOneInsideIsNot) {
	registerObstacle("Test_NavEdgeObstacle", 1.0F);
	PlacementExecutor					executor(AssetRegistry::Get());
	const glm::vec2						centre{200.0F, 20.0F};
	placeObstacles(executor, "Test_NavEdgeObstacle", {centre});
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	wireArea(world, sys);
	sys.setPlacementData(&executor);
	settle(sys);
	ASSERT_FALSE(meshClear(sys, centre)) << "the obstacle is in the mesh";

	PlacedEntity obstacle;
	obstacle.defName = "Test_NavEdgeObstacle";
	obstacle.offset	 = assets::ChunkOffset::of(kLanding + centre);
	const std::vector<glm::vec2> ring = test::metersFromLanding(
		nav::placedObstacleRing(kLanding + centre, obstacle, AssetRegistry::Get().getDefinition(obstacle.defName)->collisionFor(obstacle.traits.ageClass))
	);
	const glm::vec2 start{190.0F, 20.0F};
	int				locatedInside = 0;
	for (std::size_t i = 0; i < ring.size(); ++i) {
		const glm::vec2 goal = 0.5F * (ring[i] + ring[(i + 1) % ring.size()]);
		if (meshClear(sys, goal)) {
			continue; // located on the free side already: nothing to stand it on
		}
		++locatedInside;
		const nav::RouteTicket			 ticket = test::requestRouteMeters(sys, start, std::array{goal}, kAgentRadius);
		std::optional<RouteAnswer>		 answer = sys.takeRouteAnswer(ticket);
		EXPECT_FALSE(answer.has_value()) << "refused at once: (" << goal.x << ", " << goal.y << ")";
		for (int i = 0; i < 10 && !answer.has_value(); ++i) {
			world.update(kTick);
			answer = sys.takeRouteAnswer(ticket);
		}
		ASSERT_TRUE(answer.has_value());
		EXPECT_EQ(answer->outcome, nav::RouteOutcome::Routed) << "(" << goal.x << ", " << goal.y << ")";
	}
	ASSERT_GT(locatedInside, 0) << "no edge point located in the obstacle's face; the test checks nothing";

	const nav::RouteTicket			 ticket = test::requestRouteMeters(sys, start, std::array{centre + glm::vec2{0.2F, 0.3F}}, kAgentRadius);
	const std::optional<RouteAnswer> answer = sys.takeRouteAnswer(ticket);
	ASSERT_TRUE(answer.has_value()) << "answered at once";
	EXPECT_EQ(answer->outcome, nav::RouteOutcome::NoKnownWay);
	EXPECT_EQ(answer->expansions, 0);
}

// routeTicketLive tells a ticket nav will still answer from one it never will: live while searched
// and while its answer waits, dead once taken or cancelled, and for a ticket never issued.
// (Dropped tickets: AnswerNotTakenWithinItsTicksIsDropped.)
TEST_F(NavigationSystemTest, DeadTicketIsToldFromOneNotReady) {
	RouteField		  field;
	NavigationSystem& sys = field.sys;
	EXPECT_FALSE(sys.routeTicketLive(nav::kNoRouteTicket));
	EXPECT_FALSE(sys.routeTicketLive(12345)) << "never issued";

	const nav::RouteTicket searched = test::requestRouteMeters(sys, kBarStart, std::array{kBarGoal}, kAgentRadius);
	const nav::RouteTicket atOnce	= test::requestRouteMeters(sys, kUnmeshed, std::array{kBarGoal}, kAgentRadius);
	const nav::RouteTicket cancelled = test::requestRouteMeters(sys, kBarStart, std::array{kBarGoal}, kAgentRadius);
	EXPECT_TRUE(sys.routeTicketLive(atOnce)) << "its answer waits";
	field.tick();
	sys.cancelRoute(cancelled);
	EXPECT_FALSE(sys.routeTicketLive(cancelled));
	EXPECT_FALSE(sys.takeRouteAnswer(searched).has_value());
	EXPECT_TRUE(sys.routeTicketLive(searched)) << "not ready yet, still searched";
	int								 ticks	= 1;
	const std::optional<RouteAnswer> answer = field.await(searched, ticks);
	ASSERT_TRUE(answer.has_value());
	EXPECT_FALSE(sys.routeTicketLive(searched)) << "taken";
	ASSERT_TRUE(sys.takeRouteAnswer(atOnce).has_value());
	EXPECT_FALSE(sys.routeTicketLive(atOnce)) << "taken";
	EXPECT_FALSE(sys.routeTicketLive(cancelled));
}

namespace {

	// A scripted run on the route field: requests, a cancel, a felled obstacle, a wall, and a door on
	// fixed ticks; every answer with the tick it was taken on.
	std::vector<TakenAnswer> scriptedRouteRun() {
		RouteField					  field;
		NavigationSystem&			  sys = field.sys;
		std::vector<nav::RouteTicket> tickets;
		std::vector<TakenAnswer>	  answers;
		for (int t = 0; t < 40; ++t) {
			switch (t) {
				case 0:
					tickets.push_back(test::requestRouteMeters(sys, kBarStart, std::array{kBarGoal}, kAgentRadius));
					tickets.push_back(test::requestRouteMeters(sys, gapPoint(5, 5), std::array{gapPoint(12, 9)}, kAgentRadius));
					tickets.push_back(test::requestRouteMeters(sys, gapPoint(2, 2), kInRoom, kAgentRadius));
					tickets.push_back(test::requestRouteMeters(sys, gapPoint(60, 10), std::array{gapPoint(10, 60)}, kAgentRadius));
					break;
				case 1:
					sys.cancelRoute(tickets[3]);
					field.fell(fieldObstacle(33, 33));
					break;
				case 2: buildWall(field.cw, mm({40.0F, 30.0F}), mm({40.0F, 34.0F})); break;
				case 3: {
					const OpeningId door = field.cw.addOpening(field.roomNorth, 0.5F, "Door", "Wood", "Regular");
					field.cw.setOpeningState(door, FoundationState::Built);
					tickets.push_back(test::requestRouteMeters(sys, gapPoint(64, 64), std::array{gapPoint(3, 50), gapPoint(50, 3)}, kAgentRadius));
					break;
				}
				default: break;
			}
			field.tick();
			for (const nav::RouteTicket ticket : tickets) {
				if (std::optional<RouteAnswer> a = sys.takeRouteAnswer(ticket)) {
					answers.push_back(taken(t, ticket, *a));
				}
			}
		}
		return answers;
	}

} // namespace

// The same requests and world changes on the same ticks give the same answers on the same ticks,
// whatever the threads did.
TEST_F(NavigationSystemTest, SameRouteScriptSameAnswersOnTheSameTicks) {
	const std::vector<TakenAnswer> first  = scriptedRouteRun();
	const std::vector<TakenAnswer> second = scriptedRouteRun();
	EXPECT_EQ(first.size(), 4U) << "every request but the cancelled one answered";
	EXPECT_TRUE(first == second);
}

namespace {

	struct Lcg {
		std::uint32_t state;
		std::uint32_t next(std::uint32_t below) {
			state = state * 1664525U + 1013904223U;
			return (state >> 8U) % below;
		}
	};

	// Requests, cancels, felled obstacles, and walls landing every tick, then a drain until every request
	// still standing is answered. Each routed answer starts at its start and ends at its goal.
	std::vector<TakenAnswer> stressRouteRun() {
		RouteField		  field;
		NavigationSystem& sys = field.sys;
		Lcg				  rng{12345U};
		struct Asked {
			glm::vec2			   start;
			std::vector<glm::vec2> goals;
		};
		std::map<nav::RouteTicket, Asked> open;
		std::vector<TakenAnswer>		  answers;
		const auto						  takeAll = [&](int t) {
			   for (auto it = open.begin(); it != open.end();) {
				   std::optional<RouteAnswer> a = sys.takeRouteAnswer(it->first);
				   if (!a.has_value()) {
					   ++it;
					   continue;
				   }
				   if (a->outcome == nav::RouteOutcome::Routed) {
					   EXPECT_EQ(a->waypoints.front(), kLanding + it->second.start);
					   EXPECT_EQ(a->waypoints.back(), kLanding + it->second.goals[static_cast<std::size_t>(a->goalIndex)]);
				   }
				   answers.push_back(taken(t, it->first, *a));
				   it = open.erase(it);
			   }
		};
		for (int t = 0; t < 40; ++t) {
			for (int k = 0; k < 6; ++k) {
				Asked				asked{gapPoint(1 + static_cast<int>(rng.next(68)), 1 + static_cast<int>(rng.next(68))), {}};
				const std::uint32_t goals = 1 + rng.next(3);
				for (std::uint32_t g = 0; g < goals; ++g) {
					asked.goals.push_back(gapPoint(1 + static_cast<int>(rng.next(68)), 1 + static_cast<int>(rng.next(68))));
				}
				const nav::RouteTicket ticket = test::requestRouteMeters(sys, asked.start, asked.goals, kAgentRadius);
				open.emplace(ticket, std::move(asked));
			}
			if (rng.next(2) == 0) {
				auto it = open.begin();
				std::advance(it, rng.next(static_cast<std::uint32_t>(open.size())));
				sys.cancelRoute(it->first);
				open.erase(it);
			}
			const glm::vec2 obstacle = fieldObstacle(static_cast<int>(rng.next(kFieldCount)), static_cast<int>(rng.next(kFieldCount)));
			if (!meshClear(sys, obstacle)) {
				field.fell(obstacle);
			}
			if (t % 5 == 4) {
				const glm::vec2 at = gapPoint(2 + static_cast<int>(rng.next(60)), 2 + static_cast<int>(rng.next(60)));
				buildWall(field.cw, mm(at), mm(at + glm::vec2{3.2F, 0.0F}));
			}
			field.tick();
			takeAll(t);
		}
		for (int t = 40; t < 400 && !open.empty(); ++t) {
			field.tick();
			takeAll(t);
		}
		EXPECT_TRUE(open.empty()) << open.size() << " requests never answered";
		return answers;
	}

} // namespace

// Many requests and patches every tick with the slice on its worker, run three times: the same
// answers on the same ticks each time. A data race would most likely show here as a difference or a
// crash; passing is not proof there is none.
TEST_F(NavigationSystemTest, RouteStressRunsRepeatExactly) {
	const std::vector<TakenAnswer> first = stressRouteRun();
	EXPECT_GT(first.size(), 150U);
	for (int run = 0; run < 2; ++run) {
		EXPECT_TRUE(stressRouteRun() == first) << "run " << run + 2;
	}
}

// --- The snap and collision, one rule ------------------------------------------------------------

// Nav's snap and the collision system run together on three movers: one on a route, set down on
// unmeshed ground inside a placed obstacle that comes in with that ground; one whose route ends inside a
// placed obstacle (nothing clear ahead); one with no route and a velocity, set down on unmeshed ground
// inside another. None ends a tick further back along its route or heading than it started it; the
// one with nothing clear ahead stays, is held (collision doesn't push it), and steps out, not behind
// its leg, once no new route has come.
TEST_F(ForwardSnapTest, SnapAndCollisionNeverTakeAMoverBack) {
	world.registerSystem<TimeSystem>(testPlanetClock());
	auto& collision = world.registerSystem<PlacedObstacleCollisionSystem>();
	collision.setPlacementData(&executor);
	collision.setDetailSource(sys);
	// Chunks (-1, 0) and (-1, -1), past the ground the fixture meshed.
	const glm::vec2 onRouteObstacle{-200.0F, 20.0F};
	const glm::vec2 movingObstacle{-180.0F, -20.0F};
	ASSERT_FALSE(sys->inSimArea(kLanding + onRouteObstacle));
	ASSERT_FALSE(sys->inSimArea(kLanding + movingObstacle));
	placeObstacles(executor, "Test_NavSnapObstacle", {onRouteObstacle, movingObstacle});
	const EntityID	onRoute	  = routedColonist(world, onRouteObstacle + glm::vec2{-0.3F, 0.0F}, {onRouteObstacle - glm::vec2{4.0F, 0.0F}, onRouteObstacle + glm::vec2{4.0F, 0.0F}});
	const EntityID	noneAhead = routedColonist(world, kObstacle + glm::vec2{-0.3F, 0.0F}, {{6.0F, 10.0F}, {9.9F, 10.0F}});
	const EntityID	moving	  = routedColonist(world, movingObstacle + glm::vec2{-0.3F, 0.0F}, {});
	world.addComponent<Velocity>(moving, Velocity{{2.0F, 0.0F}});

	const std::array<EntityID, 3> movers{onRoute, noneAhead, moving};
	// How far each has come along its route or heading, in the frame at its own start, which near a pole is turned from the landing's.
	std::array<world::WorldPoint, 3> startedAt;
	std::array<glm::vec2, 3>		 heading;
	std::array<float, 3>			 was{};
	for (std::size_t k = 0; k < movers.size(); ++k) {
		startedAt[k] = world.getComponent<ecs::Location>(movers[k])->point;
		const NavPath* path = world.getComponent<NavPath>(movers[k]);
		heading[k] = glm::normalize(path != nullptr ? world::offset(startedAt[k], path->waypoints.back()) - world::offset(startedAt[k], path->waypoints.front()) : world.getComponent<Velocity>(movers[k])->value);
	}
	const glm::vec2 stuckAt = world::offset(kLanding, world.getComponent<ecs::Location>(noneAhead)->point);
	bool			held	= false;
	for (int tick = 0; tick < 6; ++tick) {
		step(world, *sys);
		held = held || sys->snapHolds(noneAhead);
		for (std::size_t k = 0; k < movers.size(); ++k) {
			const float along = glm::dot(world::offset(startedAt[k], world.getComponent<ecs::Location>(movers[k])->point), heading[k]);
			EXPECT_GE(along, was[k] - test::kPlaceRoundingMeters) << "mover " << k << " went back on tick " << tick;
			was[k] = std::max(was[k], along);
		}
	}
	ASSERT_FALSE(meshClear(*sys, onRouteObstacle)) << "the obstacles landed";
	ASSERT_FALSE(meshClear(*sys, movingObstacle));
	EXPECT_TRUE(held) << "the snap held the mover with nothing clear ahead";
	EXPECT_EQ(world.getComponent<NavPath>(noneAhead)->builtNavVersion, NavigationSystem::kStaleRoute);
	for (const EntityID mover : movers) {
		EXPECT_TRUE(meshClear(*sys, world::offset(kLanding, world.getComponent<ecs::Location>(mover)->point))) << "still inside an obstacle";
	}
	EXPECT_LT(glm::distance(world::offset(kLanding, world.getComponent<ecs::Location>(noneAhead)->point), stuckAt), 1.5F) << "the nearest spot not behind it";
}

// --- What a mover wants, and in what order ---------------------------------------------------------

// A mover's disc is taken again where it stands once it has moved: a mover that appeared at one
// corner of a 16 m block and stands at the opposite one has every placed obstacle within R of where it
// stands meshed. Each corner of the block in turn.
TEST_F(NavigationSystemTest, DiscCoversRWhereTheMoverStands) {
	registerObstacle("Test_NavCornerObstacle", 0.3F);
	const float					   r = kDefaultSightRadius + kSightBufferMeters;
	const glm::vec2				   lo{192.0F, 192.0F}; // the block [192, 208) each way
	const std::array<glm::vec2, 4> corners{glm::vec2{lo.x + 0.01F, lo.y + 0.01F}, glm::vec2{lo.x + 15.99F, lo.y + 0.01F},
										   glm::vec2{lo.x + 15.99F, lo.y + 15.99F}, glm::vec2{lo.x + 0.01F, lo.y + 15.99F}};
	for (std::size_t k = 0; k < corners.size(); ++k) {
		const glm::vec2		   entered	= corners[k];
		const glm::vec2		   standing = corners[(k + 2) % corners.size()];
		std::vector<glm::vec2> obstacles; // round where it stands, 1 m inside R
		for (int i = 0; i < 32; ++i) {
			const float angle = 6.2831853F * static_cast<float>(i) / 32.0F;
			obstacles.push_back(standing + (r - 1.0F) * glm::vec2{std::cos(angle), std::sin(angle)});
		}
		PlacementExecutor					executor(AssetRegistry::Get());
		placeObstacles(executor, "Test_NavCornerObstacle", obstacles);
		ConstructionWorld cw;
		World			  world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		NavigationSystem& sys = world.registerSystem<NavigationSystem>();
		sys.setGround(openLand());
		sys.setPlacementData(&executor);
		sys.setConstructionWorld(&cw);
		const EntityID mover = world.createEntity(); // R = 46 m
		ecs::setPosition(world, mover, kLanding + entered);
		world.addComponent<AgentRadius>(mover, AgentRadius{});
		settle(sys);
		ecs::setPosition(world, mover, kLanding + standing);
		settle(sys);
		for (const glm::vec2 t : obstacles) {
			EXPECT_FALSE(meshClear(sys, t)) << "entered at corner " << k << ": the obstacle at (" << t.x << ", " << t.y << ")";
		}
	}
}

namespace {
	// One obstacle 4 m off the middle of each 16 m block within `out` blocks of the block holding `at`, row by row.
	std::vector<glm::vec2> obstaclePerBlock(glm::vec2 at, int out) {
		const glm::vec2		   middle{std::floor(at.x / 16.0F) * 16.0F + 8.0F, std::floor(at.y / 16.0F) * 16.0F + 8.0F};
		std::vector<glm::vec2> obstacles;
		for (int dy = -out; dy <= out; ++dy) {
			for (int dx = -out; dx <= out; ++dx) {
				obstacles.push_back(middle + glm::vec2{16.0F * static_cast<float>(dx) - 4.0F, 16.0F * static_cast<float>(dy) - 4.0F});
			}
		}
		return obstacles;
	}

	// The tick each obstacle entered the nav mesh, ticking the world under its budgets; -1 for one that
	// hadn't by `ticks`.
	std::vector<int> landingTicks(World& world, NavigationSystem& sys, const std::vector<glm::vec2>& obstacles, int ticks) {
		std::vector<int> at(obstacles.size(), -1);
		for (int tick = 0; tick < ticks && std::count(at.begin(), at.end(), -1) > 0; ++tick) {
			step(world, sys);
			for (std::size_t k = 0; k < obstacles.size(); ++k) {
				if (at[k] < 0 && obstacleMeshed(sys, obstacles[k])) {
					at[k] = tick;
				}
			}
		}
		return at;
	}

	// A plain mover (R = 46 m) appears at (200, 200) with an obstacle in every block of the 7 x 7 blocks round
	// its own: the tick each lands, in obstaclePerBlock order (its own block in the middle).
	std::vector<int> spawnedMoverLandings() {
		registerObstacle("Test_NavNearObstacle", 0.3F);
		const glm::vec2						at{200.0F, 200.0F};
		const std::vector<glm::vec2>		obstacles = obstaclePerBlock(at, 3);
		PlacementExecutor					executor(AssetRegistry::Get());
		placeObstacles(executor, "Test_NavNearObstacle", obstacles);
		ConstructionWorld cw;
		World			  world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		NavigationSystem& sys = world.registerSystem<NavigationSystem>();
		sys.setGround(openLand());
		sys.setPlacementData(&executor);
		sys.setConstructionWorld(&cw);
		const EntityID mover = world.createEntity();
		ecs::setPosition(world, mover, kLanding + at);
		world.addComponent<AgentRadius>(mover, AgentRadius{});
		return landingTicks(world, sys, obstacles, 200);
	}
} // namespace

// A mover that appears has his limit's ground and every placed obstacle in it land on one tick: none
// is meshed before the ground under it, and the ground never lands ahead of one.
TEST_F(NavigationSystemTest, SpawnedMoversObstaclesLandWithHisGround) {
	const std::vector<int> at	= spawnedMoverLandings();
	constexpr std::size_t  kOwn = 24; // the middle of 7 x 7
	ASSERT_GE(at[kOwn], 0);
	for (std::size_t k = 0; k < at.size(); ++k) {
		if (at[k] >= 0) {
			EXPECT_EQ(at[k], at[kOwn]) << "obstacle " << k;
		}
	}
}

// The same appearance twice lands every obstacle on the same tick.
TEST_F(NavigationSystemTest, SameAppearanceLandsOnTheSameTicks) {
	EXPECT_EQ(spawnedMoverLandings(), spawnedMoverLandings());
}

namespace {
	// Which of `obstacles` are in the mesh once a plain mover (R = 46 m) standing still at `at` settles.
	std::vector<bool> meshedRoundStillMover(glm::vec2 at, const std::vector<glm::vec2>& obstacles) {
		registerObstacle("Test_NavRoundObstacle", 0.3F);
		PlacementExecutor					executor(AssetRegistry::Get());
		placeObstacles(executor, "Test_NavRoundObstacle", obstacles);
		ConstructionWorld cw;
		World			  world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		NavigationSystem& sys = world.registerSystem<NavigationSystem>();
		sys.setGround(openLand());
		sys.setPlacementData(&executor);
		sys.setConstructionWorld(&cw);
		const EntityID mover = world.createEntity();
		ecs::setPosition(world, mover, kLanding + at);
		world.addComponent<AgentRadius>(mover, AgentRadius{});
		settle(sys);
		std::vector<bool> in;
		for (const glm::vec2 t : obstacles) {
			in.push_back(obstacleMeshed(sys, t));
		}
		return in;
	}
} // namespace

// A still mover meshes a disc round where it stands: placed obstacles 40 m off along each axis and
// along each diagonal are in, and those 45 m east or west and 45 m north or south (64 m off) are not.
TEST_F(NavigationSystemTest, StillMoverMeshesADiscNotASquare) {
	const glm::vec2		   at{200.0F, 200.0F};
	const float			   d = 40.0F / std::sqrt(2.0F);
	std::vector<glm::vec2> within{at + glm::vec2{40.0F, 0.0F}, at + glm::vec2{-40.0F, 0.0F}, at + glm::vec2{0.0F, 40.0F}, at + glm::vec2{0.0F, -40.0F},
								  at + glm::vec2{d, d},		   at + glm::vec2{-d, d},		 at + glm::vec2{d, -d},		  at + glm::vec2{-d, -d}};
	const std::vector<glm::vec2> corners{at + glm::vec2{45.0F, 45.0F}, at + glm::vec2{-45.0F, 45.0F}, at + glm::vec2{45.0F, -45.0F},
										 at + glm::vec2{-45.0F, -45.0F}};
	std::vector<glm::vec2> obstacles = within;
	obstacles.insert(obstacles.end(), corners.begin(), corners.end());
	const std::vector<bool> in = meshedRoundStillMover(at, obstacles);
	for (std::size_t k = 0; k < obstacles.size(); ++k) {
		EXPECT_EQ(in[k], k < within.size()) << "the obstacle at (" << obstacles[k].x << ", " << obstacles[k].y << ")";
	}
}

// A still mover in open ground meshes his limit and nothing else: its corners are the mesh's only
// vertices, so the mesh ends at his limit with no point the game did not put there.
TEST_F(NavigationSystemTest, StillMoverMeshIsHisLimit) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	const glm::vec2 at{200.0F, 200.0F};
	addColonist(world, at, "Still");
	settle(sys);
	const float								  r = kDefaultSightRadius + kSightBufferMeters;
	const std::vector<Place> corners = nav::globe::groundRound(world::WorldGrid::active().planet(), (kLanding + at).place(), r).ring;
	const PatchableMesh&		  mesh	  = sys.navMesh();
	std::set<Place> used;
	for (std::int32_t t = 0; t < static_cast<std::int32_t>(mesh.triangles().size()); ++t) {
		if (mesh.triangleLive(t)) {
			for (const std::int32_t v : mesh.triangles()[static_cast<std::size_t>(t)].v) {
				used.insert(mesh.vertices()[static_cast<std::size_t>(v)]);
			}
		}
	}
	EXPECT_EQ(used, std::set<Place>(corners.begin(), corners.end()));
}

// A mover walking at 2 m/s through ground thick with placed obstacles, under the default budgets: each
// one ahead of him is in the mesh before he comes within his sight of it, every one within R minus
// NavFeed::kRetakeStepMeters of his path is in, and the mesh ends short of anything farther from his path
// than his limit's circumradius.
TEST_F(NavigationSystemTest, WalkingMoverMeshesAheadOfHisSight) {
	registerObstacle("Test_NavWalkObstacle", 0.3F);
	const float kStep	  = kRetakeStepMeters;
	const float kR		  = kDefaultSightRadius + kSightBufferMeters;
	const float kFarthest = groundReach(kR) + 1.0F;
	const glm::vec2					from{100.0F, 200.0F};
	const glm::vec2					to{260.0F, 200.0F};
	constexpr float					kSpeed = 2.0F;
	constexpr float					kTick  = 0.016F;
	std::vector<glm::vec2>			obstacles;
	for (int i = 0; i <= 50; ++i) {
		for (const float off : {4.0F, 12.0F, 28.0F, 44.0F, 60.0F, 76.0F}) {
			obstacles.push_back({8.0F * static_cast<float>(i), from.y + off});
			obstacles.push_back({8.0F * static_cast<float>(i), from.y - off});
		}
	}
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavWalkObstacle", obstacles);
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	const EntityID mover = addColonist(world, from, "Walker");
	settle(sys);

	std::vector<bool> landed(obstacles.size(), false);
	for (std::size_t k = 0; k < obstacles.size(); ++k) {
		landed[k] = obstacleMeshed(sys, obstacles[k]);
	}
	glm::vec2 p = from;
	for (int tick = 0; p.x < to.x; ++tick) {
		p.x = std::min(to.x, p.x + kSpeed * kTick);
		ecs::setPosition(world, mover, kLanding + p);
		world.update(kTick);
		for (std::size_t k = 0; k < obstacles.size(); ++k) {
			if (landed[k] || glm::distance(p, obstacles[k]) > kR) {
				continue;
			}
			landed[k] = obstacleMeshed(sys, obstacles[k]);
			ASSERT_TRUE(landed[k] || glm::distance(p, obstacles[k]) > kDefaultSightRadius)
				<< "the obstacle at (" << obstacles[k].x << ", " << obstacles[k].y << ") is in sight at x = " << p.x << " and not meshed";
		}
	}
	settle(sys);
	for (std::size_t k = 0; k < obstacles.size(); ++k) {
		const glm::vec2 t		 = obstacles[k];
		const float		fromPath = glm::distance(t, glm::vec2{std::clamp(t.x, from.x, to.x), from.y});
		if (fromPath <= kR - kStep) {
			EXPECT_TRUE(obstacleMeshed(sys, t)) << "the obstacle at (" << t.x << ", " << t.y << ") within R of the path";
		}
		if (fromPath > kFarthest) {
			EXPECT_FALSE(sys.inSimArea(kLanding + t)) << "the obstacle at (" << t.x << ", " << t.y << ") " << fromPath << " m from the path";
		}
	}
}

namespace {
	// A colonist walking `route` (from its first point) under MovementSystem, his task Moving.
	EntityID routeWalker(World& world, const std::vector<glm::vec2>& route) {
		const EntityID e = addColonist(world, route.front(), "Walker");
		world.addComponent<Velocity>(e, Velocity{});
		world.addComponent<MovementTarget>(e, MovementTarget{.target = kLanding + route.back(), .active = true});
		world.getComponent<Task>(e)->state = TaskState::Moving;
		NavPath path;
		path.waypoints = test::pointsFromLanding(route);
		path.current   = 1;
		path.valid	   = true;
		world.addComponent<NavPath>(e, std::move(path));
		return e;
	}
} // namespace

// Many movers walking through placed obstacles, at a walk and at the fastest game speed, never see
// past the mesh: checked every tick for each. At speed there are more limits than the per-tick
// budgets take, and the ones that fall behind go in as they turn urgent.
TEST_F(NavigationSystemTest, WalkersNeverSeePastTheMesh) {
	registerObstacle("Test_NavCrowdWalkObstacle", 0.3F);
	constexpr int	kWalkers = 16;
	constexpr float kLane	 = 30.0F;
	constexpr float kTick	 = 1.0F / 60.0F;
	const float		r		 = kDefaultSightRadius + kSightBufferMeters;
	std::vector<glm::vec2> obstacles;
	for (float x = 2.0F; x < 280.0F; x += 4.0F) {
		for (float y = 2.0F; y < kLane * static_cast<float>(kWalkers + 1); y += 4.0F) {
			obstacles.push_back({x, y});
		}
	}

	PlacementExecutor executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavCrowdWalkObstacle", obstacles);
	World			  world;
	NavigationSystem& sys  = world.registerSystem<NavigationSystem>();
	TimeSystem&		  time = world.registerSystem<TimeSystem>(testPlanetClock());
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	std::vector<EntityID> walkers;
	for (int i = 0; i < kWalkers; ++i) {
		walkers.push_back(addColonist(world, {r, kLane * static_cast<float>(i + 1)}, "Walker"));
	}
	settle(sys);

	const auto walk = [&](GameSpeed speed, float distance) {
		time.setSpeed(speed);
		const float stride = MovementTarget{}.speed * time.speedScale() * kTick;
		for (int tick = 0; static_cast<float>(tick) * stride < distance; ++tick) {
			for (const EntityID w : walkers) {
				ecs::setPosition(world, w, kLanding + (world::offset(kLanding, world.getComponent<ecs::Location>(w)->point) + glm::vec2{stride, 0.0F}));
			}
			world.update(kTick);
			for (const EntityID w : walkers) {
				const ::testing::AssertionResult meshed = sightMeshed(sys, world::offset(kLanding, world.getComponent<ecs::Location>(w)->point), kDefaultSightRadius);
				if (!meshed) {
					ADD_FAILURE() << "tick " << tick << ": " << meshed.message();
					return;
				}
			}
		}
	};
	walk(GameSpeed::Normal, 1.25F * kSightBufferMeters); // past the buffer, so on ground meshed as they go
	ASSERT_FALSE(HasFailure());
	walk(GameSpeed::VeryFast, 8.0F * kSightBufferMeters);
}

// A mover whose urgent limit cannot go in (its chunk's placement is not ready) stops where what he
// sees still lies in his last limit in the mesh, a step past where it turned urgent: he neither
// slides nor steps back, and keeps his task and route. When the placement lands, so does the limit,
// and he walks on along the same route to its end.
TEST_F(NavigationSystemTest, MoverWhoseUrgentLimitCannotLandStopsShortAndWalksOn) {
	PlacementExecutor					executor(AssetRegistry::Get());
	placeNothingElsewhere(executor);
	// A chunk whose edge he walks toward from 101 m off, past the ground meshed to begin with.
	float edge = 101.0F;
	while ((kLanding + glm::vec2{edge, 0.0F}).chunk() == (kLanding + glm::vec2{edge - 1.0F, 0.0F}).chunk()) {
		edge += 1.0F;
	}
	const glm::vec2 from{edge - 101.0F, 0.0F};
	const ChunkCoordinate late = (kLanding + glm::vec2{edge, from.y}).chunk();
	executor.unloadChunk(late);

	World			  world;
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	world.registerSystem<MovementSystem>();
	world.registerSystem<PhysicsSystem>();
	world.registerSystem<TimeSystem>(testPlanetClock()).setSpeed(GameSpeed::VeryFast);
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	const std::vector<glm::vec2> route{from, {edge + 60.0F, from.y}};
	const EntityID				 walker = routeWalker(world, route);
	settle(sys);

	const Location& position = *world.getComponent<Location>(walker);
	const NavPath&	path	 = *world.getComponent<NavPath>(walker);
	float			last	 = world::offset(kLanding, position.point).x;
	int				still	 = 0;
	for (int tick = 0; tick < 600 && still < 60; ++tick) {
		world.update(1.0F / 60.0F);
		ASSERT_TRUE(sightMeshed(sys, world::offset(kLanding, position.point), kDefaultSightRadius)) << "tick " << tick;
		ASSERT_GE(world::offset(kLanding, position.point).x, last) << "tick " << tick << ": stepped back";
		ASSERT_NEAR(world::offset(kLanding, position.point).y, from.y, 0.01F) << "tick " << tick << ": slid";
		still = world::offset(kLanding, position.point).x == last ? still + 1 : 0;
		last  = world::offset(kLanding, position.point).x;
	}
	ASSERT_EQ(still, 60) << "he never stopped";
	EXPECT_GT(last, from.x) << "he never set off";
	EXPECT_LT(last, edge - kDefaultSightRadius) << "he sees ground whose things aren't placed";
	EXPECT_EQ(world.getComponent<Velocity>(walker)->value, glm::vec2(0.0F, 0.0F));
	EXPECT_EQ(world.getComponent<Task>(walker)->state, TaskState::Moving);
	EXPECT_TRUE(path.valid);
	NavPath expected;
	expected.waypoints = test::pointsFromLanding(route);
	EXPECT_EQ(path.waypoints, expected.waypoints);
	EXPECT_EQ(path.current, 1U);

	placeNothingElsewhere(executor);
	for (int tick = 0; tick < 600 && world.getComponent<Task>(walker)->state == TaskState::Moving; ++tick) {
		world.update(1.0F / 60.0F);
		ASSERT_TRUE(sightMeshed(sys, world::offset(kLanding, position.point), kDefaultSightRadius)) << "tick " << tick;
		ASSERT_GE(world::offset(kLanding, position.point).x, last) << "tick " << tick << ": stepped back";
		last = world::offset(kLanding, position.point).x;
	}
	EXPECT_EQ(world.getComponent<Task>(walker)->state, TaskState::Arrived);
	EXPECT_EQ(path.waypoints, expected.waypoints) << "walked on along the same route";
}

// A mover walking in from the edge of ground another mover's limit meshed: his first limits reach
// past it and go in as his own, and once he is deep inside, the mesh holds his limits as he takes
// them. None goes urgent and he never stops, though his own last limit in the mesh falls far behind.
TEST_F(NavigationSystemTest, MoverInsideGroundOthersMeshedIsNeitherUrgentNorStopped) {
	World			  world;
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	world.registerSystem<MovementSystem>();
	world.registerSystem<PhysicsSystem>();
	TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClock());
	time.setSpeed(GameSpeed::VeryFast);
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	const float r = kDefaultSightRadius + kSightBufferMeters;
	meshDisc(world, kAreaCentre, 6.0F * r);
	settle(sys);
	const std::vector<glm::vec2> route{kAreaCentre - glm::vec2{5.5F * r, 0.0F}, kAreaCentre - glm::vec2{2.5F * r, 0.0F}};
	const EntityID				 walker = routeWalker(world, route);
	settle(sys);

	const float		stride	 = MovementTarget{}.speed * time.speedScale() / 60.0F;
	const Location& position = *world.getComponent<Location>(walker);
	for (int tick = 0; tick < 600 && world.getComponent<Task>(walker)->state == TaskState::Moving; ++tick) {
		const float before = world::offset(kLanding, position.point).x;
		world.update(1.0F / 60.0F);
		if (before < route.back().x - stride) {
			ASSERT_GT(world::offset(kLanding, position.point).x - before, 0.5F * stride) << "tick " << tick << ": held back";
		}
	}
	EXPECT_EQ(world.getComponent<Task>(walker)->state, TaskState::Arrived);
}

// Limits that are not urgent (still movers whose sight grows) go in NavFeedBudget::grounds a tick, first in,
// first out.
TEST_F(NavigationSystemTest, LimitsThatAreNotUrgentGoInUnderTheirBudget) {
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	const float			   apart = 4.0F * kColonistRange;
	std::vector<EntityID>  movers;
	std::vector<glm::vec2> past;
	for (int k = 0; k < 4; ++k) {
		const glm::vec2 at{apart * static_cast<float>(k), 0.0F};
		movers.push_back(meshDisc(world, at, kColonistRange));
		past.push_back(at + glm::vec2{kColonistRange + 0.5F * kSightGrowthShortOfUrgent, 0.0F});
	}
	settle(sys);
	for (const EntityID mover : movers) {
		world.getComponent<Memory>(mover)->sightRadius += kSightGrowthShortOfUrgent;
	}
	for (const glm::vec2 p : past) {
		ASSERT_FALSE(sys.inSimArea(kLanding + p));
	}
	for (std::size_t tick = 1; tick <= past.size(); ++tick) {
		step(world, sys);
		const std::size_t landed = static_cast<std::size_t>(std::count_if(past.begin(), past.end(), [&](glm::vec2 p) { return sys.inSimArea(kLanding + p); }));
		EXPECT_EQ(landed, std::min(past.size(), tick * kBudget.grounds)) << "tick " << tick;
		for (std::size_t k = 0; k < landed; ++k) {
			EXPECT_TRUE(sys.inSimArea(kLanding + past[k])) << "out of order at tick " << tick;
		}
	}
}

// A limit that can never go in (its mover moved on and nothing holds its chunk) is dropped: it holds
// back nothing behind it, and its ground stays unmeshed once its chunk's placement is ready.
TEST_F(NavigationSystemTest, StrandedLimitIsDroppedAndBlocksNothing) {
	PlacementExecutor					executor(AssetRegistry::Get());
	placeNothingElsewhere(executor);
	const glm::vec2		  first{-800.0F, 100.0F};
	const ChunkCoordinate late = (kLanding + first).chunk();
	executor.unloadChunk(late);

	HeldGround		  ground;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(&ground.keeper());
	sys.setPlacementData(&executor);
	const glm::vec2 second{800.0F, 100.0F};
	const EntityID	mover = addColonist(world, first, "Mover");
	step(world, sys);
	ground.load();
	step(world, sys);
	step(world, sys);
	ASSERT_FALSE(sys.inSimArea(kLanding + first)) << "its placement is not ready";

	ecs::setPosition(world, mover, kLanding + second);
	step(world, sys);
	ground.load();
	step(world, sys);
	EXPECT_TRUE(sys.inSimArea(kLanding + second)) << "the limit behind the stranded one went in on the next tick";
	placeNothingElsewhere(executor);
	settle(sys);
	EXPECT_FALSE(sys.inSimArea(kLanding + first)) << "the stranded limit was dropped";
}

// The mesh grows only under a mover's hold: a building holding the ground a mover left keeps it, and the limit the mover left
// there is still dropped, never served.
TEST_F(NavigationSystemTest, ABuildingsHoldGrowsNoMesh) {
	PlacementExecutor executor(AssetRegistry::Get());
	placeNothingElsewhere(executor);
	const glm::vec2 first{-800.0F, 100.0F};
	const glm::vec2 second{800.0F, 100.0F};
	executor.unloadChunk((kLanding + first).chunk());
	HeldGround ground;

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(&ground.keeper());
	sys.setPlacementData(&executor);
	const EntityID mover = addColonist(world, first, "Mover");
	step(world, sys);
	ground.load();
	step(world, sys);
	ASSERT_FALSE(sys.inSimArea(kLanding + first)) << "its placement is not ready";
	ground.keeper().hold({.kind = world::HoldKind::Building, .outline = {(kLanding + first).place()}, .takeMeters = 200.0, .keepMeters = 200.0});

	ecs::setPosition(world, mover, kLanding + second);
	step(world, sys);
	ground.load();
	step(world, sys);
	EXPECT_TRUE(sys.inSimArea(kLanding + second));
	placeNothingElsewhere(executor);
	settle(sys);
	EXPECT_TRUE(ground.isThere(first, GroundScope::Simulation)) << "the building keeps it";
	EXPECT_FALSE(sys.inSimArea(kLanding + first)) << "the building's hold grew the mesh";
}

// An ordinary mover appears a tick after one with a very large R, inside its disc: the ordinary
// mover's obstacles within a block of it are meshed within a few ticks, not behind the large disc's
// thousands of blocks of ground queued before them.
TEST_F(NavigationSystemTest, LargeDiscDoesNotDelayANearbyMover) {
	registerObstacle("Test_NavCrowdObstacle", 0.3F);
	const glm::vec2						at{350.0F, 350.0F}; // 495 m out, behind some 700 of the large disc's 16 m blocks in chunk (0, 0)
	const std::vector<glm::vec2>		obstacles = obstaclePerBlock(at, 1);
	PlacementExecutor					executor(AssetRegistry::Get());
	placeObstacles(executor, "Test_NavCrowdObstacle", obstacles);
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	const EntityID large = world.createEntity();
	ecs::setPosition(world, large, fromLanding(0.0F, 0.0F));
	world.addComponent<AgentRadius>(large, AgentRadius{});
	Memory memory;
	memory.sightRadius = 500.0F; // R = 516 m, about 3,300 16 m blocks
	world.addComponent<Memory>(large, std::move(memory));
	step(world, sys); // the large disc is queued first
	const EntityID ordinary = world.createEntity();
	ecs::setPosition(world, ordinary, kLanding + at);
	world.addComponent<AgentRadius>(ordinary, AgentRadius{});

	const std::vector<int> landed = landingTicks(world, sys, obstacles, 40);
	for (std::size_t k = 0; k < obstacles.size(); ++k) {
		EXPECT_GE(landed[k], 0) << "obstacle " << k << " waited behind the large disc";
		EXPECT_LE(landed[k], 12) << "obstacle " << k;
	}
}

// --- Connectivity (connected, connectivityEpoch) and position checks on the real mesh -------------

namespace {
	// A river along y = 256 m, 6 m wide, longer than any mesh here: its banks meet nowhere.
	GroundKeeper* riverLand() {
		static WateredGround ground{[](MadeUpGround& made) { made.addCreek(riverAlong(256.0, -700.0, 900.0, 6.0)); }};
		return &ground.made.keeper();
	}

	// A creek 0.8 m wide along y = 256 m, waded along its whole length.
	GroundKeeper* creekLand() {
		static WateredGround ground{[](MadeUpGround& made) { made.addFord(riverAlong(256.0, -700.0, 900.0, 0.8)); }};
		return &ground.made.keeper();
	}

	// A creek 0.2 m wide along y = 256.25 m: narrower than the 0.5 m pitch the footprint checks once
	// sampled at, and between the half-metre lines a footprint with whole-metre corners was probed along.
	constexpr float kThinCreekY = 256.25F;
	GroundKeeper*	thinCreekLand() {
		static WateredGround ground{[](MadeUpGround& made) { made.addFord(riverAlong(kThinCreekY, -700.0, 900.0, 0.2)); }};
		return &ground.made.keeper();
	}

	// Obstacles on the sides of a square 6 m across round `centre`, one a metre; `gapAt` leaves out the
	// east side's obstacle that many metres south of the centre (none when it is outside -2..2).
	std::vector<glm::vec2> obstacleSquare(glm::vec2 centre, int gapAt = 99) {
		std::vector<glm::vec2> obstacles;
		for (int k = -3; k <= 3; ++k) {
			const auto d = static_cast<float>(k);
			obstacles.insert(obstacles.end(), {centre + glm::vec2{d, -3.0F}, centre + glm::vec2{d, 3.0F}});
			if (k > -3 && k < 3) {
				obstacles.push_back(centre + glm::vec2{-3.0F, d});
				if (k != gapAt) {
					obstacles.push_back(centre + glm::vec2{3.0F, d});
				}
			}
		}
		return obstacles;
	}

	// Whether `meters` lies on a face the mesh holds as a fordable channel's bed (its cover), which
	// tells a creek from open water and from plain ground.
	bool onFordFace(const NavigationSystem& sys, glm::vec2 meters) {
		const PatchableMesh& mesh = sys.navMesh();
		const std::int32_t					tri	 = mesh.locate((kLanding + meters).place());
		return tri >= 0 && nav::globe::isInFord(mesh, tri);
	}

	// What surrounds a mesh vertex: whether every live triangle round it is ground a wall may stand on
	// as it stands (clear, out of any ford), whether some are a ford and some not, and whether a side
	// through it is the mesh's edge.
	struct VertexSurround {
		bool any		  = false;
		bool allBuildable = true;
		bool anyFord	  = false;
		bool anyOutOfFord = false;
		bool onMeshEdge	  = false;

		[[nodiscard]] bool insideAmidBuildableGround() const { return any && allBuildable && !onMeshEdge; }
		[[nodiscard]] bool insideOnAFordsEdge() const { return anyFord && anyOutOfFord && !onMeshEdge; }
	};

	// Every vertex's VertexSurround, by vertex index, in one pass over the triangles.
	std::vector<VertexSurround> vertexSurrounds(const PatchableMesh& mesh) {
		std::vector<VertexSurround> out(mesh.vertices().size());
		for (std::int32_t t = 0; t < static_cast<std::int32_t>(mesh.triangles().size()); ++t) {
			if (!mesh.triangleLive(t)) {
				continue;
			}
			const geometry::nav::NavTriangle& tri		= mesh.triangles()[static_cast<std::size_t>(t)];
			const bool						  ford		= nav::globe::isInFord(mesh, t);
			const bool						  buildable = !ford && geometry::nav::terrainTraversable(tri);
			for (std::size_t corner = 0; corner < 3; ++corner) {
				VertexSurround& round = out[tri.v[corner]];
				round.any			  = true;
				round.allBuildable	  = round.allBuildable && buildable;
				round.anyFord		  = round.anyFord || ford;
				round.anyOutOfFord	  = round.anyOutOfFord || !ford;
				round.onMeshEdge	  = round.onMeshEdge || tri.neighbor[corner] < 0 || tri.neighbor[(corner + 2) % 3] < 0;
			}
		}
		return out;
	}

	// A side between two triangles whose ends are both inside the mesh amid ground a wall may stand on.
	std::optional<std::array<glm::vec2, 2>> interiorBuildableEdge(const PatchableMesh& mesh) {
		const std::vector<VertexSurround> surrounds = vertexSurrounds(mesh);
		for (std::int32_t t = 0; t < static_cast<std::int32_t>(mesh.triangles().size()); ++t) {
			if (!mesh.triangleLive(t)) {
				continue;
			}
			const geometry::nav::NavTriangle& tri = mesh.triangles()[static_cast<std::size_t>(t)];
			for (std::size_t e = 0; e < 3; ++e) {
				const std::uint32_t from = tri.v[e];
				const std::uint32_t to	 = tri.v[(e + 1) % 3];
				if (tri.neighbor[e] >= 0 && surrounds[from].insideAmidBuildableGround() && surrounds[to].insideAmidBuildableGround()) {
					return std::array<glm::vec2, 2>{metersOf(mesh.vertices()[from]), metersOf(mesh.vertices()[to])};
				}
			}
		}
		return std::nullopt;
	}

	// The first vertex whose surround passes `wanted`.
	template <typename Wanted> std::optional<glm::vec2> firstVertex(const PatchableMesh& mesh, const Wanted& wanted) {
		const std::vector<VertexSurround> surrounds = vertexSurrounds(mesh);
		for (std::size_t vertex = 0; vertex < surrounds.size(); ++vertex) {
			if (wanted(surrounds[vertex])) {
				return metersOf(mesh.vertices()[vertex]);
			}
		}
		return std::nullopt;
	}
} // namespace

// connected is "same label on meshed ground": true across open ground; false across water no meshed
// ground crosses, into a pocket placed obstacles seal for zero width, into a placed obstacle, and to
// a point off meshed ground.
TEST_F(NavigationSystemTest, ConnectedIsTheSameLabelOnMeshedGround) {
	registerObstacle("Test_NavConnectedObstacle", 0.6F);
	const glm::vec2 pocket{100.0F, 100.0F};
	WalkRig			rig(pocket);
	const std::vector<glm::vec2> obstacles = obstacleSquare(pocket);
	placeObstacles(rig.executor, "Test_NavConnectedObstacle", obstacles);
	const glm::vec2 walkedTo{400.0F, 400.0F};
	meshBand(rig.world, {pocket, walkedTo});
	settle(rig.nav);
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + pocket));
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + obstacles.front())) << "the square is in the mesh";
	const glm::vec2 open{80.0F, 100.0F};
	EXPECT_TRUE(rig.nav.connected(kLanding + open, fromLanding(120.0F, 90.0F)));
	EXPECT_TRUE(rig.nav.connected(kLanding + open, kLanding + walkedTo)) << "the ground walked to is meshed";
	EXPECT_FALSE(rig.nav.connected(kLanding + open, kLanding + pocket)) << "the square seals the pocket";
	EXPECT_FALSE(rig.nav.connected(kLanding + pocket, kLanding + open));
	EXPECT_TRUE(rig.nav.connected(kLanding + pocket, kLanding + (pocket + glm::vec2{1.0F, 1.0F})));
	EXPECT_FALSE(rig.nav.connected(kLanding + open, kLanding + obstacles.front())) << "a point in a placed obstacle has no label";
	EXPECT_FALSE(rig.nav.connected(kLanding + open, kLanding + kUnmeshed));
	EXPECT_FALSE(rig.nav.connected(kLanding + kUnmeshed, kLanding + open));

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(riverLand());
	wireEmptyPlacement(sys);
	meshAround(world, {100.0F, 256.0F}, 30.0F);
	meshBand(world, {{100.0F, 240.0F}, {300.0F, 100.0F}});
	settle(sys);
	const glm::vec2 north{100.0F, 250.0F};
	const glm::vec2 south{100.0F, 262.0F};
	ASSERT_TRUE(sys.isValidPosition(kLanding + north));
	ASSERT_TRUE(sys.isValidPosition(kLanding + south));
	ASSERT_FALSE(sys.isValidPosition(fromLanding(100.0F, 256.0F))) << "the river is in";
	EXPECT_FALSE(sys.connected(kLanding + north, kLanding + south)) << "no meshed ground crosses the river";
	EXPECT_TRUE(sys.connected(kLanding + north, fromLanding(300.0F, 100.0F)));
}

// A fordable creek is water a mover wades across and nothing is built on: it is in the mesh without
// blocking, and the footprint check refuses a footprint that touches it.
TEST_F(NavigationSystemTest, FordableCreekIsWalkableAndNotBuildable) {
	registerObstacle("Test_NavFordObstacle", 0.2F);
	const glm::vec2 inCreek{100.0F, 256.0F};
	const glm::vec2 underObstacle{110.0F, 256.0F};
	WalkRig			rig(inCreek, creekLand());
	placeObstacles(rig.executor, "Test_NavFordObstacle", {underObstacle});
	settle(rig.nav);
	const glm::vec2 north{100.0F, 250.0F};
	const glm::vec2 south{100.0F, 262.0F};

	EXPECT_TRUE(rig.nav.isValidPosition(kLanding + inCreek)) << "a mover stands in the creek";
	ASSERT_TRUE(onFordFace(rig.nav, inCreek)) << "the creek is a ford in the mesh";
	EXPECT_TRUE(rig.nav.connected(kLanding + north, kLanding + south));
	const std::optional<std::vector<glm::vec2>> route = routeBetween(rig.nav, north, south);
	ASSERT_TRUE(route.has_value());
	float length = 0.0F;
	for (std::size_t k = 1; k < route->size(); ++k) {
		length += glm::distance((*route)[k - 1], (*route)[k]);
	}
	EXPECT_LT(length, 12.5F) << "wading straight across, not around";

	const std::vector<glm::vec2> across{{98.0F, 254.0F}, {102.0F, 254.0F}, {102.0F, 258.0F}, {98.0F, 258.0F}};
	const std::vector<glm::vec2> beside{{98.0F, 244.0F}, {102.0F, 244.0F}, {102.0F, 248.0F}, {98.0F, 248.0F}};
	EXPECT_EQ(rig.nav.areaOnceCleared(test::pointsFromLanding(across)), Buildability::Unbuildable) << "a footprint across the creek is refused";
	EXPECT_FALSE(rig.nav.isAreaBuildableNow(test::pointsFromLanding(across)));
	EXPECT_FALSE(rig.nav.isPointBuildableOnceCleared(kLanding + inCreek));
	EXPECT_EQ(rig.nav.areaOnceCleared(test::pointsFromLanding(beside)), Buildability::Buildable);
	EXPECT_TRUE(rig.nav.isPointBuildableOnceCleared(kLanding + north));

	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + underObstacle)) << "the obstacle is in";
	EXPECT_FALSE(rig.nav.isPointBuildableOnceCleared(kLanding + underObstacle)) << "a creek under a placed obstacle is still a creek";
}

// The footprint check reads the mesh exactly, so a creek too narrow for any sampling pitch to be sure
// of still refuses a footprint it crosses, wherever it crosses it.
TEST_F(NavigationSystemTest, FootprintAcrossACreekNarrowerThanTheSampleStepIsRefused) {
	const glm::vec2 inCreek{100.0F, kThinCreekY};
	WalkRig			rig(inCreek, thinCreekLand());
	settle(rig.nav);
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + inCreek));
	ASSERT_TRUE(onFordFace(rig.nav, inCreek)) << "the creek is a ford in the mesh";
	ASSERT_FALSE(rig.nav.isPointBuildableOnceCleared(kLanding + inCreek)) << "the creek is in the mesh";
	for (const float half : {0.0F, 0.25F, 0.5F, 0.75F}) {
		for (const glm::vec2 corner : {glm::vec2{98.0F, 254.0F + half}, glm::vec2{98.0F + half, 254.0F}}) {
			const std::vector<glm::vec2> across{corner, corner + glm::vec2{4.0F, 0.0F}, corner + glm::vec2{4.0F, 4.0F}, corner + glm::vec2{0.0F, 4.0F}};
			EXPECT_EQ(rig.nav.areaOnceCleared(test::pointsFromLanding(across)), Buildability::Unbuildable) << "footprint from (" << corner.x << ", " << corner.y << ")";
			EXPECT_FALSE(rig.nav.isAreaBuildableNow(test::pointsFromLanding(across))) << "footprint from (" << corner.x << ", " << corner.y << ")";
		}
	}
	const std::vector<glm::vec2> beside{{98.0F, 250.0F}, {102.0F, 250.0F}, {102.0F, 254.0F}, {98.0F, 254.0F}};
	EXPECT_EQ(rig.nav.areaOnceCleared(test::pointsFromLanding(beside)), Buildability::Buildable);
	EXPECT_TRUE(rig.nav.isAreaBuildableNow(test::pointsFromLanding(beside)));
	const std::vector<glm::vec2> diagonal{{100.0F, 253.0F}, {103.0F, 256.0F}, {100.0F, 259.0F}, {97.0F, 256.0F}};
	EXPECT_EQ(rig.nav.areaOnceCleared(test::pointsFromLanding(diagonal)), Buildability::Unbuildable) << "a footprint turned 45 degrees";
}

// A wall chain's gate reads every mesh triangle each segment meets, so a creek narrower than any
// sampling pitch still refuses a line across it or ending in it, while the bank beside it is clear.
// Open water and ground that isn't meshed refuse a line too. A placed obstacle does not: a wall
// stands on its host foundation, which clears what is on it before anything is built.
TEST_F(NavigationSystemTest, LineBuildableOnceClearedRefusesACreekWaterAndUnmeshedGroundNotAnObstacle) {
	registerObstacle("Test_NavLineObstacle", 0.6F);
	const glm::vec2 inCreek{100.0F, kThinCreekY};
	const glm::vec2 obstacleAt{110.0F, 250.0F};
	WalkRig			rig(inCreek, thinCreekLand());
	placeObstacles(rig.executor, "Test_NavLineObstacle", {obstacleAt});
	settle(rig.nav);
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + inCreek)) << "a mover stands in the creek";
	ASSERT_TRUE(onFordFace(rig.nav, inCreek)) << "the creek is a ford in the mesh";
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + obstacleAt)) << "the obstacle is in";

	EXPECT_FALSE(rig.nav.isAreaBuildableNow(test::pointsFromLanding({inCreek})));
	EXPECT_TRUE(rig.nav.isAreaBuildableNow(test::pointsFromLanding({glm::vec2{100.0F, 250.0F}})));
	EXPECT_FALSE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({{100.0F, 254.0F}, {100.0F, 258.0F}}))) << "across the creek";
	EXPECT_FALSE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({{97.0F, 252.0F}, {100.0F, 252.0F}, inCreek}))) << "ending in it";
	EXPECT_TRUE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({{96.0F, 255.9F}, {104.0F, 255.9F}, {104.0F, 252.0F}}))) << "along its bank";
	EXPECT_TRUE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({{106.0F, 250.0F}, {114.0F, 250.0F}}))) << "through the obstacle";
	EXPECT_FALSE(rig.nav.isAreaBuildableNow(test::pointsFromLanding({{109.0F, 249.0F}, {111.0F, 249.0F}, {111.0F, 251.0F}, {109.0F, 251.0F}})))
		<< "furniture still takes the ground as it stands";
	EXPECT_FALSE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({{100.0F, 250.0F}, kUnmeshed}))) << "off the mesh";
	EXPECT_FALSE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({kUnmeshed})));

	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(riverLand());
	wireEmptyPlacement(sys);
	meshAround(world, {100.0F, 256.0F}, 30.0F);
	settle(sys);
	const glm::vec2 north{100.0F, 250.0F};
	const glm::vec2 south{100.0F, 262.0F};
	ASSERT_TRUE(sys.isValidPosition(kLanding + north));
	ASSERT_TRUE(sys.isValidPosition(kLanding + south));
	EXPECT_FALSE(sys.isLineBuildableOnceCleared(test::pointsFromLanding({north, south}))) << "across open water";
	EXPECT_TRUE(sys.isLineBuildableOnceCleared(test::pointsFromLanding({north, north + glm::vec2{5.0F, 0.0F}})));
}

// The line gate where a line meets the mesh's own sides and vertices exactly, read from the mesh. It
// checks every triangle a line meets, one it only touches included: so a line along a side or through
// a vertex amid dry ground is accepted, and one that only touches a ford's edge, or has no length in
// the ford, is refused. Per NavigationSystem.h it takes the terrain under placed obstacles, with any
// wall face open, and a foundation puts nothing in the mesh, so a line over a built foundation or
// across a built wall's face is accepted: a wall meeting a wall is ConstructionValidator's call.
TEST_F(NavigationSystemTest, LineBuildableOnceClearedOnTheMeshesOwnSidesAndVertices) {
	const glm::vec2 inCreek{100.0F, 256.0F};
	const glm::vec2 dry{100.0F, 246.0F};
	WalkRig			rig(inCreek, creekLand());
	buildWall(rig.cw, mm({96.0F, 250.0F}), mm({104.0F, 250.0F}));
	const construction::CommitResult foundation =
		rig.cw.commitFoundation(construction::test::landingFrame(), geometry::Ring{{106000, 244000}, {110000, 244000}, {110000, 248000}, {106000, 248000}}, "Wood");
	ASSERT_TRUE(foundation.ok());
	ASSERT_TRUE(rig.cw.setState(foundation.id, FoundationState::Built));
	settle(rig.nav);
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + inCreek));
	ASSERT_TRUE(onFordFace(rig.nav, inCreek));
	ASSERT_TRUE(wallAt(rig.nav, {100.0F, 250.0F})) << "the wall is in";
	const PatchableMesh& mesh = rig.nav.navMesh();

	const std::optional<std::array<glm::vec2, 2>> side = interiorBuildableEdge(mesh);
	ASSERT_TRUE(side.has_value()) << "no side inside the mesh amid dry ground";
	EXPECT_TRUE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({(*side)[0], (*side)[1]}))) << "along a side two triangles share";

	const std::optional<glm::vec2> vertex = firstVertex(mesh, [](const VertexSurround& round) { return round.insideAmidBuildableGround(); });
	ASSERT_TRUE(vertex.has_value());
	const glm::vec2 halfStep{0.05F, 0.03F};
	EXPECT_TRUE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({*vertex - halfStep, *vertex + halfStep}))) << "through a vertex";

	const std::optional<glm::vec2> fordEdge = firstVertex(mesh, [](const VertexSurround& round) { return round.insideOnAFordsEdge(); });
	ASSERT_TRUE(fordEdge.has_value()) << "no vertex inside the mesh on the ford's edge";
	const glm::vec2 onTheBank = *fordEdge + glm::vec2{0.0F, fordEdge->y < inCreek.y ? -0.05F : 0.05F};
	ASSERT_TRUE(rig.nav.isAreaBuildableNow(test::pointsFromLanding({onTheBank})));
	EXPECT_FALSE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({onTheBank, *fordEdge}))) << "ending on the ford's edge";

	EXPECT_FALSE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({inCreek, inCreek}))) << "no length, in the ford";
	EXPECT_TRUE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({dry, dry}))) << "no length, on dry ground";

	EXPECT_TRUE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({{107.0F, 245.0F}, {109.0F, 247.0F}}))) << "over a built foundation";
	EXPECT_TRUE(rig.nav.isLineBuildableOnceCleared(test::pointsFromLanding({{100.0F, 248.0F}, {100.0F, 252.0F}}))) << "across a built wall's face";
}

// The pair that defines the contract: through a gap narrower than a colonist, connected is true (zero
// width passes) and a colonist's route is no known way; a mover narrower than the gap routes.
TEST_F(NavigationSystemTest, GapNarrowerThanAColonistIsConnectedButHasNoRoute) {
	registerObstacle("Test_NavGapObstacle", 0.8F); // a metre apart, 0.4 m between the two beside the gap
	const glm::vec2 pocket{100.0F, 100.0F};
	WalkRig			rig(pocket);
	placeObstacles(rig.executor, "Test_NavGapObstacle", obstacleSquare(pocket, 0));
	settle(rig.nav);
	const glm::vec2 outside{110.0F, 100.0F};
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + pocket));
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + (pocket + glm::vec2{3.0F, 0.0F}))) << "the gap is open ground";
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + (pocket + glm::vec2{3.0F, 0.3F}))) << "0.4 m wide";
	EXPECT_TRUE(rig.nav.connected(kLanding + outside, kLanding + pocket));
	EXPECT_FALSE(routeBetween(rig.nav, outside, pocket).has_value()) << "a colonist got through the gap";
	EXPECT_TRUE(routeBetween(rig.nav, outside, pocket, {}, 0.1F).has_value()) << "a mover 0.2 m wide fits it";
}

// Two patches of mesh that do not touch are not connected; on the tick the ground between lands they
// are, and the epoch moves on that tick.
TEST_F(NavigationSystemTest, ConnectedJoinsOnTheTickTheGapIsMeshed) {
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	wireEmptyPlacement(sys);
	sys.setConstructionWorld(&cw);
	// Limits three ranges apart; the walker's limit from between overlaps both.
	constexpr float kRange = 40.0F;
	const glm::vec2 west{440.0F, 256.0F};
	const glm::vec2 east	= west + glm::vec2{3.0F * kRange, 0.0F};
	const glm::vec2 between = west + glm::vec2{1.5F * kRange, 0.0F};
	const EntityID	walker	= meshDisc(world, west, kRange);
	meshDisc(world, east, kRange);
	settle(sys);
	ASSERT_TRUE(sys.inSimArea(kLanding + west));
	ASSERT_TRUE(sys.inSimArea(kLanding + east));
	ASSERT_FALSE(sys.inSimArea(kLanding + between));
	EXPECT_FALSE(sys.connected(kLanding + west, kLanding + east));

	ecs::setPosition(world, walker, kLanding + between);
	std::uint64_t epoch	 = sys.connectivityEpoch();
	bool		  joined = false;
	for (int tick = 0; tick < 20 && !joined; ++tick) {
		step(world, sys);
		joined = sys.connected(kLanding + west, kLanding + east);
		EXPECT_EQ(joined, sys.inSimArea(kLanding + between)) << "tick " << tick;
		if (joined) {
			EXPECT_NE(sys.connectivityEpoch(), epoch) << "the epoch stayed on the tick the ground joined";
		}
		epoch = sys.connectivityEpoch();
	}
	EXPECT_TRUE(joined);
}

// A limit that is not urgent (a still mover's sight grows) with more placed obstacles than a tick's
// budget brings them in over several ticks ahead of its ground, hanging over unmeshed ground: they close
// nothing anyone can reach, so the epoch stays until the ground comes.
TEST_F(NavigationSystemTest, ObstaclesAheadOfTheirGroundLeaveTheEpoch) {
	registerObstacle("Test_NavEpochObstacle", 0.4F);
	WalkRig rig({10.0F, 10.0F});
	const glm::vec2		   far{200.0F, 10.0F};
	const float			   ringRadius = kSightBufferMeters + 0.5F * kSightGrowthShortOfUrgent;
	const std::size_t	   count	  = 2 * kBudget.obstacles + 1;
	std::vector<glm::vec2> obstacles; // on a circle past the mover's first limit
	for (std::size_t k = 0; k < count; ++k) {
		const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(k) / static_cast<float>(count);
		obstacles.push_back(far + ringRadius * glm::vec2{std::cos(angle), std::sin(angle)});
	}
	const glm::vec2 groundPast = far + glm::vec2{ringRadius + 0.25F * kSightGrowthShortOfUrgent, 0.0F};
	placeObstacles(rig.executor, "Test_NavEpochObstacle", obstacles);
	const EntityID mover = meshDisc(rig.world, far, kSightBufferMeters);
	settle(rig.nav);
	ASSERT_FALSE(rig.nav.inSimArea(kLanding + groundPast));
	const std::uint64_t before = rig.nav.connectivityEpoch();
	rig.world.getComponent<Memory>(mover)->sightRadius += kSightGrowthShortOfUrgent;
	int hanging = 0;
	for (int tick = 0; tick < 10 && !rig.nav.inSimArea(kLanding + groundPast); ++tick) {
		step(rig.world, rig.nav);
		if (!rig.nav.inSimArea(kLanding + groundPast)) {
			++hanging;
			EXPECT_EQ(rig.nav.connectivityEpoch(), before) << "tick " << tick;
		}
	}
	ASSERT_TRUE(rig.nav.inSimArea(kLanding + groundPast));
	EXPECT_GE(hanging, 2) << "the obstacles came in over ticks ahead of the ground";
	for (const glm::vec2 t : obstacles) {
		EXPECT_TRUE(obstacleMeshed(rig.nav, t)) << "the obstacle at (" << t.x << ", " << t.y << ")";
	}
}

// Building and the landing read the ground beneath a placed obstacle: buildable on land, and water
// still where the obstacle stands in water.
TEST_F(NavigationSystemTest, BuildingReadsTheGroundBeneathAPlacedObstacle) {
	registerObstacle("Test_NavWaterObstacle", 0.4F);
	const glm::vec2 inWater{40.0F, 40.0F};
	const glm::vec2 onLand{20.0F, 40.0F};
	WalkRig			rig(inWater, pondLand());
	placeObstacles(rig.executor, "Test_NavWaterObstacle", {inWater, onLand});
	settle(rig.nav);
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + onLand)) << "the obstacle is in";
	const PatchableMesh& mesh = rig.nav.navMesh();
	ASSERT_EQ(mesh.triangles()[static_cast<std::size_t>(mesh.locate((kLanding + inWater).place()))].faceBlocker, nav::kProvenancePlaced)
		<< "the obstacle's face, not the water's, is on top";
	EXPECT_TRUE(rig.nav.isPointBuildableOnceCleared(kLanding + onLand));
	EXPECT_TRUE(isNear(rig.nav.nearestTerrainWalkablePoint(kLanding + onLand).value(), onLand));
	EXPECT_FALSE(rig.nav.isPointBuildableOnceCleared(kLanding + inWater)) << "water under a placed obstacle is still water";
	EXPECT_FALSE(isNear(rig.nav.nearestTerrainWalkablePoint(kLanding + inWater).value(), inWater));
}

// A target ringed by placed obstacles has nowhere to stand beside it: standPointsBeside says so rather
// than offer a point inside a neighbour. A lone one has a stand point.
TEST_F(NavigationSystemTest, StandPointBesideARingedTargetIsNone) {
	registerObstacle("Test_NavRingedTarget", 0.3F);
	const glm::vec2		   target{20.0F, 20.0F};
	const glm::vec2		   lone{30.0F, 20.0F};
	WalkRig				   rig(target);
	std::vector<glm::vec2> obstacles = obstacleRing(target, 0.9F);
	obstacles.insert(obstacles.end(), {target, lone});
	placeObstacles(rig.executor, "Test_NavRingedTarget", obstacles);
	settle(rig.nav);
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + target)) << "the target is in";
	EXPECT_TRUE(rig.nav.standPointsBeside(kLanding + target, fromLanding(10.0F, 20.0F), kAgentRadius).empty());
	const std::optional<glm::vec2> beside = test::metersFromLanding(rig.nav.standPointsBeside(kLanding + lone, fromLanding(10.0F, 20.0F), kAgentRadius).nearest());
	ASSERT_TRUE(beside.has_value());
	EXPECT_TRUE(rig.nav.isValidPosition(kLanding + *beside));
}

// Whether there is a spot to work a target from is kept between asks. It follows the obstacles round the target and the
// target itself as they are felled, before the patch that takes each out and after it, the walls beside it as they go up
// and come down, and the ground as it is meshed.
TEST_F(NavigationSystemTest, WhetherATargetHasAStandPointFollowsTheObstaclesAndTheWalls) {
	registerObstacle("Test_NavKeptStand", 0.3F);
	const glm::vec2				 ringed{20.0F, 20.0F};
	const glm::vec2				 floorAt{28.0F, 20.0F};
	const glm::vec2				 from{10.0F, 20.0F};
	WalkRig						 rig(ringed);
	std::vector<glm::vec2>		 obstacles = obstacleRing(ringed, 0.7F); // no ground left between them and the target
	obstacles.insert(obstacles.begin(), ringed);
	placeObstacles(rig.executor, "Test_NavKeptStand", obstacles);
	settle(rig.nav);
	const auto stands = [&](glm::vec2 target) {
		const bool kept = rig.nav.hasStandPointOn(rig.nav.componentAt(kLanding + from), kLanding + target, kAgentRadius);
		EXPECT_EQ(kept, !rig.nav.standPointsBeside(kLanding + target, kLanding + from, kAgentRadius).empty());
		return kept;
	};
	EXPECT_FALSE(stands(ringed));
	for (const glm::vec2 felled : obstacles) {
		stands(ringed);
		const world::WorldPoint at = kLanding + felled;
		ASSERT_TRUE(rig.executor.removeEntity(at.chunk(), at, "Test_NavKeptStand"));
		rig.nav.update(0.016F);
		stands(ringed);
		settle(rig.nav);
	}
	EXPECT_TRUE(stands(ringed));
	EXPECT_FALSE(rig.nav.hasStandPointOn(geometry::nav::kNoComponent, kLanding + ringed, kAgentRadius));

	EXPECT_TRUE(stands(floorAt));
	buildWall(rig.cw, {26000, 19650}, {30000, 19650});
	const SegmentId north = buildWall(rig.cw, {26000, 20350}, {30000, 20350});
	stands(floorAt);
	settle(rig.nav);
	EXPECT_FALSE(stands(floorAt)) << "his disc doesn't fit between them";
	ASSERT_TRUE(rig.cw.removeSegment(north));
	settle(rig.nav);
	EXPECT_TRUE(stands(floorAt));

	const glm::vec2 meshedLater{100.0F, 20.0F};
	EXPECT_FALSE(stands(meshedLater));
	meshDisc(rig.world, {75.0F, 20.0F}, 50.0F);
	settle(rig.nav);
	EXPECT_TRUE(stands(meshedLater));
}

namespace {
	// Whether the straight line from `a` to `b` passes through the solid body of a wall of half thickness `half` along
	// the x axis at `wallY` from `fromX` to `toX`, flat at both (free) ends, open over each of `doors` (x ranges). Sampled
	// finely: the test's own reading, apart from the code's.
	bool lineThroughWall(glm::vec2 a, glm::vec2 b, float wallY, float fromX, float toX, float half,
						 const std::vector<std::pair<float, float>>& doors = {}) {
		constexpr int kSamples = 4000;
		for (int i = 0; i <= kSamples; ++i) {
			const glm::vec2 p	   = a + (b - a) * (static_cast<float>(i) / kSamples);
			const bool		inDoor = std::any_of(doors.begin(), doors.end(), [&](const auto& door) { return p.x >= door.first && p.x <= door.second; });
			if (!inDoor && p.x >= fromX && p.x <= toX && std::abs(p.y - wallY) < half - 0.001F) {
				return true;
			}
		}
		return false;
	}
} // namespace

// Floor 5 cm off a built wall's face with a placed obstacle 0.3 m off it (its edge 0.6 m from the wall's centre line
// here, 0.3 m wide each side): pushing the disc clear of the wall pushes it into the obstacle, and nowhere within a
// disc's width on the target's side holds it, so there is no stand point.
TEST_F(NavigationSystemTest, FloorBetweenAWallAndANearPlacedObstacleHasNoStandPoint) {
	registerObstacle("Test_NavObstacleNearAWall", 0.3F);
	const glm::vec2 target{20.0F, 20.0F + 0.10F + 0.05F};
	const glm::vec2 obstacleAt{20.0F, 20.70F};
	WalkRig			rig(target);
	buildWall(rig.cw, {17000, 20000}, {23000, 20000});
	placeObstacles(rig.executor, "Test_NavObstacleNearAWall", {obstacleAt});
	settle(rig.nav);
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + obstacleAt)) << "the obstacle is in";
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + target)) << "the target is floor";
	EXPECT_TRUE(rig.nav.standPointsBeside(kLanding + target, fromLanding(20.0F, 25.0F), kAgentRadius).empty());
}

// A placed obstacle whose edge is 0.15 m off a built wall's face, and one with a neighbour on the side it is asked from:
// worked from where the disc fits, on the obstacle's side of the wall, wherever it is asked from (WOR-1259). One in a gap
// between two walls that holds no disc has no stand point.
TEST_F(NavigationSystemTest, APlacedObstacleByAWallIsWorkedFromItsOwnSideWhereTheDiscFits) {
	registerObstacle("Test_NavObstacleAgainstAWall", 0.3F);
	const glm::vec2 byWall{20.0F, 20.0F + 0.10F + 0.15F + 0.3F};
	const glm::vec2 crowded{20.0F, 28.0F};
	const glm::vec2 inGap{30.0F, 20.0F + 0.10F + 0.15F + 0.3F};
	WalkRig			rig(byWall);
	buildWall(rig.cw, {17000, 20000}, {33000, 20000});
	buildWall(rig.cw, {27000, 20750}, {33000, 20750});
	placeObstacles(rig.executor, "Test_NavObstacleAgainstAWall", {byWall, crowded, crowded + glm::vec2{0.0F, -1.2F}, inGap});
	settle(rig.nav);
	for (const glm::vec2 target : {byWall, crowded}) {
		ASSERT_FALSE(rig.nav.isValidPosition(kLanding + target)) << "the obstacle is in";
		for (int k = 0; k < 16; ++k) {
			const float					 angle	= 6.2831853F * static_cast<float>(k) / 16.0F;
			const glm::vec2				 from	= target + 5.0F * glm::vec2{std::cos(angle), std::sin(angle)};
			const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + target, kLanding + from, kAgentRadius));
			ASSERT_EQ(stands.size(), 1U) << "from (" << from.x << ", " << from.y << ")";
			EXPECT_TRUE(rig.nav.discFitsAt(kLanding + stands[0], kAgentRadius))
				<< "from (" << from.x << ", " << from.y << ") at (" << stands[0].x << ", " << stands[0].y << ")";
			EXPECT_FALSE(lineThroughWall(target, stands[0], 20.0F, 17.0F, 33.0F, 0.10F)) << "from (" << from.x << ", " << from.y << ")";
			EXPECT_LT(glm::distance(stands[0], target), 1.7F) << "beside it";
		}
	}
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + inGap)) << "the obstacle is in";
	EXPECT_TRUE(rig.nav.standPointsBeside(kLanding + inGap, fromLanding(30.0F, 25.0F), kAgentRadius).empty());
	EXPECT_FALSE(rig.nav.hasStandPointOn(rig.nav.componentAt(fromLanding(30.0F, 25.0F)), kLanding + inGap, kAgentRadius));
}

// A long placed obstacle in a narrow room, every spot a disc out from its farthest corner past the walls: worked from
// beside either of its long sides, in the room, wherever it is asked from, so a colonist on either side of it, whom it keeps
// from the other, has a way there (WOR-1259). In a room too narrow for the disc beside it there is
// no stand point.
TEST_F(NavigationSystemTest, ALongPlacedObstacleInANarrowRoomIsWorkedFromBesideItsLongSide) {
	AssetDefinition obstacle;
	obstacle.defName = "Test_NavLongObstacle";
	obstacle.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {5.0F, 0.3F}});
	AssetRegistry::Get().registerTestDefinition(obstacle);
	const glm::vec2 roomy{20.0F, 20.0F};
	const glm::vec2 tight{20.0F, 30.0F};
	WalkRig			rig(roomy);
	const auto		buildRoom = [&](glm::vec2 middle, float halfWide) {
		 const auto corner = [&](float x, float y) { return Vec2i64{std::llround((middle.x + x) * 1000.0F), std::llround((middle.y + y) * 1000.0F)}; };
		 buildWall(rig.cw, corner(-5.15F, -halfWide), corner(5.15F, -halfWide));
		 buildWall(rig.cw, corner(5.15F, -halfWide), corner(5.15F, halfWide));
		 buildWall(rig.cw, corner(5.15F, halfWide), corner(-5.15F, halfWide));
		 buildWall(rig.cw, corner(-5.15F, halfWide), corner(-5.15F, -halfWide));
	};
	buildRoom(roomy, 1.1F);
	buildRoom(tight, 0.8F);
	placeObstacles(rig.executor, "Test_NavLongObstacle", {roomy, tight});
	settle(rig.nav);
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + roomy)) << "the obstacle is in";
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + tight)) << "the obstacle is in";
	for (const glm::vec2 from : {roomy + glm::vec2{0.0F, 0.65F}, roomy + glm::vec2{0.0F, -5.0F}, roomy + glm::vec2{-8.0F, 0.0F}}) {
		const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + roomy, kLanding + from, kAgentRadius));
		ASSERT_EQ(stands.size(), 2U) << "from (" << from.x << ", " << from.y << ")";
		EXPECT_LT((stands[0].y - roomy.y) * (stands[1].y - roomy.y), 0.0F) << "one each side";
		EXPECT_LE(glm::distance(stands[0], from), glm::distance(stands[1], from));
		for (const glm::vec2 stand : stands) {
			EXPECT_TRUE(rig.nav.discFitsAt(kLanding + stand, kAgentRadius));
			const glm::vec2 off = glm::abs(stand - roomy);
			EXPECT_LT(off.x, 5.05F) << "in the room";
			EXPECT_LT(off.y, 1.0F) << "in the room";
			EXPECT_GE(off.y, 0.3F + kAgentRadius) << "beside a long side";
		}
	}
	for (const float side : {-0.65F, 0.65F}) {
		const glm::vec2 from = roomy + glm::vec2{2.0F, side};
		EXPECT_FALSE(routeBetween(rig.nav, from, roomy + glm::vec2{2.0F, -side}).has_value()) << "the obstacle parts the room";
		const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + roomy, kLanding + from, kAgentRadius));
		EXPECT_TRUE(routeBetween(rig.nav, from, stands[0]).has_value()) << "from side " << side;
	}
	EXPECT_TRUE(rig.nav.hasStandPointOn(rig.nav.componentAt(kLanding + (roomy + glm::vec2{0.0F, 0.65F})), kLanding + roomy, kAgentRadius));
	EXPECT_TRUE(rig.nav.standPointsBeside(kLanding + tight, fromLanding(20.0F, 36.0F), kAgentRadius).empty());
}

// A target in water is worked from the ground nearest it, on its side of every wall: a wall along the shore leaves no
// stand point behind it (WOR-1259).
TEST_F(NavigationSystemTest, ATargetInWaterIsWorkedFromTheNearestGround) {
	const float shoreX = kPond.x - kPondShoreMeters;
	WalkRig		rig(kPond, pondLand());
	settle(rig.nav);
	for (const float out : {0.5F, 5.0F}) {
		const glm::vec2 target{shoreX + out, kPond.y};
		ASSERT_FALSE(rig.nav.isOnMesh(kLanding + target)) << "in the water";
		const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + target, fromLanding(20.0F, 40.0F), kAgentRadius));
		ASSERT_EQ(stands.size(), 1U) << out << " m out";
		EXPECT_TRUE(rig.nav.discFitsAt(kLanding + stands[0], kAgentRadius));
		EXPECT_LT(stands[0].x, shoreX);
		EXPECT_LE(glm::distance(stands[0], target), out + 2.0F * kAgentRadius + 0.05F) << "at the shore";
	}

	const auto shoreMm = static_cast<std::int64_t>(std::llround(shoreX * 1000.0F));
	buildWall(rig.cw, {shoreMm - 250, 35000}, {shoreMm - 250, 45000});
	settle(rig.nav);
	EXPECT_TRUE(rig.nav.standPointsBeside(kLanding + glm::vec2{shoreX + 0.5F, kPond.y}, fromLanding(20.0F, 40.0F), kAgentRadius).empty());
}

// A move order clicked inside a placed obstacle by a wall goes to the obstacle's side of the wall, though ground past the
// wall is nearer the click (WOR-1259). Once that side is a closed room he goes as near the click as he can walk, as for one
// clicked on the room's floor (WOR-1870).
TEST_F(NavigationSystemTest, AMoveOrderInAPlacedObstacleStaysOnItsSideOfTheWall) {
	registerObstacle("Test_NavClickedObstacle", 0.5F);
	const glm::vec2 obstacleAt{20.0F, 20.0F + 0.10F + 0.02F + 0.5F};
	const glm::vec2 clicked{20.0F, 20.0F + 0.10F + 0.05F};
	WalkRig			rig(obstacleAt);
	buildWall(rig.cw, {17000, 20000}, {23000, 20000});
	placeObstacles(rig.executor, "Test_NavClickedObstacle", {obstacleAt});
	settle(rig.nav);
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + clicked)) << "the click is in the obstacle";
	const std::optional<glm::vec2> anySide = test::metersFromLanding(rig.nav.nearestPathablePoint(kLanding + clicked, kAgentRadius));
	ASSERT_TRUE(anySide.has_value());
	ASSERT_LT(anySide->y, 20.0F) << "test setup: the nearest ground of all is past the wall";

	const auto expectOnItsSide = [&](glm::vec2 from) {
		const std::optional<world::WorldPoint> goal = rig.nav.moveOrderPoint(kLanding + clicked, kLanding + from, kAgentRadius);
		ASSERT_TRUE(goal.has_value());
		EXPECT_TRUE(rig.nav.discFitsAt(*goal, kAgentRadius));
		EXPECT_GT(test::metersFromLanding(goal)->y, 20.0F) << "on the click's side of the wall";
		EXPECT_LT(glm::distance(*test::metersFromLanding(goal), clicked), 2.0F);
	};
	expectOnItsSide({20.0F, 15.0F});
	expectOnItsSide({20.0F, 25.0F});
	expectOnItsSide(obstacleAt); // he stands in it himself

	buildWall(rig.cw, {17000, 20000}, {17000, 26000});
	buildWall(rig.cw, {23000, 20000}, {23000, 26000});
	buildWall(rig.cw, {17000, 26000}, {23000, 26000});
	settle(rig.nav);
	expectOnItsSide({21.0F, 24.0F});
	const std::optional<glm::vec2> outside = test::metersFromLanding(rig.nav.moveOrderPoint(kLanding + clicked, fromLanding(20.0F, 15.0F), kAgentRadius));
	ASSERT_TRUE(outside.has_value());
	EXPECT_LT(glm::distance(*outside, *anySide), 0.05F) << "right across the wall from the click";
	const glm::vec2 inRoom{21.5F, 24.0F};
	EXPECT_EQ(rig.nav.moveOrderPoint(kLanding + inRoom, fromLanding(21.0F, 25.0F), kAgentRadius), std::optional<world::WorldPoint>(kLanding + inRoom));
	const std::optional<glm::vec2> beside = test::metersFromLanding(rig.nav.moveOrderPoint(kLanding + inRoom, fromLanding(20.0F, 15.0F), kAgentRadius));
	ASSERT_TRUE(beside.has_value());
	EXPECT_LT(glm::distance(*beside, {23.0F + 0.10F + kAgentRadius, inRoom.y}), 0.1F) << "past the wall nearest the click";
	EXPECT_TRUE(routeBetween(rig.nav, {20.0F, 15.0F}, *beside).has_value());
	EXPECT_FALSE(rig.nav.moveOrderPoint(kLanding + kUnmeshed, fromLanding(20.0F, 15.0F), kAgentRadius).has_value()) << "off the mesh";
}

// What he can walk to is his own: by his width, the walls and doors he knows of, and the locks. In a room with one door, the
// order goes to the click wherever a route would, and past the wall nearest the click where none would.
TEST_F(NavigationSystemTest, AMoveOrderGoesAsNearAsTheMoverHimselfCanWalk) {
	DoorRig			rig;
	const EntityID	colonist = rig.world.createEntity();
	const glm::vec2 clicked{1.0F, 1.0F};
	const glm::vec2 pastTheWestWall{-0.10F - kAgentRadius, 1.0F};
	const auto		goalWith = [&](const geometry::nav::BeliefFilter& belief, float radius = kAgentRadius) {
		const std::optional<world::WorldPoint> goal = rig.nav.moveOrderPoint(kLanding + clicked, kLanding + kOutside, radius, belief, colonist);
		EXPECT_TRUE(goal.has_value());
		return test::metersFromLanding(goal).value_or(glm::vec2{1000.0F});
	};
	const std::unordered_set<std::uint64_t> walls = allSegmentIds(rig.cw);
	const std::unordered_set<std::uint64_t> noDoors;
	const std::unordered_set<std::uint64_t> noWalls;
	const std::unordered_set<std::uint64_t> theDoor{rig.door};
	const auto isClick = [&clicked](glm::vec2 goal) { return glm::distance(goal, clicked) < 0.01F; };

	EXPECT_TRUE(isClick(goalWith({})));
	EXPECT_TRUE(isClick(goalWith({&walls, &theDoor})));
	EXPECT_TRUE(isClick(goalWith({&noWalls, &noDoors}))) << "walls he hasn't seen are no reason to stop short";
	EXPECT_FALSE(isClick(goalWith({&walls, &noDoors}))) << "a door he hasn't seen";
	constexpr float kTooWide = 0.6F;
	ASSERT_FALSE(routeBetween(rig.nav, kOutside, clicked, {}, kTooWide).has_value()) << "test setup: wider than the door";
	EXPECT_FALSE(isClick(goalWith({}, kTooWide)));

	rig.set(DoorSetting::LockedClosed);
	const glm::vec2 goal = goalWith({&walls, &theDoor});
	// The click is as far from the north wall as from the west one.
	const glm::vec2 pastTheNorthWall{pastTheWestWall.y, pastTheWestWall.x};
	EXPECT_LT(std::min(glm::distance(goal, pastTheWestWall), glm::distance(goal, pastTheNorthWall)), 0.1F) << goal.x << ", " << goal.y;
	const std::optional<world::WorldPoint> again = rig.nav.moveOrderPoint(kLanding + clicked, kLanding + goal, kAgentRadius, {&walls, &theDoor}, colonist);
	EXPECT_LT(glm::distance(test::metersFromLanding(again).value_or(goal), goal), 0.01F) << "from there, he is as near as he gets";
	const glm::vec2 pressedToTheWall = goal + glm::normalize(clicked - goal) * 0.05F;
	EXPECT_FALSE(rig.nav.moveOrderPoint(kLanding + clicked, kLanding + pressedToTheWall, kAgentRadius, {&walls, &theDoor}, colonist).has_value())
		<< "and he is not sent farther off";

	rig.set(DoorSetting::Ordinary);
	EXPECT_TRUE(isClick(goalWith({&walls, &theDoor})));
}

// Where the ground nearest a closed room isn't his to go to (unseen), he goes to the nearest that is, out in the open too.
TEST_F(NavigationSystemTest, AMoveOrderStopsAtTheNearestPointOfTheGroundHeMayGoTo) {
	DoorRig rig;
	rig.set(DoorSetting::LockedClosed);
	struct Edge {
		glm::vec2 clicked;
		glm::vec2 from;
		float	  meters; // of the edge from the click
		float	  heading; // from the click square to the edge, before the slant
		float	  deep; // how far past the edge he may go
	};
	constexpr float kAnyDepth = 1000.0F;
	for (const Edge& edge : {
			 Edge{{1.0F, 1.0F}, {12.0F, -5.0F}, 10.0F, 0.0F, kAnyDepth}, Edge{{1.0F, 1.0F}, {12.0F, -5.0F}, 10.0F, 0.0F, 0.2F},
			 Edge{{0.25F, 1.0F}, {-8.0F, 1.0F}, 0.9F, std::numbers::pi_v<float>, kAnyDepth}
		 }) {
		for (const float slant : {0.0F, 0.2F, 0.4F, 0.6F}) {
			SCOPED_TRACE(std::to_string(edge.meters) + " m off, " + std::to_string(edge.deep) + " m deep, slant " + std::to_string(slant));
			const world::WorldPoint clicked = kLanding + edge.clicked;
			const glm::vec2			inward{std::cos(edge.heading + slant), std::sin(edge.heading + slant)};
			const auto				isMayGo = [&](world::WorldPoint point) {
				 const float past = glm::dot(world::offset(clicked, point), inward) - edge.meters;
				 return past > 0.0F && past < edge.deep;
			};
			const std::optional<world::WorldPoint> goal =
				rig.nav.moveOrderPoint(clicked, kLanding + edge.from, kAgentRadius, {}, kInvalidEntity, isMayGo);
			ASSERT_TRUE(goal.has_value());
			EXPECT_TRUE(isMayGo(*goal));
			EXPECT_LT(world::distanceMeters(clicked, *goal), edge.meters + 0.1);
		}
	}
}

// A move order clicked on a river goes to the bank he is on, though the other is nearer the click (WOR-1259), and one on the
// ground across it goes there too (WOR-1870).
TEST_F(NavigationSystemTest, AMoveOrderOnARiverStaysOnHisBank) {
	WalkRig rig({100.0F, 256.0F}, riverLand());
	settle(rig.nav);
	const glm::vec2 north{100.0F, 246.0F};
	const glm::vec2 south{100.0F, 266.0F};
	ASSERT_FALSE(rig.nav.connected(kLanding + north, kLanding + south));
	for (const glm::vec2 from : {north, south}) {
		const std::optional<world::WorldPoint> goal = rig.nav.moveOrderPoint(kLanding + (north + south - from), kLanding + from, kAgentRadius);
		ASSERT_TRUE(goal.has_value());
		EXPECT_TRUE(rig.nav.connected(*goal, kLanding + from)) << "on his bank";
		EXPECT_LT(glm::length(world::offset(fromLanding(100.0F, 256.0F), *goal)), 6.0F) << "at the water";
	}
	for (const float y : {254.5F, 257.5F}) {
		const world::WorldPoint clicked = fromLanding(100.0F, y);
		ASSERT_FALSE(rig.nav.isValidPosition(clicked)) << "the click is in the river";
		for (const glm::vec2 from : {north, south}) {
			const std::optional<world::WorldPoint> goal = rig.nav.moveOrderPoint(clicked, kLanding + from, kAgentRadius);
			ASSERT_TRUE(goal.has_value());
			EXPECT_TRUE(rig.nav.connected(*goal, kLanding + from)) << "on his bank";
			EXPECT_TRUE(rig.nav.discFitsAt(*goal, kAgentRadius));
			EXPECT_LT(glm::length(world::offset(clicked, *goal)), 6.0F) << "at the water";
		}
	}
}

// The same with the obstacle far enough off the wall for the disc to stand between them: a stand point on the
// target's side, clear of both.
TEST_F(NavigationSystemTest, FloorBetweenAWallAndAFarPlacedObstacleIsStoodBetweenThem) {
	registerObstacle("Test_NavObstacleOffAWall", 0.3F);
	const glm::vec2 target{20.0F, 20.0F + 0.10F + 0.05F};
	const glm::vec2 obstacleAt{20.0F, 21.20F};
	WalkRig			rig(target);
	buildWall(rig.cw, {17000, 20000}, {23000, 20000});
	placeObstacles(rig.executor, "Test_NavObstacleOffAWall", {obstacleAt});
	settle(rig.nav);
	ASSERT_FALSE(rig.nav.isValidPosition(kLanding + obstacleAt)) << "the obstacle is in";
	const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + target, fromLanding(20.0F, 25.0F), kAgentRadius));
	ASSERT_EQ(stands.size(), 1U);
	EXPECT_TRUE(rig.nav.discFitsAt(kLanding + stands[0], kAgentRadius));
	EXPECT_GE(stands[0].y - 20.0F, 0.10F + kAgentRadius) << "on the target's side, clear of the wall";
	EXPECT_LT(glm::distance(stands[0], target), 2.0F * kAgentRadius);
}

// Floor 2.5 cm off a wall's face 10 cm from its free end, with placed obstacles over the ground on its side: the
// nearest points the disc fits are round the wall's end, reached by lines that cross the centre line past the end
// but clip the corner of its flat cap. The target is never worked through the wall's body, and no other point
// within reach is clear, so it has no stand point.
TEST_F(NavigationSystemTest, AStandPointRoundAWallsEndIsNotReachedThroughItsCorner) {
	registerObstacle("Test_NavObstacleOverAWallEnd", 0.3F);
	const glm::vec2 target{19.90F, 20.0F + 0.10F + 0.025F};
	WalkRig			rig(target);
	buildWall(rig.cw, {17000, 20000}, {20000, 20000});
	placeObstacles(rig.executor, "Test_NavObstacleOverAWallEnd", {{19.6F, 20.85F}, {20.65F, 20.45F}});
	settle(rig.nav);
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + target)) << "the target is floor";
	const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + target, fromLanding(19.0F, 25.0F), kAgentRadius));
	EXPECT_TRUE(stands.empty()) << "the only points within reach are round the end, through its corner";
	if (!stands.empty()) {
		EXPECT_FALSE(lineThroughWall(target, stands[0], 20.0F, 17.0F, 20.0F, 0.10F))
			<< "reached through the wall at (" << stands[0].x << ", " << stands[0].y << ")";
		EXPECT_TRUE(rig.nav.discFitsAt(kLanding + stands[0], kAgentRadius));
	}
}

// Floor beside a door's jamb, 3 cm off the wall's face, with a placed obstacle over the ground on its side and the
// doorway's mouth: the nearest points the disc fits are past the wall, such as (20.15, 23.93), reached by lines that
// cross its centre line inside the door's span but cut the jamb. None is taken, so it has no stand point.
TEST_F(NavigationSystemTest, AStandPointThroughADoorwayIsNotReachedThroughItsJamb) {
	registerObstacle("Test_NavObstacleByAJamb", 0.45F);
	const glm::vec2 target{20.6F, 24.0F + 0.10F + 0.03F};
	WalkRig			rig(target);
	const SegmentId wall = buildWall(rig.cw, {17000, 24000}, {23000, 24000});
	const auto		door = rig.cw.addOpening(wall, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_TRUE(rig.cw.setOpeningState(door, FoundationState::Built));
	placeObstacles(rig.executor, "Test_NavObstacleByAJamb", {{20.5F, 24.75F}});
	settle(rig.nav);
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + target)) << "the target is floor";
	const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + target, fromLanding(20.6F, 28.0F), kAgentRadius));
	EXPECT_TRUE(stands.empty()) << "the only points within reach are past the wall, through the jamb";
	if (!stands.empty()) {
		EXPECT_FALSE(lineThroughWall(target, stands[0], 24.0F, 17.0F, 23.0F, 0.10F, {{19.55F, 20.45F}}))
			<< "reached through the jamb at (" << stands[0].x << ", " << stands[0].y << ")";
		EXPECT_GT(stands[0].y, 24.0F) << "on the target's side";
	}
}

// With nothing else in the way, floor on a door's threshold, in its mouth, beside its jamb, and past the wall's free
// end each still gets a stand point, reached through no part of the wall.
TEST_F(NavigationSystemTest, FloorByADoorAndAWallsEndStillHasAStandPoint) {
	const glm::vec2 threshold{20.0F, 24.0F};
	WalkRig			rig(threshold);
	const SegmentId wall = buildWall(rig.cw, {17000, 24000}, {23000, 24000});
	const auto		door = rig.cw.addOpening(wall, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_TRUE(rig.cw.setOpeningState(door, FoundationState::Built));
	settle(rig.nav);
	for (const glm::vec2 target : {threshold, glm::vec2{20.0F, 24.13F}, glm::vec2{20.6F, 24.13F}, glm::vec2{19.4F, 23.87F},
								   glm::vec2{23.0F + 0.15F, 24.0F}, glm::vec2{23.0F + 0.05F, 24.0F + 0.13F}}) {
		const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + target, fromLanding(20.0F, 28.0F), kAgentRadius));
		ASSERT_EQ(stands.size(), 1U) << "at (" << target.x << ", " << target.y << ")";
		EXPECT_FALSE(lineThroughWall(target, stands[0], 24.0F, 17.0F, 23.0F, 0.10F, {{19.55F, 20.45F}}))
			<< "at (" << target.x << ", " << target.y << ")";
		EXPECT_TRUE(rig.nav.discFitsAt(kLanding + stands[0], kAgentRadius)) << "at (" << target.x << ", " << target.y << ")";
	}
}

// Floor just inside a doorway's mouth with a placed obstacle over it: the disc is pushed down through the open door
// to the far side, by a line inside the door's span that meets neither jamb, and that stand point is taken.
TEST_F(NavigationSystemTest, AStandPointThroughAnOpenDoorwayIsTaken) {
	registerObstacle("Test_NavObstacleOverADoorway", 0.25F);
	const glm::vec2 target{20.0F, 24.0F + 0.13F};
	WalkRig			rig(target);
	const SegmentId wall = buildWall(rig.cw, {17000, 24000}, {23000, 24000});
	const auto		door = rig.cw.addOpening(wall, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_TRUE(rig.cw.setOpeningState(door, FoundationState::Built));
	placeObstacles(rig.executor, "Test_NavObstacleOverADoorway", {{20.0F, 24.55F}});
	settle(rig.nav);
	ASSERT_TRUE(rig.nav.isValidPosition(kLanding + target)) << "the target is floor";
	const std::vector<glm::vec2> stands = standsFromLanding(rig.nav.standPointsBeside(kLanding + target, fromLanding(20.0F, 28.0F), kAgentRadius));
	ASSERT_EQ(stands.size(), 1U);
	EXPECT_LT(stands[0].y, 24.0F) << "past the wall, through the door";
	EXPECT_LT(std::abs(stands[0].x - 20.0F), 0.45F) << "in the doorway";
	EXPECT_FALSE(lineThroughWall(target, stands[0], 24.0F, 17.0F, 23.0F, 0.10F, {{19.55F, 20.45F}}));

	// Locked, it is wall: nobody works the target through it, and a job on the door itself is done from beside it, on either
	// side. An ordinary door is worked from its doorway.
	const glm::vec2 inDoorway{17.9F, 24.0F};
	const auto		other = rig.cw.addOpening(wall, 0.15F, "Door", "Wood", "Regular");
	ASSERT_NE(other, kInvalidOpening);
	ASSERT_TRUE(rig.cw.setOpeningState(other, FoundationState::Built));
	settle(rig.nav);
	const auto standsFor = [&rig](glm::vec2 at) {
		return standsFromLanding(rig.nav.standPointsBeside(kLanding + at, fromLanding(20.0F, 28.0F), kAgentRadius));
	};
	const auto label = rig.nav.componentAt(fromLanding(20.0F, 28.0F));
	for (const DoorSetting setting : {DoorSetting::Ordinary, DoorSetting::LockedClosed, DoorSetting::Ordinary}) {
		SCOPED_TRACE(static_cast<int>(setting));
		const bool isLocked = setting == DoorSetting::LockedClosed;
		rig.cw.setDoorSetting(door, setting);
		rig.cw.setDoorSetting(other, setting);
		rig.nav.update(0.016F);
		const std::vector<glm::vec2> beyond = standsFor(target);
		EXPECT_EQ(std::ranges::any_of(beyond, [](glm::vec2 stand) { return stand.y < 24.0F; }), !isLocked);
		EXPECT_EQ(rig.nav.hasStandPointOn(label, kLanding + target, kAgentRadius), !beyond.empty()) << "the kept answer";
		const std::vector<glm::vec2> atTheDoor = standsFor(inDoorway);
		if (isLocked) {
			ASSERT_EQ(atTheDoor.size(), 2U);
			EXPECT_LT((atTheDoor[0].y - 24.0F) * (atTheDoor[1].y - 24.0F), 0.0F);
		} else {
			ASSERT_EQ(atTheDoor.size(), 1U);
			EXPECT_TRUE(isNear(kLanding + atTheDoor[0], inDoorway));
		}
	}
}

// Where no ground is meshed nothing is valid, before any mesh and off the meshed ground after.
TEST_F(NavigationSystemTest, NoMeshedGroundIsNeverValid) {
	WalkRig						 rig({10.0F, 10.0F});
	const std::vector<glm::vec2> square{kUnmeshed, kUnmeshed + glm::vec2{1.0F, 0.0F}, kUnmeshed + glm::vec2{1.0F, 1.0F}, kUnmeshed + glm::vec2{0.0F, 1.0F}};
	const auto					 nothingValid = [&](const NavigationSystem& nav) {
		  EXPECT_FALSE(nav.isValidPosition(kLanding + kUnmeshed));
		  EXPECT_FALSE(nav.isPointBuildableOnceCleared(kLanding + kUnmeshed));
		  EXPECT_EQ(nav.areaOnceCleared(test::pointsFromLanding(square)), Buildability::NotMeshed);
		  EXPECT_TRUE(nav.standPointsBeside(kLanding + kUnmeshed, kLanding + kUnmeshed, kAgentRadius).empty());
		  EXPECT_FALSE(nav.nearestPathablePoint(kLanding + kUnmeshed).has_value());
		  EXPECT_FALSE(nav.nearestPathablePoint(kLanding + kUnmeshed, kAgentRadius).has_value());
		  EXPECT_FALSE(nav.nearestTerrainWalkablePoint(kLanding + kUnmeshed).has_value());
		  EXPECT_FALSE(nav.connected(kLanding + kUnmeshed, kLanding + kUnmeshed));
	};
	nothingValid(rig.nav);
	settle(rig.nav);
	ASSERT_TRUE(rig.nav.isValidPosition(fromLanding(10.0F, 10.0F)));
	nothingValid(rig.nav);
}

namespace {
	// The long walk's route, and trunks scattered beside it, none within 1.5 m of it, a forest the walk
	// passes through without stepping round anything.
	const std::vector<glm::vec2> kLongWalk = {{200.0F, 200.0F}, {330.0F, 210.0F}, {350.0F, 320.0F}, {240.0F, 360.0F}, {260.0F, 480.0F}, {420.0F, 470.0F}};

	std::vector<std::pair<std::string, glm::vec2>> trunksBesideTheLongWalk() {
		std::mt19937						  random(31);
		std::uniform_real_distribution<float> coordinate(150.0F, 530.0F);
		std::vector<std::pair<std::string, glm::vec2>> trunks;
		while (trunks.size() < 1600) {
			const glm::vec2 at{coordinate(random), coordinate(random)};
			bool			clear = true;
			for (std::size_t leg = 0; leg + 1 < kLongWalk.size() && clear; ++leg) {
				const glm::vec2 along = kLongWalk[leg + 1] - kLongWalk[leg];
				const float		t	  = std::clamp(glm::dot(at - kLongWalk[leg], along) / glm::dot(along, along), 0.0F, 1.0F);
				clear				  = glm::distance(at, kLongWalk[leg] + t * along) > 1.5F;
			}
			if (clear) {
				trunks.push_back({kSightTrunk, at});
			}
		}
		return trunks;
	}
} // namespace

// The seen record on a long walk with the real nav mesh under it (player-visibility.md 3.1): every
// seen point sampled round the walker is on meshed ground, and no seen point within the drawn radius of
// his walk so far stops being seen, so no ground goes from bright to black (the rim past it is WOR-1926);
// on open ground, and through a forest whose forest depth puts him on legs (sight-softening.md 6.2).
class SeenRecordOnALongWalk : public NavigationSystemTest, public ::testing::WithParamInterface<bool> {};

TEST_P(SeenRecordOnALongWalk, StaysOnTheMesh) {
	const bool forest = GetParam();
	registerSightBodies();
	PlacementExecutor					executor(AssetRegistry::Get());
	placeMixed(executor, forest ? trunksBesideTheLongWalk() : std::vector<std::pair<std::string, glm::vec2>>{});
	ConstructionWorld cw;
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	NavigationSystem& sys = world.registerSystem<NavigationSystem>();
	sys.setGround(openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	world.registerSystem<VisionSystem>();
	PlayerVisibilitySystem& visibility = world.registerSystem<PlayerVisibilitySystem>();
	world.registerSystem<MovementSystem>();
	world.registerSystem<PhysicsSystem>();

	const std::vector<glm::vec2>& waypoints = kLongWalk;
	const EntityID				  walker	= addColonist(world, waypoints.front(), "Walker");
	world.addComponent<Memory>(walker, Memory{});
	world.addComponent<Velocity>(walker, Velocity{});
	world.addComponent<MovementTarget>(walker, MovementTarget{kLanding + waypoints.back(), 8.0F, true});
	NavPath route;
	route.waypoints = test::pointsFromLanding(waypoints);
	route.current	= 1;
	route.valid		= true;
	world.addComponent<NavPath>(walker, std::move(route));

	std::mt19937						  random(23);
	std::uniform_real_distribution<float> unit(-1.0F, 1.0F);
	std::vector<glm::vec2>				  seenPoints;
	std::vector<glm::vec2>				  walked;
	const std::int64_t					  sightMm	  = std::llround(world.getComponent<Memory>(walker)->sightRadius * 1000.0F);
	const float							  drawnRadius = static_cast<float>(vision::drawnVisibleRadiusMm(sightMm)) / 1000.0F;
	int									  frame		  = 0;
	int									  legFrames	  = 0;
	const VisionSystem&					  vision	= *world.tryGetSystem<VisionSystem>();
	for (; frame < 6000 && world.getComponent<MovementTarget>(walker)->active; ++frame) {
		world.update(0.016F);
		const std::optional<VisionSystem::SightShape> shape = vision.sightShape(walker);
		legFrames += shape.has_value() && shape->path == VisionSystem::SightPath::Leg ? 1 : 0;
		if (frame % 10 != 0) {
			continue;
		}
		const glm::vec2 at = world::offset(kLanding, world.getComponent<ecs::Location>(walker)->point);
		walked.push_back(at);
		for (int sample = 0; sample < 24; ++sample) {
			const float		offsetX = unit(random) * 40.0F;
			const float		offsetY = unit(random) * 40.0F;
			const glm::vec2 point	= at + glm::vec2{offsetX, offsetY};
			if (visibility.isSeen(kLanding + point)) {
				ASSERT_TRUE(sys.inSimArea(kLanding + point)) << "frame " << frame << ": (" << point.x << ", " << point.y << ") seen off the mesh";
				if (std::ranges::any_of(walked, [&](glm::vec2 stood) { return glm::distance(stood, point) <= drawnRadius; })) {
					seenPoints.push_back(point);
				}
			}
		}
		for (const glm::vec2 point : seenPoints) {
			ASSERT_TRUE(visibility.isSeen(kLanding + point)) << "frame " << frame << ": (" << point.x << ", " << point.y << ") lost";
		}
	}
	ASSERT_FALSE(world.getComponent<MovementTarget>(walker)->active) << "he did not finish the walk in " << frame << " frames";
	EXPECT_LT(glm::distance(world::offset(kLanding, world.getComponent<ecs::Location>(walker)->point), waypoints.back()), 1.0F);
	EXPECT_EQ(legFrames > 0, forest) << "forest depth, and only forest depth, puts him on legs";
	world.destroyEntity(walker);
	world.update(0.016F);
	for (int tick = 0; tick < 100 && visibility.seenArea().shapesPending() > 0; ++tick) {
		world.update(0.016F);
	}
	EXPECT_EQ(visibility.seenArea().shapesPending(), 0U);
	EXPECT_GT(visibility.seenArea().ringsRegistered(), 4U) << "one leg at least for each straight stretch";
	EXPECT_GT(seenPoints.size(), 1000U);
	for (const glm::vec2 point : seenPoints) {
		EXPECT_TRUE(visibility.isSeen(kLanding + point)) << "(" << point.x << ", " << point.y << ") lost once committed";
	}
	for (float x = 150.0F; x <= 470.0F; x += 4.0F) {
		for (float y = 150.0F; y <= 530.0F; y += 4.0F) {
			if (visibility.isSeen(kLanding + glm::vec2{x, y})) {
				EXPECT_TRUE(sys.inSimArea(fromLanding(x, y))) << "(" << x << ", " << y << ") seen off the mesh";
			}
		}
	}
	expectMeshValid(sys);
}

INSTANTIATE_TEST_SUITE_P(OpenAndForest, SeenRecordOnALongWalk, ::testing::Values(false, true), [](const ::testing::TestParamInfo<bool>& info) {
	return std::string(info.param ? "Forest" : "Open");
});
