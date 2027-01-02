#include "VisionSystem.h"

#include "DoorSystem.h"
#include "MovementSystem.h"
#include "NavigationSystem.h"
#include "OpenLand.test.h"
#include "PhysicsSystem.h"
#include "TimeSystem.h"

#include "../AnimalKeys.test.h"
#include "../ColonyMembership.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Packaged.h"
#include "../components/Transform.h"


#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <construction/OpaqueOpenings.test.h>
#include <construction/OpeningGeometry.h>
#include <predicates/Predicates.h>
#include <visibility/SightClip.h>
#include <visibility/SightPolygon.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>

#include <numbers>
#include <unordered_map>
#include <vector>

#include <glm/vec2.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <set>
#include <string>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>
#include <ticks/Tick.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

using namespace ecs;
using assets::AssetRegistry;
using assets::CapabilityType;
using assets::ConstructionRegistry;
using assets::PlacedEntity;
using assets::PlacementExecutor;
using assets::SpatialIndex;
using world::ChunkCoordinate;
using construction::ConstructionWorld;
using construction::FoundationState;
using construction::kInvalidFoundation;
using construction::kInvalidOpening;
using construction::OpeningId;
using construction::SegmentCommitResult;
using construction::SegmentId;
using construction::test::loadWithOpaqueOpenings;
using geometry::Vec2i64;

namespace {

	std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	// Build a built wall segment (every created sub-segment marked Built).
	SegmentId buildWall(ConstructionWorld& cw, Vec2i64 a, Vec2i64 b, const std::string& thickness = "Standard") {
		SegmentCommitResult r = cw.commitSegment(construction::test::landingFrame(), a, b, "Wood", thickness, kInvalidFoundation, cw.version());
		EXPECT_TRUE(r.ok());
		for (SegmentId id : r.createdSegments) {
			cw.setSegmentState(id, FoundationState::Built);
		}
		return r.id;
	}

	// Add a BUILT opening at parameter t.
	OpeningId addBuiltOpening(ConstructionWorld& cw, SegmentId seg, float t, const std::string& type) {
		OpeningId op = cw.addOpening(seg, t, type, "Wood", "Regular");
		EXPECT_NE(op, kInvalidOpening);
		EXPECT_TRUE(cw.setOpeningState(op, FoundationState::Built));
		return op;
	}

	// A discoverable target def: synthetic, with a non-zero capability so
	// rememberWorldEntity actually stores it (mask 0 is dropped as decorative).
	constexpr const char* kTargetDefName = "Test_VisionTarget";

	// An observer colonist at `where` and a target entity at `target`, both ECS
	// entities so pass 2 (pure ECS Appearance scan) exercises them with no
	// PlacementExecutor wired. Returns the observer's id.
	EntityID spawnObserver(World& world, glm::vec2 where) {
		EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + where);
		world.addComponent<Memory>(e, Memory{});
		world.getComponent<Memory>(e)->owner = e;
		return e;
	}

	EntityID spawnTarget(World& world, glm::vec2 at) {
		EntityID e = world.createEntity();
		ecs::setPosition(world, e, kLanding + at);
		Appearance ap;
		ap.defName = kTargetDefName;
		world.addComponent<Appearance>(e, ap);
		return e;
	}

	// A colonist-like mover: Location + AgentRadius (navigation's mover), an Appearance of the mover def,
	// and its own Memory, so it looks back.
	constexpr const char* kMoverDefName = "Test_VisionMover";

	EntityID spawnMover(World& world, glm::vec2 where) {
		const EntityID mover = spawnObserver(world, where);
		Appearance	   appearance;
		appearance.defName = kMoverDefName;
		world.addComponent<Appearance>(mover, appearance);
		world.addComponent<AgentRadius>(mover, AgentRadius{});
		return mover;
	}

	const KnownDynamicEntity* sightingOf(World& world, EntityID observer, EntityID mover) {
		const Memory* memory = world.getComponent<Memory>(observer);
		const auto	  found = memory->knownDynamicEntities.find(mover);
		return found == memory->knownDynamicEntities.end() ? nullptr : &found->second;
	}

	// Did the observer's Memory record the target's def at `at`?
	bool remembers(World& world, EntityID observer, glm::vec2 at) {
		const Memory* mem = world.getComponent<Memory>(observer);
		const uint32_t id = assets::AssetRegistry::Get().getDefNameId(kTargetDefName);
		return mem != nullptr && id != 0 && mem->knowsWorldEntity(kLanding + at, id);
	}

	// A minimal pass-1 placement setup: a PlacementExecutor holding one index per chunk with a placed
	// `kTargetDefName` entity at each of `positions`. Built without world-gen by stuffing a SpatialIndex into the
	// executor via storeChunkResult (synthetic def => no resource init).
	void placeTargets(PlacementExecutor& executor, const std::vector<glm::vec2>& positions) {
		std::unordered_map<ChunkCoordinate, assets::AsyncChunkPlacementResult> byChunk;
		for (const glm::vec2 at : positions) {
			const ChunkCoordinate coord = (kLanding + glm::vec2(at.x, at.y)).chunk();
			assets::AsyncChunkPlacementResult& result = byChunk.try_emplace(coord, assets::AsyncChunkPlacementResult{.coord = coord}).first->second;
			PlacedEntity placed;
			placed.defName = kTargetDefName;
			placed.offset = assets::ChunkOffset::of(kLanding + at);
			result.spatialIndex.insert(placed);
		}
		for (auto& [coord, result] : byChunk) {
			executor.storeChunkResult(std::move(result));
		}
	}

	class VisionSystemTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder()));
			auto& reg = AssetRegistry::Get();
			reg.clearDefinitions();
			// A synthetic discoverable def with one capability so memory keeps it.
			reg.registerSyntheticDefinition(
				kTargetDefName, static_cast<uint16_t>(1u << static_cast<size_t>(CapabilityType::Edible)));
			ASSERT_NE(reg.getDefNameId(kTargetDefName), 0u) << "target def must get a non-zero id";
			// Movers have no capabilities, like the colonist def.
			reg.registerSyntheticDefinition(kMoverDefName, 0);
			ASSERT_NE(reg.getDefNameId(kMoverDefName), 0u) << "mover def must get a non-zero id";
		}
		void TearDown() override {
			ConstructionRegistry::Get().clear();
			AssetRegistry::Get().clearDefinitions();
		}
	};

	// Drive a single immediate vision tick (interval 1 so update() never throttles).
	void tick(VisionSystem& sys) {
		sys.setUpdateInterval(1);
		sys.update(0.0F);
	}

	// A wall 3 m long at x = 1.5, with a door in its middle, at y = 1.5, that stops sight while it is shut. The doors are
	// seen to before anybody looks.
	class SolidDoorTest : public VisionSystemTest {
	  protected:
		static constexpr float	   kFrame = 1.0F / 60.0F;
		static constexpr glm::vec2 kWest{0.5F, 1.5F};
		static constexpr glm::vec2 kDoorway{1.5F, 1.5F};
		static constexpr glm::vec2 kEast{2.5F, 1.5F};

		void SetUp() override {
			VisionSystemTest::SetUp();
			ASSERT_TRUE(loadWithOpaqueOpenings());
			wall = buildWall(walls, {1500, 0}, {1500, 3000});
			door = addBuiltOpening(walls, wall, 0.5F, "SolidDoor");
			doors.setConstructionWorld(&walls);
			vision.setConstructionWorld(&walls);
			vision.setUpdateInterval(1);
		}

		// Opens the door, or shuts it, at the next frame, whoever is about.
		void turn(OpeningId which, bool open) {
			ASSERT_TRUE(walls.setDoorSetting(which, open ? construction::DoorSetting::AlwaysOpen : construction::DoorSetting::LockedClosed));
			world.update(kFrame);
			ASSERT_EQ(isOpen(which), open);
		}
		[[nodiscard]] bool isOpen(OpeningId which) const { return doors.stateOf(which).value().isOpen; }

		ConstructionWorld walls;
		World			  world;
		TimeSystem&		  time = world.registerSystem<TimeSystem>(testPlanetClock());
		DoorSystem&		  doors = world.registerSystem<DoorSystem>();
		VisionSystem&	  vision = world.registerSystem<VisionSystem>();
		SegmentId		  wall = construction::kInvalidSegment;
		OpeningId		  door = kInvalidOpening;
	};

} // namespace

// --- Outdoor fast path -------------------------------------------------------

// No construction world wired: a target inside the sight radius is remembered,
// exactly as before walls existed. The occlusion gate must add no regression on
// the common outdoor path.
TEST_F(VisionSystemTest, OutdoorTargetRememberedNoWorld) {
	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();

	EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	const glm::vec2 targetPos{3.0F, 0.0F};
	spawnTarget(world, targetPos);

	tick(sys);

	EXPECT_TRUE(remembers(world, observer, targetPos));
	// No occluders anywhere => no polygon ever built (pure fast path).
	EXPECT_EQ(sys.polygonBuildCount(), 0u);
}

// Asleep he takes nothing in and misses nothing that goes, and what he knew he keeps; awake, he sees what has changed.
TEST_F(VisionSystemTest, ASleeperSeesNothingUntilHeWakes) {
	World				world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&		sys = world.registerSystem<VisionSystem>();
	PlacementExecutor	executor(AssetRegistry::Get());
	const glm::vec2		known{3.0F, 0.0F};
	const glm::vec2		later{0.0F, 3.0F};
	// A thing is missed only on ground whose chunk is placed, and more than one chunk may meet here.
	for (const ChunkCoordinate& chunk : world::test::chunksAround(kLanding.chunk(), 1)) {
		executor.storeChunkResult(assets::AsyncChunkPlacementResult{.coord = chunk});
	}
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);
	const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	const EntityID thing = spawnTarget(world, known);
	tick(sys);
	ASSERT_TRUE(remembers(world, observer, known));
	ASSERT_TRUE(sys.sightShape(observer).has_value());

	const ActionValues sleep{.asleep = true};
	Action			   sleeping;
	sleeping.values = &sleep;
	world.addComponent<Action>(observer, sleeping);
	world.destroyEntity(thing);
	spawnTarget(world, later);
	tick(sys);
	EXPECT_FALSE(sys.sightShape(observer).has_value());
	EXPECT_FALSE(sys.sightBodies(observer).has_value());
	EXPECT_TRUE(remembers(world, observer, known));
	EXPECT_FALSE(remembers(world, observer, later));

	world.getComponent<Action>(observer)->clear();
	tick(sys);
	EXPECT_TRUE(sys.sightShape(observer).has_value());
	EXPECT_FALSE(remembers(world, observer, known));
	EXPECT_TRUE(remembers(world, observer, later));
}

// A construction world with no walls is still the fast path: empty occluder set.
TEST_F(VisionSystemTest, OutdoorTargetRememberedEmptyWorld) {
	ConstructionWorld cw; // no segments

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	const glm::vec2 targetPos{3.0F, 0.0F};
	spawnTarget(world, targetPos);

	tick(sys);

	EXPECT_TRUE(remembers(world, observer, targetPos));
	EXPECT_EQ(sys.polygonBuildCount(), 0u);
}

// --- Occlusion (headline behavior) -------------------------------------------

// Observer and target on opposite sides of a solid built wall: the target is
// hidden and NOT remembered.
TEST_F(VisionSystemTest, SolidWallHidesTarget) {
	ConstructionWorld cw;
	buildWall(cw, {1500, 0}, {1500, 3000}); // vertical wall at x=1.5m, y in [0,3]

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F}); // west of wall
	const glm::vec2 targetPos{2.5F, 1.5F};					// east of wall, directly behind
	spawnTarget(world, targetPos);

	tick(sys);

	EXPECT_FALSE(remembers(world, observer, targetPos)) << "wall must block sight to the target";
	EXPECT_GT(sys.polygonBuildCount(), 0u) << "an occluder in range should force a polygon build";
}

// Same wall, but the target is on the SAME side as the observer (not behind it):
// it is visible and remembered.
TEST_F(VisionSystemTest, TargetOnSameSideIsVisible) {
	ConstructionWorld cw;
	buildWall(cw, {1500, 0}, {1500, 3000});

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F});
	const glm::vec2 targetPos{0.8F, 1.5F}; // west of wall, same side as observer
	spawnTarget(world, targetPos);

	tick(sys);

	EXPECT_TRUE(remembers(world, observer, targetPos));
}

// Indoors the polygon is built a rebuild step past sight, and what vision decides with it is held to
// the sight polygon round where the observer stands, the forest shape of equal ranges, as outdoors: a
// target just inside the 64-gon's flat (29.963 m out) in a direction between two of its rim vertices
// is seen, one 0.3 m past sight is not though the polygon covers it, and after a move short of the
// rebuild step the sight polygon moves with him.
TEST_F(VisionSystemTest, IndoorSightEndsAtTheSightPolygon) {
	// West, half a side past rim vertex 32 (which lies along -x).
	const float		angle = 3.14159265F * (1.0F + 1.0F / 64.0F);
	const glm::vec2 heading{std::cos(angle), std::sin(angle)};
	const glm::vec2 observerPos{0.5F, 1.5F};
	auto seenAt = [&](float distance, glm::vec2 standAfter) {
		ConstructionWorld construction;
		buildWall(construction, {1500, 0}, {1500, 3000});
		World		  world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& vision = world.registerSystem<VisionSystem>();
		vision.setConstructionWorld(&construction);
		const EntityID  observer = spawnObserver(world, observerPos);
		tick(vision);
		EXPECT_EQ(vision.polygonBuildCount(), 1u);
		const glm::vec2 targetPos = observerPos + heading * distance;
		const geometry::Ring& polygon = *vision.sightShape(observer)->polygon;
		EXPECT_NE(geometry::pointInPolygon(vision.sightShape(observer)->eye->millimeters(kLanding + targetPos), polygon), geometry::PointInPolygon::Outside)
			<< "the polygon reaches past sight";
		ecs::setPosition(world, observer, kLanding + standAfter);
		spawnTarget(world, targetPos);
		tick(vision);
		EXPECT_EQ(vision.polygonBuildCount(), 1u) << "no rebuild";
		return remembers(world, observer, targetPos);
	};
	EXPECT_TRUE(seenAt(29.95F, observerPos)) << "inside the 64-gon's flat";
	EXPECT_FALSE(seenAt(29.985F, observerPos)) << "inside the circle, past the 64-gon's flat";
	EXPECT_FALSE(seenAt(30.3F, observerPos)) << "sight plus 0.3 m: in the polygon, out of sight";
	EXPECT_TRUE(seenAt(30.3F, observerPos + heading * 0.4F)) << "0.4 m on, within sight of where he stands";
	EXPECT_FALSE(seenAt(29.9F, observerPos - heading * 0.4F)) << "0.4 m back, out of sight of where he stands";
}

// A wall whose near end is in sight is seen; one reached only by the polygon's extra step is not.
TEST_F(VisionSystemTest, WallPastSightIsNotSeenThoughThePolygonReachesIt) {
	ConstructionWorld cw;
	const SegmentId nearWall = buildWall(cw, {1500, 0}, {1500, 3000});
	const SegmentId farWall  = buildWall(cw, {-30300, -2000}, {-30300, 2000});

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);
	const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	tick(sys);

	const Memory* mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	EXPECT_TRUE(mem->knowsSegment(nearWall));
	EXPECT_FALSE(mem->knowsSegment(farWall)) << "0.3 m past sight";
	const auto shape = sys.sightShape(observer);
	ASSERT_TRUE(shape.has_value());
	EXPECT_EQ(*shape->segmentsSeen, std::vector<SegmentId>{nearWall});
}

// The polygon is built from the walls a rebuild step past sight, so a move short of the step
// that brings a target behind such a wall into sight leaves it hidden.
TEST_F(VisionSystemTest, WallPastSightHidesWhatAMoveBringsIntoSight) {
	ConstructionWorld cw;
	buildWall(cw, {1500, 0}, {1500, 3000});
	buildWall(cw, {-30200, -2000}, {-30200, 2000});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);
	const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	tick(sys);
	ASSERT_EQ(sys.polygonBuildCount(), 1u);

	ecs::setPosition(world, observer, fromLanding(-0.4F, 0.0F));
	const glm::vec2 targetPos{-30.38F, 0.0F};
	spawnTarget(world, targetPos);
	tick(sys);
	EXPECT_EQ(sys.polygonBuildCount(), 1u) << "no rebuild";
	EXPECT_FALSE(remembers(world, observer, targetPos)) << "29.98 m off, behind the wall";
}

// Demolishing the wall (demote to Blueprint) bumps the version: the next tick
// rebuilds against an empty occluder set, the observer drops to the fast path,
// and the previously hidden target becomes remembered.
TEST_F(VisionSystemTest, RemovingWallRevealsTarget) {
	ConstructionWorld cw;
	SegmentId wall = buildWall(cw, {1500, 0}, {1500, 3000});

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F});
	const glm::vec2 targetPos{2.5F, 1.5F};
	spawnTarget(world, targetPos);

	tick(sys);
	ASSERT_FALSE(remembers(world, observer, targetPos)) << "precondition: wall hides target";

	// Demote the wall to Blueprint: a non-Built segment contributes no occluder.
	const std::uint64_t before = cw.version();
	ASSERT_TRUE(cw.setSegmentState(wall, FoundationState::Blueprint));
	ASSERT_NE(cw.version(), before);

	tick(sys);
	EXPECT_TRUE(remembers(world, observer, targetPos)) << "removing the wall must reveal the target";
}

// --- Windows and doors -------------------------------------------------------

// A built wall with a window between observer and target, the target straight through it: the target is visible and
// remembered.
TEST_F(VisionSystemTest, TargetVisibleThroughAWindow) {
	ConstructionWorld cw;
	SegmentId wall = buildWall(cw, {1500, 0}, {1500, 3000}); // vertical wall, y in [0,3]
	addBuiltOpening(cw, wall, 0.5F, "Window");				 // gap centered at y=1.5m

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F}); // aligned with the window's center
	const glm::vec2 targetPos{2.5F, 1.5F};					// straight through the gap
	spawnTarget(world, targetPos);

	tick(sys);

	EXPECT_TRUE(remembers(world, observer, targetPos)) << "target should be visible through the window";
}

// The same wall, but the target sits behind the SOLID flank (not aligned with
// the gap): it stays hidden.
TEST_F(VisionSystemTest, TargetBehindSolidFlankHidden) {
	ConstructionWorld cw;
	SegmentId wall = buildWall(cw, {1500, 0}, {1500, 3000});
	addBuiltOpening(cw, wall, 0.5F, "Window"); // gap centered at y=1.5m

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F});
	const glm::vec2 targetPos{2.5F, 0.3F}; // behind the lower solid flank, off the gap
	spawnTarget(world, targetPos);

	tick(sys);

	EXPECT_FALSE(remembers(world, observer, targetPos)) << "solid flank must still block sight";
}

TEST_F(SolidDoorTest, HidesWhatIsBehindItUntilItOpens) {
	const EntityID observer = spawnObserver(world, kWest);
	spawnTarget(world, kEast);
	const glm::vec2 behindTheFlank{2.5F, 0.3F};
	spawnTarget(world, behindTheFlank);
	world.update(kFrame);
	const Memory& memory = *world.getComponent<Memory>(observer);
	EXPECT_FALSE(remembers(world, observer, kEast));
	EXPECT_TRUE(memory.knowsSegment(wall));
	EXPECT_TRUE(memory.knowsOpening(door)) << "shut, by its own face";
	EXPECT_EQ(*vision.sightShape(observer)->openingsSeen, std::vector<OpeningId>{door});

	turn(door, true);
	EXPECT_TRUE(remembers(world, observer, kEast));
	EXPECT_FALSE(remembers(world, observer, behindTheFlank));
	EXPECT_EQ(*vision.sightShape(observer)->openingsSeen, std::vector<OpeningId>{door}) << "still followed";

	turn(door, false);
	EXPECT_FALSE(vision.sightShape(observer)->holds(kLanding + kWest, kLanding + kEast));
	EXPECT_EQ(*vision.sightShape(observer)->openingsSeen, std::vector<OpeningId>{door}) << "still followed";
}

// Seen from so far along the wall that every ray through the gap ends on its far jamb: open by its mouth, shut by its face.
TEST_F(SolidDoorTest, IsRememberedSeenSteeplyOpenOrShut) {
	const SegmentId longWall = buildWall(walls, {21'500, 0}, {21'500, 6000});
	const OpeningId steep = addBuiltOpening(walls, longWall, 0.5F, "SolidDoor");
	for (const bool open : {true, false}) {
		turn(steep, open);
		const EntityID observer = spawnObserver(world, {21.2F, 0.3F});
		world.update(kFrame);
		EXPECT_TRUE(world.getComponent<Memory>(observer)->knowsSegment(longWall));
		EXPECT_TRUE(world.getComponent<Memory>(observer)->knowsOpening(steep)) << (open ? "open" : "shut");
	}
}

// Whoever is in the doorway holds it open and sees both rooms.
TEST_F(SolidDoorTest, FromInTheDoorwayBothSidesAreSeen) {
	const EntityID observer = spawnMover(world, kDoorway);
	spawnTarget(world, kWest);
	spawnTarget(world, kEast);
	world.update(kFrame);
	ASSERT_TRUE(isOpen(door));
	EXPECT_TRUE(remembers(world, observer, kWest));
	EXPECT_TRUE(remembers(world, observer, kEast));
}

// One who falls asleep while his look at a door waits its turn doesn't take it.
TEST_F(SolidDoorTest, ASleeperInACrowdTakesNoLook) {
	constexpr std::uint32_t kInterval = 5;
	std::vector<EntityID>	observers;
	for (std::size_t index = 0; index <= VisionSystem::kDoorLooksPerUpdate; ++index) {
		observers.push_back(spawnObserver(world, {1.0F - (0.1F * static_cast<float>(index)), 1.5F}));
	}
	world.update(kFrame);
	world.update(kFrame);
	vision.setUpdateInterval(kInterval);
	ASSERT_TRUE(walls.setDoorSetting(door, construction::DoorSetting::AlwaysOpen));
	for (std::uint32_t frame = 0; frame < kInterval; ++frame) {
		world.update(kFrame);
	}
	const std::uint64_t builds = vision.polygonBuildCount();
	const ActionValues	sleep{.asleep = true};
	Action				sleeping;
	sleeping.values = &sleep;
	world.addComponent<Action>(observers.back(), sleeping);
	world.update(kFrame);
	EXPECT_EQ(vision.polygonBuildCount(), builds);
	EXPECT_FALSE(vision.sightShape(observers.back()).has_value());
	EXPECT_TRUE(vision.sightShape(observers.front()).has_value());
}

// A door that turns asks a look of those whose look met it, and of nobody else; the walls are as they were.
TEST_F(SolidDoorTest, OnlyThoseWhoseLookMetItLookAgain) {
	// Behind a wall of his own, within reach of the door.
	buildWall(walls, {-3000, -10'000}, {-3000, 13'000});
	const EntityID sees = spawnObserver(world, kWest);
	const EntityID hidden = spawnObserver(world, {-6.0F, 1.5F});
	world.update(kFrame);
	world.update(kFrame);
	const std::uint64_t builds = vision.polygonBuildCount();
	const std::uint64_t seesBefore = vision.sightShape(sees)->buildRevision;
	const std::uint64_t hiddenBefore = vision.sightShape(hidden)->buildRevision;
	const std::uint64_t generation = vision.walls().generation();
	const std::uint64_t version = walls.version();

	turn(door, true);
	EXPECT_EQ(vision.polygonBuildCount(), builds + 1);
	EXPECT_EQ(vision.sightShape(sees)->buildRevision, seesBefore + 1);
	world.update(kFrame);
	EXPECT_EQ(vision.polygonBuildCount(), builds + 1) << "once";
	turn(door, false);
	EXPECT_EQ(vision.polygonBuildCount(), builds + 2);
	EXPECT_EQ(vision.sightShape(sees)->buildRevision, seesBefore + 2);
	EXPECT_EQ(vision.sightShape(hidden)->buildRevision, hiddenBefore);
	EXPECT_EQ(vision.walls().generation(), generation);
	EXPECT_EQ(walls.version(), version);
}

// A door past what he sees, but not past what his look reaches, is met all the same: past the rim of his sight, and past where a
// forest between them draws it in.
TEST_F(SolidDoorTest, ADoorPastHisSightButWithinHisLookIsMet) {
	constexpr const char*	kTrunkDefName = "Test_Trunk";
	assets::AssetDefinition trunk;
	trunk.defName = kTrunkDefName;
	AssetRegistry::Get().registerTestDefinition(trunk);
	std::vector<NavigationSystem::SolidChange> trunks;
	for (int column = 0; column < 16; ++column) {
		for (int row = 0; row <= 20; ++row) {
			const glm::vec2 at{-20.6F + (1.2F * static_cast<float>(column)), 1.5F + (1.2F * static_cast<float>(row - 10))};
			trunks.push_back(
				{.key = {(kLanding + at).place(), static_cast<std::int64_t>(trunks.size())},
				 .isIn = true,
				 .defName = kTrunkDefName,
				 .outlines = {{{-325, -325}, {325, -325}, {325, 325}, {-325, 325}}}}
			);
		}
	}
	vision.takeSolids(trunks, -1'000'000'000);

	// 26 m west of the wall's near face with the trunks between, and 12.3 m east of it with a sight of 12 m.
	const EntityID inForest = spawnObserver(world, {-24.6F, 1.5F});
	const EntityID atTheRim = spawnObserver(world, {13.9F, 1.5F});
	world.getComponent<Memory>(atTheRim)->sightRadius = 12.0F;
	world.update(kFrame);
	world.update(kFrame);
	ASSERT_LT((*vision.sightShape(inForest)->ranges)[0], 24'000) << "the trunks draw his sight in";
	for (const EntityID observer : {inForest, atTheRim}) {
		SCOPED_TRACE(observer == inForest ? "in the forest" : "at the rim");
		ASSERT_NE(vision.sightShape(observer)->polygon, nullptr);
		EXPECT_TRUE(vision.sightShape(observer)->openingsSeen->empty());
		std::uint64_t before = vision.sightShape(observer)->buildRevision;
		world.update(kFrame);
		ASSERT_EQ(vision.sightShape(observer)->buildRevision, before) << "nothing else asks him to look";
		for (const bool open : {true, false}) {
			turn(door, open);
			EXPECT_EQ(vision.sightShape(observer)->buildRevision, ++before) << (open ? "opened" : "shut");
		}
	}
}

// A trunk felled between two passes keeps its outline in the look that saw it until the next pass, and is in no look after it.
TEST_F(VisionSystemTest, AFelledTrunkIsOutlinedUntilTheNextPass) {
	constexpr float			kFrame = 1.0F / 60.0F;
	constexpr const char*	kTrunkDefName = "Test_Trunk";
	assets::AssetDefinition trunk;
	trunk.defName = kTrunkDefName;
	AssetRegistry::Get().registerTestDefinition(trunk);
	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& vision = world.registerSystem<VisionSystem>();
	const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	vision.setUpdateInterval(3);
	const NavigationSystem::SolidChange standing{
		.key = {(kLanding + glm::vec2(4.0F, 1.0F)).place(), 1},
		.isIn = true,
		.defName = kTrunkDefName,
		.outlines = {{{-200, -200}, {200, -200}, {200, 200}, {-200, 200}}}
	};
	const NavigationSystem::SolidChange felled{.key = standing.key, .isIn = false};
	vision.takeSolids({&standing, 1}, -1'000'000'000);
	for (int frame = 0; frame < 3; ++frame) {
		world.update(kFrame);
	}
	const std::uint64_t build = vision.buildCount();
	for (int frame = 0; frame < 3 && vision.buildCount() == build; ++frame) {
		ASSERT_EQ(vision.sightBodies(observer)->all().size(), 1U);
		const geometry::OccluderSegment before = vision.sightBodies(observer)->all().front().edges.at(2);
		vision.takeSolids({&felled, 1}, 0);
		const vision::SightBody after = vision.sightBodies(observer)->all().front();
		ASSERT_EQ(after.edges.size(), 4U);
		EXPECT_EQ(after.edges[2].a, before.a);
		EXPECT_EQ(after.edges[2].b, before.b);
		EXPECT_EQ(after.defName, kTrunkDefName);
		world.update(kFrame);
	}
	EXPECT_GT(vision.buildCount(), build);
	EXPECT_TRUE(vision.sightBodies(observer)->all().empty());
}

// The search for a build's rings goes a step past its reach, and a ring found there is none of the build's: he keeps it.
TEST_F(VisionSystemTest, ARingJustPastReachKeepsTheBuild) {
	assets::AssetDefinition trunk;
	trunk.defName = "Test_Trunk";
	AssetRegistry::Get().registerTestDefinition(trunk);
	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem&  vision = world.registerSystem<VisionSystem>();
	const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	vision.setUpdateInterval(1);
	world.update(1.0F / 60.0F);
	const float reachMeters = static_cast<float>(vision.sightBodies(observer)->reachMm) / 1'000.0F;
	const auto standAt = [&](float meters) {
		vision.takeSolids(
			std::vector<NavigationSystem::SolidChange>{
				{.key = {(kLanding + glm::vec2(meters, 0.0F)).place(), 1},
				 .isIn = true,
				 .defName = "Test_Trunk",
				 .outlines = {{{-100, -100}, {100, -100}, {100, 100}, {-100, 100}}}}
			},
			-1'000'000'000
		);
	};
	standAt(reachMeters + 0.3F);
	const std::uint64_t build = vision.buildCount();
	for (int pass = 0; pass < 3; ++pass) {
		world.update(1.0F / 60.0F);
	}
	EXPECT_EQ(vision.buildCount(), build);
	standAt(reachMeters - 0.3F);
	world.update(1.0F / 60.0F);
	EXPECT_EQ(vision.buildCount(), build + 1);
}

// Searching the placed things only once one has come or gone finds what searching at every pass does: the other game is given
// a far-off trunk and loses it before each pass, so that it always searches. Both have the same walkers, trunks felled, grown,
// and put back, walls that come and go, and a door.
TEST_F(SolidDoorTest, SearchingOnChangesIsSearchingAtEveryPass) {
	constexpr const char*	kTrunkDefName = "Test_Trunk";
	assets::AssetDefinition trunk;
	trunk.defName = kTrunkDefName;
	AssetRegistry::Get().registerTestDefinition(trunk);
	struct Game {
		World			  world;
		DoorSystem&		  doors;
		VisionSystem&	  vision;
		std::vector<EntityID> walkers;

		explicit Game(ConstructionWorld& walls)
			: doors((world.registerSystem<TimeSystem>(testPlanetClock()), world.registerSystem<DoorSystem>())),
			  vision(world.registerSystem<VisionSystem>()) {
			doors.setConstructionWorld(&walls);
			vision.setConstructionWorld(&walls);
			vision.setUpdateInterval(1);
		}
	};
	const auto trunkAt = [&](glm::vec2 at, std::int64_t number, std::int64_t halfMm) {
		return NavigationSystem::SolidChange{
			.key = {(kLanding + at).place(), number},
			.isIn = halfMm > 0,
			.defName = kTrunkDefName,
			.outlines = {{{-halfMm, -halfMm}, {halfMm, -halfMm}, {halfMm, halfMm}, {-halfMm, halfMm}}}
		};
	};
	// From here on each walks straight at a wide trunk, with nothing else about until it comes in reach.
	constexpr int kFirstAlone = 4;
	constexpr std::int64_t kWideHalfMm = 900;
	// To the nearest of a wide trunk's outline, which is laid by the north where it stands.
	const auto metersToTrunk = [&](const world::WorldPoint& from, const world::WorldPoint& trunkMiddle) {
		const world::Frame there = world::Frame::at(trunkMiddle);
		const geometry::Vec2i64 eye = there.millimeters(from);
		const auto past = [&](std::int64_t along) { return static_cast<float>(std::max<std::int64_t>(std::abs(along) - kWideHalfMm, 0)) / 1'000.0F; };
		return std::hypot(past(eye.x), past(eye.y));
	};
	int			  keptBuilds = 0;
	int			  newBuilds = 0;
	bool		  reachedTrunk = false;
	for (std::uint64_t seed = 1; seed <= 8; ++seed) {
		SCOPED_TRACE("seed " + std::to_string(seed));
		std::mt19937_64 random(seed);
		const auto		within = [&](int low, int high) { return low + static_cast<int>(random() % static_cast<std::uint64_t>(high - low + 1)); };
		// Some of it out of sight of the wall, where nothing has to hide anything.
		const auto		anywhere = [&] { return glm::vec2(static_cast<float>(within(-150, 1100)), static_cast<float>(within(-450, 450))) / 10.0F; };
		Game			onChange(walls);
		Game			always(walls);
		std::vector<glm::vec2> spots;
		for (int spot = 0; spot < 60; ++spot) {
			spots.push_back(anywhere());
		}
		struct Walker {
			glm::vec2 at;
			float	  heading = 0.0F;
			float	  step = 0.0F;
		};
		std::vector<Walker> walkers;
		std::vector<world::WorldPoint> trunksAhead;
		for (int walker = 0; walker < 8; ++walker) {
			walkers.push_back({.at = walker == 0 ? kWest : anywhere()});
			if (walker >= kFirstAlone) {
				walkers.back() = {.at = {1'000.0F, 200.0F * static_cast<float>(walker)}, .step = 0.03F * static_cast<float>(walker)};
				const NavigationSystem::SolidChange ahead = trunkAt(walkers.back().at + glm::vec2(40.0F, 0.0F), 2'000 + walker, kWideHalfMm);
				trunksAhead.push_back(kLanding + (walkers.back().at + glm::vec2(40.0F, 0.0F)));
				onChange.vision.takeSolids({&ahead, 1}, -1'000'000'000);
				always.vision.takeSolids({&ahead, 1}, -1'000'000'000);
			}
			for (Game* game : {&onChange, &always}) {
				game->walkers.push_back(spawnObserver(game->world, walkers.back().at));
			}
		}
		for (int pass = 0; pass < 200 && !HasFailure(); ++pass) {
			SCOPED_TRACE("pass " + std::to_string(pass));
			if (pass == 0 || within(0, 9) == 0) {
				std::vector<NavigationSystem::SolidChange> changes;
				for (int change = pass == 0 ? 60 : within(1, 3); change > 0; --change) {
					// Gone, a soft one, or now and then one wide enough to hide what is behind it: most have to walk up to one.
					const int		   kind = within(0, 23);
					const std::int64_t halfMm = kind < 6 ? 0 : kind == 6 ? 900 : within(100, 500);
					const int		   spot = within(0, static_cast<int>(spots.size()) - 1);
					changes.push_back(trunkAt(spots[static_cast<std::size_t>(spot)], spot, halfMm));
				}
				const std::int64_t arrivedMs = within(0, 9) != 0 ? -1'000'000'000 : 1000 * pass / 60;
				onChange.vision.takeSolids(changes, arrivedMs);
				always.vision.takeSolids(changes, arrivedMs);
			}
			if (within(0, 39) == 0) {
				ASSERT_TRUE(walls.setDoorSetting(
					door, within(0, 1) == 0 ? construction::DoorSetting::AlwaysOpen : construction::DoorSetting::LockedClosed
				));
			}
			if (within(0, 59) == 0) {
				walls.setSegmentState(wall, within(0, 1) == 0 ? FoundationState::Built : FoundationState::Blueprint);
			}
			for (std::size_t walker = 0; walker < walkers.size(); ++walker) {
				Walker& walks = walkers[walker];
				if (static_cast<int>(walker) < kFirstAlone && within(0, 9) == 0) {
					const int pace = within(0, 3);
					walks.step = pace == 0 ? 0.0F : pace == 1 ? 0.03F : pace == 2 ? 0.1F : 0.3F;
					walks.heading = static_cast<float>(within(0, 628)) / 100.0F;
				}
				walks.at += walks.step * glm::vec2(std::cos(walks.heading), std::sin(walks.heading));
				for (Game* game : {&onChange, &always}) {
					setPosition(game->world, game->walkers[walker], kLanding + walks.at);
				}
			}
			for (const std::int64_t halfMm : {std::int64_t{300}, std::int64_t{0}}) {
				const NavigationSystem::SolidChange farOff = trunkAt({3'000.0F, 0.0F}, 1'000, halfMm);
				always.vision.takeSolids({&farOff, 1}, -1'000'000'000);
			}
			const std::uint64_t buildsBefore = onChange.vision.buildCount();
			onChange.world.update(kFrame);
			always.world.update(kFrame);
			const auto built = static_cast<int>(onChange.vision.buildCount() - buildsBefore);
			newBuilds += built;
			keptBuilds += static_cast<int>(walkers.size()) - built;
			for (std::size_t walker = 0; walker < walkers.size(); ++walker) {
				SCOPED_TRACE("walker " + std::to_string(walker));
				const auto one = onChange.vision.sightShape(onChange.walkers[walker]);
				const auto other = always.vision.sightShape(always.walkers[walker]);
				ASSERT_TRUE(one.has_value() && other.has_value());
				EXPECT_EQ(one->buildRevision, other->buildRevision);
				EXPECT_EQ(one->path, other->path);
				EXPECT_EQ(*one->ranges, *other->ranges);
				ASSERT_EQ(one->polygon == nullptr, other->polygon == nullptr);
				if (one->polygon != nullptr) {
					EXPECT_EQ(*one->polygon, *other->polygon);
				}
				if (static_cast<int>(walker) >= kFirstAlone) {
					const float toTrunk = metersToTrunk(kLanding + walkers[walker].at, trunksAhead[walker - kFirstAlone]);
					const float reach = static_cast<float>(onChange.vision.sightBodies(onChange.walkers[walker])->reachMm) / 1'000.0F;
					if (std::abs(toTrunk - reach) > 0.01F) {
						EXPECT_EQ(one->polygon != nullptr, toTrunk < reach) << toTrunk << " m away with " << reach << " m of reach";
					}
					reachedTrunk = reachedTrunk || one->polygon != nullptr;
				}
			}
		}
	}
	EXPECT_TRUE(reachedTrunk);
	EXPECT_GT(newBuilds, 1'000);
	EXPECT_GT(keptBuilds, 1'000);
}

// Of two doors in line, the far one asks him to look only while the near one is open.
TEST_F(SolidDoorTest, ADoorIsMetThroughAnother) {
	const SegmentId farWall = buildWall(walls, {4500, 0}, {4500, 3000});
	const OpeningId farDoor = addBuiltOpening(walls, farWall, 0.5F, "SolidDoor");
	const EntityID	observer = spawnObserver(world, kWest);
	world.update(kFrame);
	world.update(kFrame);
	std::uint64_t looks = vision.sightShape(observer)->buildRevision;
	const auto	  turnAndLook = [&](OpeningId which, bool open, bool looksAgain, const std::vector<OpeningId>& sees) {
		   turn(which, open);
		   looks += looksAgain ? 1 : 0;
		   EXPECT_EQ(vision.sightShape(observer)->buildRevision, looks);
		   EXPECT_EQ(*vision.sightShape(observer)->openingsSeen, sees);
	};
	{
		SCOPED_TRACE("the near one shut");
		turnAndLook(farDoor, true, false, {door});
		EXPECT_TRUE(vision.sightShape(observer)->openDoors->empty()) << "open where he doesn't see it";
	}
	{
		SCOPED_TRACE("the near one open");
		turnAndLook(door, true, true, {door, farDoor});
		EXPECT_EQ(*vision.sightShape(observer)->openDoors, (std::vector<OpeningId>{door, farDoor}));
		turnAndLook(farDoor, false, true, {door, farDoor});
		EXPECT_EQ(*vision.sightShape(observer)->shutDoors, std::vector<OpeningId>{farDoor});
	}
	{
		SCOPED_TRACE("the near one shut again");
		turnAndLook(door, false, true, {door});
		turnAndLook(farDoor, true, false, {door});
	}
}

// The looks a door asks of a crowd are spread over the frames that follow, past the next pass when they are many, the nearest to
// it first, and no pass is over until all of them are.
TEST_F(SolidDoorTest, ACrowdLooksAgainAFewAFrame) {
	constexpr std::uint32_t kInterval = 5;
	constexpr std::size_t	kShare = VisionSystem::kDoorLooksPerUpdate;
	for (const std::size_t crowd : {kShare, (2 * kShare) + 3, 25 * kShare}) {
		SCOPED_TRACE(crowd);
		vision.setUpdateInterval(1);
		std::vector<EntityID> observers;
		for (std::size_t index = 0; index < crowd; ++index) {
			// West of the door, all of whom see it, each farther than the one before.
			observers.push_back(spawnObserver(world, {1.0F - (0.1F * static_cast<float>(index)), 1.5F}));
		}
		world.update(kFrame);
		world.update(kFrame);
		ASSERT_FALSE(isOpen(door));

		vision.setUpdateInterval(kInterval);
		ASSERT_TRUE(walls.setDoorSetting(door, construction::DoorSetting::AlwaysOpen));
		const std::optional<double> passBefore = vision.lastPassAt();
		const std::uint64_t			buildsBefore = vision.polygonBuildCount();
		// The pass is on the last of these frames.
		for (std::uint32_t frame = 0; frame < kInterval; ++frame) {
			ASSERT_EQ(vision.polygonBuildCount(), buildsBefore) << "frame " << frame;
			world.update(kFrame);
		}
		double		passAt = time.simulationSeconds();
		std::size_t looked = std::min(kShare, crowd);
		std::uint32_t frames = 1;
		while (true) {
			ASSERT_EQ(vision.polygonBuildCount(), buildsBefore + looked);
			for (std::size_t index = 0; index < crowd; ++index) {
				EXPECT_EQ(
					vision.sightShape(observers[index])->holds(world.getComponent<Location>(observers[index])->point, kLanding + kEast),
					index < looked
				) << index;
			}
			if (looked == crowd) {
				break;
			}
			EXPECT_EQ(vision.lastPassAt(), passBefore) << "looks are waiting";
			world.update(kFrame);
			if (frames++ % kInterval == 0) {
				passAt = time.simulationSeconds();
			}
			looked = std::min(looked + kShare, crowd);
		}
		if (frames > 1) {
			EXPECT_EQ(vision.lastPassAt(), passBefore) << "what the last looks show is taken in at the next pass";
			for (std::uint32_t frame = 0; frame < kInterval; ++frame) {
				world.update(kFrame);
				if (frames++ % kInterval == 0) {
					passAt = time.simulationSeconds();
				}
			}
		}
		EXPECT_EQ(vision.lastPassAt(), std::optional(passAt)) << "as of when the pass began";

		vision.setUpdateInterval(1);
		turn(door, false);
		for (const EntityID observer : observers) {
			world.destroyEntity(observer);
		}
	}
}

// Everybody looks in the update he comes in, and from then on each in his own turn, about as many in every update.
TEST_F(SolidDoorTest, ObserversTakeTurns) {
	constexpr std::uint32_t kInterval = 3;
	vision.setUpdateInterval(kInterval);
	std::vector<EntityID> observers;
	for (int index = 0; index < 8; ++index) {
		observers.push_back(spawnObserver(world, {-5.0F - static_cast<float>(index), 1.5F}));
	}
	const auto looked = [&] {
		return std::ranges::count_if(observers, [&](EntityID observer) { return vision.lastLookAt(observer) == time.simulationSeconds(); });
	};
	world.update(kFrame);
	EXPECT_EQ(looked(), 8);
	for (std::uint32_t round = 0; round < 3; ++round) {
		std::ptrdiff_t inRound = 0;
		for (std::uint32_t update = 0; update < kInterval; ++update) {
			world.update(kFrame);
			EXPECT_GE(looked(), 2);
			EXPECT_LE(looked(), 3);
			inRound += looked();
			for (const EntityID observer : observers) {
				EXPECT_GE(*vision.lastLookAt(observer), *vision.lastPassAt());
			}
		}
		EXPECT_EQ(inRound, 8);
	}
}

// A door that never rests keeps asking looks of those near it, and the farthest of the crowd still has his in his turn.
TEST_F(SolidDoorTest, ADoorThatKeepsMovingLeavesNobodyWaiting) {
	constexpr std::uint32_t kInterval = 5;
	constexpr std::size_t	kCrowd = 20 * VisionSystem::kDoorLooksPerUpdate;
	vision.setUpdateInterval(1);
	std::vector<EntityID> observers;
	for (std::size_t index = 0; index < kCrowd; ++index) {
		observers.push_back(spawnObserver(world, {1.0F - (0.1F * static_cast<float>(index)), 1.5F}));
	}
	world.update(kFrame);
	world.update(kFrame);
	std::vector<std::uint64_t> before;
	for (const EntityID observer : observers) {
		before.push_back(vision.sightShape(observer)->buildRevision);
	}
	vision.setUpdateInterval(kInterval);
	double		 lastPass = vision.lastPassAt().value_or(0.0);
	const double firstPass = lastPass;
	for (std::uint32_t frame = 0; frame < kInterval + (kCrowd / VisionSystem::kDoorLooksPerUpdate); ++frame) {
		const bool opens = frame / kInterval % 2 == 0;
		if (frame % kInterval == 0) {
			ASSERT_TRUE(walls.setDoorSetting(door, opens ? construction::DoorSetting::AlwaysOpen : construction::DoorSetting::LockedClosed));
		}
		world.update(kFrame);
		ASSERT_EQ(isOpen(door), opens) << "frame " << frame;
		ASSERT_TRUE(vision.lastPassAt().has_value());
		EXPECT_GE(*vision.lastPassAt(), lastPass) << "frame " << frame;
		lastPass = *vision.lastPassAt();
	}
	for (std::size_t index = 0; index < kCrowd; ++index) {
		EXPECT_GT(vision.sightShape(observers[index])->buildRevision, before[index]) << index;
	}
	EXPECT_GT(lastPass, firstPass) << "passes are over all the same";
}

// Nor does the time everybody has looked by stand still while it does: a look built between somebody's turns counts at his
// next one, though the door has moved again since.
TEST_F(SolidDoorTest, ADoorThatMovesEveryUpdateHoldsNoPassBack) {
	constexpr std::uint32_t kInterval = 3;
	constexpr std::size_t	kCrowd = 5 * VisionSystem::kDoorLooksPerUpdate;
	vision.setUpdateInterval(kInterval);
	for (std::size_t index = 0; index < kCrowd; ++index) {
		spawnObserver(world, {1.0F - (0.1F * static_cast<float>(index)), 1.5F});
	}
	// He waits for his turn, for all before him, and for his turn again.
	constexpr double kMostUpdates = (2.0 * kInterval) + (static_cast<double>(kCrowd) / VisionSystem::kDoorLooksPerUpdate);
	world.update(kFrame);
	const double began = time.simulationSeconds();
	world.update(kFrame);
	const double updateSeconds = time.simulationSeconds() - began;
	for (int update = 0; update < 60; ++update) {
		turn(door, update % 2 == 0);
		EXPECT_LE(time.simulationSeconds() - *vision.lastPassAt(), (kMostUpdates + 0.5) * updateSeconds) << "update " << update;
	}
}

// A crowd waiting its turn goes on taking in what it sees at every pass, and what a new look shows is taken in at the next one.
TEST_F(SolidDoorTest, ACrowdWaitingItsTurnStillTakesThingsIn) {
	constexpr std::uint32_t kInterval = 5;
	std::vector<EntityID>	observers;
	for (std::size_t index = 0; index < 15 * VisionSystem::kDoorLooksPerUpdate; ++index) {
		observers.push_back(spawnObserver(world, {1.0F - (0.1F * static_cast<float>(index)), 1.5F}));
	}
	spawnTarget(world, kEast);
	vision.setUpdateInterval(1);
	world.update(kFrame);
	vision.setUpdateInterval(kInterval);
	const auto howManyKnow = [&](glm::vec2 place) {
		return static_cast<std::size_t>(std::ranges::count_if(observers, [&](EntityID observer) {
			return remembers(world, observer, place);
		}));
	};
	ASSERT_EQ(howManyKnow(kEast), 0U);
	ASSERT_TRUE(walls.setDoorSetting(door, construction::DoorSetting::AlwaysOpen));
	constexpr glm::vec2 kBeside{0.0F, 2.5F};
	spawnTarget(world, kBeside);
	for (std::uint32_t frame = 0; frame < kInterval; ++frame) {
		world.update(kFrame);
	}
	EXPECT_EQ(howManyKnow(kBeside), observers.size()) << "all of them at the first pass";
	EXPECT_EQ(howManyKnow(kEast), VisionSystem::kDoorLooksPerUpdate) << "those who have had their turn";
	for (std::uint32_t frame = 0; frame < 4 * kInterval; ++frame) {
		world.update(kFrame);
	}
	EXPECT_EQ(howManyKnow(kEast), observers.size());
}

// A crowd that takes longer to look than a door is held open, over many passes: it shuts, but not before every one of them has taken
// in what is behind it.
TEST_F(SolidDoorTest, ShutsThoughACrowdLooksForManyPasses) {
	std::vector<EntityID> observers;
	for (std::size_t index = 0; index < 87 * VisionSystem::kDoorLooksPerUpdate; ++index) {
		observers.push_back(spawnObserver(world, {1.0F - (0.02F * static_cast<float>(index)), 1.5F}));
	}
	spawnTarget(world, kEast);
	world.update(kFrame);
	vision.setUpdateInterval(5);
	const EntityID passer = spawnMover(world, kDoorway);
	world.update(kFrame);
	ASSERT_TRUE(isOpen(door));
	setPosition(world, passer, kLanding + glm::vec2{40.0F, 1.5F});
	int frames = 0;
	for (; frames < 600 && isOpen(door); ++frames) {
		world.update(kFrame);
	}
	EXPECT_FALSE(isOpen(door));
	EXPECT_GT(frames, 90) << "a turn each for all of them, longer than it is held";
	EXPECT_TRUE(std::ranges::all_of(observers, [&](EntityID observer) { return remembers(world, observer, kEast); }));
}

// Somebody leaves a doorway in front of a crowd: the door waits until every one of them has had the look that saw it open.
TEST_F(SolidDoorTest, ShutsOnlyOnceACrowdHasSeenItOpen) {
	std::vector<EntityID> observers;
	for (std::size_t index = 0; index < 4 * VisionSystem::kDoorLooksPerUpdate; ++index) {
		observers.push_back(spawnObserver(world, {1.0F - (0.1F * static_cast<float>(index)), 1.5F}));
	}
	world.update(kFrame);
	const EntityID passer = spawnMover(world, kDoorway);
	// A pass every two seconds, longer than a door is held open.
	vision.setUpdateInterval(120);
	world.update(kFrame);
	ASSERT_TRUE(isOpen(door));
	setPosition(world, passer, kLanding + glm::vec2{40.0F, 1.5F});
	int frames = 0;
	for (; frames < 600 && isOpen(door); ++frames) {
		world.update(kFrame);
	}
	ASSERT_FALSE(isOpen(door));
	EXPECT_GT(frames, 90) << "not before the pass";
	for (const EntityID observer : observers) {
		EXPECT_TRUE(vision.sightShape(observer)->holds(world.getComponent<Location>(observer)->point, kLanding + kEast))
			<< "the look he has is one through the open door";
	}
}

// --- Caching -----------------------------------------------------------------

// A stationary indoor observer builds its polygon once, then reuses it across
// several ticks (build count stays at 1). Building a new wall nearby bumps the
// walls' generation, which invalidates the cache and rebuilds.
TEST_F(VisionSystemTest, StationaryObserverReusesPolygon) {
	ConstructionWorld cw;
	buildWall(cw, {1500, 0}, {1500, 3000});

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	spawnObserver(world, {0.5F, 1.5F});

	tick(sys);
	const uint64_t afterFirst = sys.polygonBuildCount();
	EXPECT_EQ(afterFirst, 1u) << "first tick with an occluder in range builds once";

	tick(sys);
	tick(sys);
	EXPECT_EQ(sys.polygonBuildCount(), afterFirst) << "stationary observer must reuse the cached polygon";

	// Build another wall: version bumps -> generation moves -> cache invalidates.
	const std::uint64_t before = cw.version();
	buildWall(cw, {500, 2000}, {1000, 2000});
	ASSERT_NE(cw.version(), before);

	tick(sys);
	EXPECT_GT(sys.polygonBuildCount(), afterFirst) << "a new wall must invalidate the cached polygon";
}

// An outdoor observer's sight shape is the plain circle at the position and radius vision
// used, with no polygon. Moving it moves the centre without touching the revision.
TEST_F(VisionSystemTest, OutdoorSightShapeIsCircle) {
	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();

	EntityID observer = spawnObserver(world, {4.0F, 7.0F});
	world.getComponent<Memory>(observer)->sightRadius = 12.5F;
	EXPECT_FALSE(sys.sightShape(observer).has_value()) << "not observed yet";

	tick(sys);
	auto shape = sys.sightShape(observer);
	ASSERT_TRUE(shape.has_value());
	EXPECT_EQ(shape->center, fromLanding(4.0F, 7.0F));
	EXPECT_FLOAT_EQ(shape->radius, 12.5F);
	EXPECT_EQ(shape->polygon, nullptr);
	const std::uint64_t revision = shape->polygonRevision;

	ecs::setPosition(world, observer, fromLanding(20.0F, 7.0F));
	tick(sys);
	shape = sys.sightShape(observer);
	ASSERT_TRUE(shape.has_value());
	EXPECT_EQ(shape->center, fromLanding(20.0F, 7.0F));
	EXPECT_EQ(shape->polygonRevision, revision);
}

// An observer with a wall in sight gets the polygon. The revision changes when the polygon
// is rebuilt (the observer moves past the threshold, or the walls change) and not otherwise.
TEST_F(VisionSystemTest, SightShapePolygonRevisionTracksRebuilds) {
	ConstructionWorld cw;
	buildWall(cw, {1500, 0}, {1500, 3000});

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F});

	tick(sys);
	auto shape = sys.sightShape(observer);
	ASSERT_TRUE(shape.has_value());
	ASSERT_NE(shape->polygon, nullptr);
	EXPECT_GE(shape->polygon->size(), 3u);
	EXPECT_EQ(shape->center, fromLanding(0.5F, 1.5F));
	EXPECT_FLOAT_EQ(shape->radius, world.getComponent<Memory>(observer)->sightRadius);
	std::uint64_t revision = shape->polygonRevision;

	tick(sys);
	EXPECT_EQ(sys.sightShape(observer)->polygonRevision, revision) << "no rebuild, same revision";

	ecs::setPosition(world, observer, fromLanding(0.7F, 1.5F));
	tick(sys);
	EXPECT_EQ(sys.sightShape(observer)->polygonRevision, revision) << "under the move threshold";

	ecs::setPosition(world, observer, fromLanding(0.5F, 2.2F));
	tick(sys);
	EXPECT_NE(sys.sightShape(observer)->polygonRevision, revision) << "past the move threshold";
	revision = sys.sightShape(observer)->polygonRevision;

	buildWall(cw, {500, 2500}, {1000, 2500});
	tick(sys);
	EXPECT_NE(sys.sightShape(observer)->polygonRevision, revision) << "walls changed";
}

// --- Structure-as-observable (Pass 0) ----------------------------------------

// A wall in front of the observer (bounding its visibility polygon) is recorded
// in memory; a second wall hidden behind the first is NOT.
TEST_F(VisionSystemTest, SeenWallRememberedHiddenWallNot) {
	ConstructionWorld cw;
	SegmentId front = buildWall(cw, {1500, 0}, {1500, 3000});  // x=1.5m, faces observer
	SegmentId behind = buildWall(cw, {2500, 0}, {2500, 3000}); // x=2.5m, occluded by front

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F}); // west of both walls

	tick(sys);

	const Memory* mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	EXPECT_TRUE(mem->knowsSegment(front)) << "the facing wall bounds the polygon and must be seen";
	EXPECT_FALSE(mem->knowsSegment(behind)) << "a wall behind the first is occluded and must not be seen";
}

// The shortest wall the tools allow is a soft body: it is left out of the visibility polygon, so a
// target behind it is seen and the polygon is the plain sight polygon to his reach, yet a colonist who
// sees it remembers it, and it is among his sight bodies.
TEST_F(VisionSystemTest, WallStubIsLeftOutOfThePolygonAndStillRemembered) {
	ConstructionWorld cw;
	const SegmentId	  stub = buildWall(cw, {3000, -250}, {3000, 250});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);
	const EntityID	observer = spawnObserver(world, {0.0F, 0.0F});
	const glm::vec2 behind{5.0F, 0.0F};
	spawnTarget(world, behind);
	tick(sys);

	EXPECT_TRUE(remembers(world, observer, behind)) << "the stub hides nothing";
	const Memory* mem = world.getComponent<Memory>(observer);
	EXPECT_TRUE(mem->knowsSegment(stub)) << "a stub he sees joins memory";
	const std::optional<VisionSystem::SightShape> shape = sys.sightShape(observer);
	ASSERT_TRUE(shape.has_value());
	ASSERT_NE(shape->polygon, nullptr) << "any wall in reach takes the polygon, so the structure pass runs";
	const std::optional<VisionSystem::SightBodies> bodies = sys.sightBodies(observer);
	ASSERT_TRUE(bodies.has_value());
	geometry::SightSideValues reachRanges{};
	reachRanges.fill(bodies->reachMm);
	EXPECT_EQ(*shape->polygon, geometry::starClippedToConvex(geometry::computeVisibilityPolygon({0, 0}, bodies->reachMm, {}), {0, 0}, geometry::forestShape({0, 0}, reachRanges)))
		<< "nothing occludes: the unoccluded disc of his reach cut by the forest shape of it";
	EXPECT_EQ(shape->path, VisionSystem::SightPath::Polygon);
	ASSERT_EQ(bodies->bodies->size(), 1U);
	EXPECT_EQ(bodies->bodies->front().source, vision::SightBody::Source::Wall);
	EXPECT_EQ(bodies->bodies->front().kind, vision::BodyKind::Soft);
	EXPECT_TRUE(bodies->shadowEdges->empty());
}

// A colonist standing still with a movement target he is not following walks nothing, so his lead
// holds whatever the frame time and he builds once. A build stores its pass's lead with one walk step
// more, so following the target at 2 m/s, a pass's walk taken up to 100 mm, fits the still build's
// lead and rebuilds nothing.
TEST_F(VisionSystemTest, LeadHoldsUnderFrameTimeJitter) {
	ConstructionWorld cw;
	buildWall(cw, {3000, -2000}, {3000, 2000});
	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);
	sys.setUpdateInterval(1);
	const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	world.addComponent<MovementTarget>(observer, MovementTarget{.target = fromLanding(5.0F, 0.0F), .speed = 2.0F, .active = false});
	constexpr std::array kFrames = {0.0121F, 0.0166F, 0.0213F, 0.0333F, 0.0158F};
	for (int pass = 0; pass < 20; ++pass) {
		sys.update(kFrames[static_cast<std::size_t>(pass) % kFrames.size()]);
	}
	EXPECT_EQ(sys.polygonBuildCount(), 1U) << "a still colonist rebuilt on frame time";

	world.getComponent<MovementTarget>(observer)->active = true;
	for (int pass = 0; pass < 20; ++pass) {
		sys.update(pass % 2 == 0 ? 0.0163F : 0.0171F);
	}
	EXPECT_EQ(sys.polygonBuildCount(), 1U) << "jitter in the frame time moved the lead";
	EXPECT_EQ(sys.sightBodies(observer)->reachLeadMm, VisionSystem::kSightRebuildStepMm + VisionSystem::kLeadWalkStepMm);
}

// On the plain disc an observer walking toward a wall takes the polygon path on the pass the wall's
// near face comes within his reach, not at his next step-triggered build; until then he builds only
// once a step.
// A soft stub puts a build on the polygon path as an opaque wall does (spec 5.1), and is found the same.
TEST_F(VisionSystemTest, PlainObserverTakesThePolygonOnThePassAWallComesIntoReach) {
	for (const std::int64_t halfLengthMm : {std::int64_t{2000}, std::int64_t{250}}) {
		ConstructionWorld cw;
		buildWall(cw, {40000, -halfLengthMm}, {40000, halfLengthMm});
		World		  world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& sys = world.registerSystem<VisionSystem>();
		sys.setConstructionWorld(&cw);
		const EntityID	   observer = spawnObserver(world, {0.0F, 0.0F});
		const std::int64_t reachMm	= 30000 + VisionSystem::kSightRebuildStepMm + VisionSystem::kLeadWalkStepMm;
		const std::int64_t faceMm	= 40000 - construction::halfThicknessMm(cw.segments().front());
		int				   firstPolygon = -1;
		for (int pass = 0; pass <= 150 && firstPolygon < 0; ++pass) {
			ecs::setPosition(world, observer, kLanding + glm::vec2{0.09F * static_cast<float>(pass), 0.0F});
			tick(sys);
			if (sys.polygonBuildCount() > 0) {
				firstPolygon = pass;
			}
		}
		int expected = 0;
		while (construction::test::millimeters(kLanding + glm::vec2{0.09F * static_cast<float>(expected), 0.0F}).x + reachMm < faceMm) {
			++expected;
		}
		EXPECT_EQ(firstPolygon, expected) << (halfLengthMm == 250 ? "the stub" : "the wall");
		// One plain build a step walked (more than 0.5 m, so every sixth pass), then the polygon.
		EXPECT_EQ(sys.buildCount(), static_cast<std::uint64_t>((expected - 1) / 6 + 1 + 1));
		EXPECT_EQ(sys.polygonBuildCount(), 1U);
		EXPECT_EQ(sys.sightBodies(observer)->bodies->front().kind,
				  halfLengthMm == 250 ? vision::BodyKind::Soft : vision::BodyKind::Opaque);
	}
}

// A walker whose walk to the next pass jitters across a 100 mm boundary (98 and 102 mm a pass) builds
// once a step and no more: a build's stored lead holds one walk step past its pass's. Walking 0.09 m a
// pass for 20 passes: builds at 0, 0.54, 1.08, and 1.62 m, four.
TEST_F(VisionSystemTest, LeadJitterAcrossAStepBoundaryRebuildsNone) {
	ConstructionWorld cw;
	buildWall(cw, {4000, -2000}, {4000, 2000});
	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);
	sys.setUpdateInterval(1);
	const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	world.addComponent<MovementTarget>(observer, MovementTarget{.target = fromLanding(5.0F, 0.0F), .speed = 2.0F, .active = true});
	for (int pass = 0; pass < 20; ++pass) {
		ecs::setPosition(world, observer, kLanding + glm::vec2{0.09F * static_cast<float>(pass), 0.0F});
		sys.update(pass % 2 == 0 ? 0.049F : 0.051F);
	}
	EXPECT_EQ(sys.polygonBuildCount(), 4U);
	EXPECT_EQ(sys.sightBodies(observer)->reachLeadMm, VisionSystem::kSightRebuildStepMm + 2 * VisionSystem::kLeadWalkStepMm);
}

namespace {
	// Walks `observer` to `x` metres along +x and runs one pass of `dt`; true when it built.
	bool walkPass(World& world, VisionSystem& sys, EntityID observer, float x, float dt) {
		const std::uint64_t before = sys.buildCount();
		ecs::setPosition(world, observer, kLanding + glm::vec2{x, 0.0F});
		sys.update(dt);
		return sys.buildCount() != before;
	}

	constexpr std::int64_t kWalkingLeadMm = VisionSystem::kSightRebuildStepMm + 2 * VisionSystem::kLeadWalkStepMm;
} // namespace

// One hitch frame (0.29 s, a 580 mm walk taken up to 600) mid-walk rebuilds once with its longer lead, and the next
// step build stores the walking lead again. Walking 0.11 m a pass at 2 m/s for 24 passes, the hitch
// on pass 7: builds at passes 0, 5, 7 (the hitch), 12, 17, and 22.
TEST_F(VisionSystemTest, HitchFrameLeadIsGoneAtTheNextStepBuild) {
	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setUpdateInterval(1);
	const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	world.addComponent<MovementTarget>(observer, MovementTarget{.target = fromLanding(50.0F, 0.0F), .speed = 2.0F, .active = true});
	std::vector<int>		  builtAt;
	std::vector<std::int64_t> leads;
	for (int pass = 0; pass < 24; ++pass) {
		if (walkPass(world, sys, observer, 0.11F * static_cast<float>(pass), pass == 7 ? 0.29F : 0.0163F)) {
			builtAt.push_back(pass);
			leads.push_back(sys.sightBodies(observer)->reachLeadMm);
		}
	}
	EXPECT_EQ(builtAt, (std::vector<int>{0, 5, 7, 12, 17, 22}));
	EXPECT_EQ(leads, (std::vector<std::int64_t>{kWalkingLeadMm, kWalkingLeadMm, 1200, kWalkingLeadMm, kWalkingLeadMm, kWalkingLeadMm}));
}

// A lead holds the walk to the next pass whatever the ground does to his pace on the way (WOR-1436): at 12 m/s he walks off a
// slow floor onto bare ground, and round a corner onto a quick one, from starts that put the edges anywhere between passes.
TEST_F(VisionSystemTest, LeadHoldsTheWalkOntoAndOffFloors) {
	const test_support::TempFolder temporary("vision-floors");
	const std::filesystem::path	   materials = temporary.path() / "materials.xml";
	const auto material = [](const std::string& name, const std::string& pace) {
		return "<Material name=\"" + name + "\"><costRatePerSquareMeter>2</costRatePerSquareMeter><workRatePerSquareMeter>12</workRatePerSquareMeter>" +
			   "<hp>40</hp><flammability>0.8</flammability><beauty>1</beauty><speedModifier>" + pace +
			   "</speedModifier><pattern><palette><color>#A8764BFF</color></palette></pattern></Material>";
	};
	std::ofstream(materials) << "<ConstructionMaterials><Foundation>" << material("Quick", "1.15") << material("Slow", "0.5")
							 << "</Foundation></ConstructionMaterials>";
	ConstructionRegistry::Get().clear();
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(materials.string()));
	ConstructionWorld floors;
	const auto		  addFloor = [&](const geometry::Ring& outline, const std::string& name) {
		 const construction::CommitResult floor = floors.commitFoundation(construction::test::landingFrame(), outline, name);
		 ASSERT_TRUE(floor.ok());
		 ASSERT_TRUE(floors.setState(floor.id, FoundationState::Built));
	};
	addFloor({{-1000, -1000}, {5000, -1000}, {5000, 1000}, {-1000, 1000}}, "Slow");
	addFloor({{9000, 800}, {11000, 800}, {11000, 10800}, {9000, 10800}}, "Quick");

	double farthest = 0.0;
	for (float start = 0.0F; start < 2.0F; start += 0.25F) {
		World		world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& vision = world.registerSystem<VisionSystem>();
		world.registerSystem<MovementSystem>().setConstructionWorld(&floors);
		world.registerSystem<PhysicsSystem>();
		const EntityID walker = spawnObserver(world, {start, 0.0F});
		const auto	   end	  = fromLanding(10.0F, 14.0F);
		world.addComponent<Velocity>(walker, Velocity{});
		world.addComponent<MovementTarget>(walker, MovementTarget{.target = end, .speed = 12.0F, .active = true});
		world.addComponent<NavPath>(walker, NavPath{.waypoints = {fromLanding(10.0F, 0.0F), end}, .valid = true});

		std::optional<world::WorldPoint> passAt;
		double							 plannedMm = 0.0;
		for (int frame = 0; frame < 300 && world.getComponent<MovementTarget>(walker)->active; ++frame) {
			const world::WorldPoint		before	 = world.getComponent<Location>(walker)->point;
			const std::optional<double> lastPass = vision.lastPassAt();
			world.update(ticks::kSeconds);
			if (vision.lastPassAt() == lastPass) {
				continue;
			}
			if (passAt.has_value()) {
				const double walkedMm = static_cast<double>(world::distanceMeters(*passAt, before)) * 1000.0;
				EXPECT_LE(walkedMm, plannedMm + 2.0) << "from " << start << " to frame " << frame;
				farthest = std::max(farthest, walkedMm);
			}
			passAt	  = before;
			plannedMm = static_cast<double>(vision.sightBodies(walker)->leadMm - VisionSystem::kSightRebuildStepMm);
		}
		EXPECT_FALSE(world.getComponent<MovementTarget>(walker)->active) << "he got there";
	}
	EXPECT_GT(farthest, 1900.0) << "a whole pass on the quick floor";
}

// A walker who hitches, stops, stands, and walks on stores a fresh walker's lead at his next step
// build: nothing from before that build's pass is kept.
TEST_F(VisionSystemTest, WalkingAgainAfterStandingStoresAFreshWalkersLead) {
	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setUpdateInterval(1);
	const EntityID walker = spawnObserver(world, {0.0F, 0.0F});
	world.addComponent<MovementTarget>(walker, MovementTarget{.target = fromLanding(50.0F, 0.0F), .speed = 2.0F, .active = true});
	walkPass(world, sys, walker, 0.0F, 0.0163F);
	ASSERT_TRUE(walkPass(world, sys, walker, 0.1F, 0.29F)) << "the hitch";
	ASSERT_EQ(sys.sightBodies(walker)->reachLeadMm, 1200);
	world.getComponent<MovementTarget>(walker)->active = false;
	for (int pass = 0; pass < 10; ++pass) {
		EXPECT_FALSE(walkPass(world, sys, walker, 0.1F, 0.0163F)) << "standing builds nothing";
	}
	world.getComponent<MovementTarget>(walker)->active = true;
	float x = 0.1F;
	while (!walkPass(world, sys, walker, x += 0.11F, 0.0163F)) {
		ASSERT_LT(x, 2.0F);
	}

	const EntityID fresh = spawnObserver(world, {500.0F, 0.0F});
	world.addComponent<MovementTarget>(fresh, MovementTarget{.target = fromLanding(550.0F, 0.0F), .speed = 2.0F, .active = true});
	sys.update(0.0163F);
	EXPECT_EQ(sys.sightBodies(walker)->reachLeadMm, sys.sightBodies(fresh)->reachLeadMm);
	EXPECT_EQ(sys.sightBodies(walker)->reachLeadMm, kWalkingLeadMm);
}

// A tunable only the cover reads leaves every shape; one the shape is built from rebuilds it.
TEST_F(VisionSystemTest, OnlyShapeTunablesRebuildShapes) {
	ConstructionWorld cw;
	buildWall(cw, {3000, -2000}, {3000, 2000});
	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);
	spawnObserver(world, {0.0F, 0.0F});
	tick(sys);
	ASSERT_EQ(sys.polygonBuildCount(), 1U);
	vision::SightTunables tunables = sys.sightTunables();
	tunables.shadowEdgeWidthMm	   = 2000;
	tunables.sightFeatherMm		   = 900;
	sys.setSightTunables(tunables);
	tick(sys);
	EXPECT_EQ(sys.polygonBuildCount(), 1U) << "a cover tunable rebuilt the shape";
	EXPECT_EQ(sys.sightTunables().shadowEdgeWidthMm, 2000);
	tunables.wallOpaqueLeastDiameterMm = 900;
	sys.setSightTunables(tunables);
	tick(sys);
	EXPECT_EQ(sys.polygonBuildCount(), 2U);
}

// An opening on a seen wall is recorded too.
TEST_F(VisionSystemTest, OpeningOnSeenWallRemembered) {
	ConstructionWorld cw;
	SegmentId wall = buildWall(cw, {1500, 0}, {1500, 3000});
	OpeningId door = addBuiltOpening(cw, wall, 0.5F, "Door");

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F});

	tick(sys);

	const Memory* mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	EXPECT_TRUE(mem->knowsSegment(wall));
	EXPECT_TRUE(mem->knowsOpening(door)) << "an opening on a seen wall must be recorded";
}

// An opening that does not pass sight leaves its wall solid, and is seen on the face toward the
// observer: from either side, head on.
TEST_F(VisionSystemTest, OpaqueOpeningSeenHeadOnFromEitherSideRemembered) {
	ASSERT_TRUE(loadWithOpaqueOpenings());
	ConstructionWorld cw;
	const SegmentId wall	= buildWall(cw, {1500, 0}, {1500, 3000});
	const OpeningId shutter = addBuiltOpening(cw, wall, 0.5F, "Shutter");
	for (const glm::vec2 where : {glm::vec2{0.5F, 1.5F}, glm::vec2{2.5F, 1.5F}}) {
		World		  world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& sys = world.registerSystem<VisionSystem>();
		sys.setConstructionWorld(&cw);
		const EntityID observer = spawnObserver(world, where);
		tick(sys);
		const Memory* mem = world.getComponent<Memory>(observer);
		ASSERT_NE(mem, nullptr);
		EXPECT_TRUE(mem->knowsOpening(shutter)) << "from x = " << where.x;
	}
}

// An opaque opening, or a shut door, at the middle of a heavy wall that runs at a slant, seen head on: its face
// span stays outside the wall's outlined face, and the leaf's, though all are rounded to the millimetre.
TEST_F(VisionSystemTest, OpaqueOpeningOnASlantedWallSeenHeadOnRemembered) {
	ASSERT_TRUE(loadWithOpaqueOpenings());
	for (const char* type : {"Shutter", "SolidDoor"}) {
		SCOPED_TRACE(type);
		ConstructionWorld cw;
		const SegmentId	  wall = buildWall(cw, {0, 0}, {1037, 1779}, "Heavy");
		const OpeningId	  opening = addBuiltOpening(cw, wall, 0.5F, type);

		World world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& sys = world.registerSystem<VisionSystem>();
		sys.setConstructionWorld(&cw);
		const EntityID observer = spawnObserver(world, {6.566F, -2.636F}); // 7 m off the right face's middle
		tick(sys);
		const Memory* mem = world.getComponent<Memory>(observer);
		ASSERT_NE(mem, nullptr);
		EXPECT_TRUE(mem->knowsSegment(wall));
		EXPECT_TRUE(mem->knowsOpening(opening));
	}
}

// Seeing a wall's end doesn't teach him the door in it: a door is known only once he has seen the door.
TEST_F(VisionSystemTest, AWallSeenByItsEndDoesNotTeachItsDoor) {
	ConstructionWorld cw;
	const SegmentId north = buildWall(cw, {0, 0}, {6000, 0});
	buildWall(cw, {0, 0}, {0, 4000});
	const OpeningId door = addBuiltOpening(cw, north, 0.25F, "Door");

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);
	const EntityID observer = spawnObserver(world, {-1.5F, 2.0F}); // west of the west wall
	tick(sys);
	const Memory* mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	ASSERT_TRUE(mem->knowsSegment(north));
	EXPECT_FALSE(mem->knowsOpening(door));

	ecs::setPosition(world, observer, kLanding + glm::vec2{1.5F, -2.0F}); // facing the door
	tick(sys);
	EXPECT_TRUE(mem->knowsOpening(door));
}

// Openings on a wall hidden behind another are not seen through it, by either face: a door
// and a shutter on the hidden wall, a solid wall between them and the observer.
TEST_F(VisionSystemTest, OpeningsBehindAWallNotRemembered) {
	ASSERT_TRUE(loadWithOpaqueOpenings());
	ConstructionWorld cw;
	buildWall(cw, {1500, -3000}, {1500, 6000});
	const SegmentId hidden	= buildWall(cw, {3000, 0}, {3000, 3000});
	const OpeningId door	= addBuiltOpening(cw, hidden, 0.3F, "Door");
	const OpeningId shutter = addBuiltOpening(cw, hidden, 0.75F, "Shutter");

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);
	const EntityID observer = spawnObserver(world, {0.5F, 1.5F});
	tick(sys);
	const Memory* mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	EXPECT_FALSE(mem->knowsSegment(hidden));
	EXPECT_FALSE(mem->knowsOpening(door));
	EXPECT_FALSE(mem->knowsOpening(shutter));
}

// A long wall whose endpoints are beyond the sight radius but whose span the
// observer faces is still seen, via the ring-edge crossing fallback. Endpoint-only
// tests would miss it.
TEST_F(VisionSystemTest, LongWallSeenViaEdgeCrossing) {
	ConstructionWorld cw;
	// A 40m-long vertical wall at x=2m, y in [-20m, 20m]. With a 5m sight radius from
	// (0,0) both endpoints (~20m away) are far out of range, but the wall passes 2m in
	// front of the observer -- its midspan is the polygon boundary the observer sees.
	SegmentId wall = buildWall(cw, {2000, -20000}, {2000, 20000});

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	world.getComponent<Memory>(observer)->sightRadius = 5.0F; // endpoints fall outside this

	tick(sys);

	const Memory* mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	EXPECT_TRUE(mem->knowsSegment(wall)) << "long wall span must be seen via the edge-crossing fallback";
}

// The middle of a wall, seen through a gap that hides both its ends and lets few rays by, is seen however their hits on it
// are rounded, and the wall behind it is not.
TEST_F(VisionSystemTest, WallSeenThroughAGapHoweverItsHitsRoundAndTheOneBehindHidden) {
	int unseen = 0;
	int seenThrough = 0;
	for (int turn = 0; turn < 120; ++turn) {
		const double	 angle = 0.05 * turn + 0.013;
		const glm::dvec2 along{std::cos(angle), std::sin(angle)};
		const glm::dvec2 away{-along.y, along.x};
		const auto		 at = [&](double onward, double outward) {
			  const glm::dvec2 spot = along * onward + away * outward;
			  return Vec2i64{std::llround(spot.x), std::llround(spot.y)};
		};
		ConstructionWorld cw;
		const double	  distance = 3800.0 + 23.0 * turn;
		buildWall(cw, at(-6'000, 3'000), at(-150, 3'000));
		buildWall(cw, at(150, 3'000), at(6'000, 3'000));
		const SegmentId	  wall = buildWall(cw, at(-5'000, distance), at(5'000, distance));
		const SegmentId	  behind = buildWall(cw, at(-4'500, distance + 400), at(4'500, distance + 400));

		World world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& sys = world.registerSystem<VisionSystem>();
		sys.setConstructionWorld(&cw);
		const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
		tick(sys);
		const Memory* mem = world.getComponent<Memory>(observer);
		unseen += mem->knowsSegment(wall) ? 0 : 1;
		seenThrough += mem->knowsSegment(behind) ? 1 : 0;
	}
	EXPECT_EQ(unseen, 0);
	EXPECT_EQ(seenThrough, 0);
}

// Sight ends a few millimetres past a wall's face, behind a gap. The clip to the rim moves the view's side off the face by
// more than a hit's rounding does, and the wall is seen all the same.
TEST_F(VisionSystemTest, WallSeenWhereSightEndsAtItsFace) {
	struct Case {
		double angle, halfGap, toGap, toWall;
		float  sightMeters;
	};
	for (const Case& at : {Case{5.34799, 325, 3440, 6017, 5.925F}, Case{2.17539, 277, 2426, 7254, 7.164F}, Case{4.84257, 360, 4753, 6914, 6.82F}}) {
		const glm::dvec2 along{std::cos(at.angle), std::sin(at.angle)};
		const auto		 spot = [&](double onward, double outward) {
			  const glm::dvec2 millimeters = along * onward + glm::dvec2{-along.y, along.x} * outward;
			  return Vec2i64{std::llround(millimeters.x), std::llround(millimeters.y)};
		};
		ConstructionWorld cw;
		buildWall(cw, spot(-6'000, at.toGap), spot(-at.halfGap, at.toGap));
		buildWall(cw, spot(at.halfGap, at.toGap), spot(6'000, at.toGap));
		const SegmentId wall = buildWall(cw, spot(-5'000, at.toWall), spot(5'000, at.toWall));

		World world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& sys = world.registerSystem<VisionSystem>();
		sys.setConstructionWorld(&cw);
		const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
		world.getComponent<Memory>(observer)->sightRadius = at.sightMeters;
		tick(sys);
		EXPECT_TRUE(world.getComponent<Memory>(observer)->knowsSegment(wall)) << "at angle " << at.angle;
	}
}

// The structure pass skips the walls' back faces and finds the same walls as testing every
// edge would: from each eye of a grid round a room with a door and a window, an L corner and a
// T junction, the walls seen are those with an edge on, across, or along the sight polygon.
TEST_F(VisionSystemTest, StructurePassSkippingBackFacesSeesTheSameWalls) {
	ConstructionWorld cw;
	const SegmentId north = buildWall(cw, {0, 0}, {4000, 0});
	const SegmentId east  = buildWall(cw, {4000, 0}, {4000, 4000});
	buildWall(cw, {4000, 4000}, {0, 4000});
	buildWall(cw, {0, 4000}, {0, 0});
	addBuiltOpening(cw, north, 0.5F, "Door");
	addBuiltOpening(cw, east, 0.5F, "Window");
	buildWall(cw, {7000, 0}, {11000, 0});
	buildWall(cw, {11000, 0}, {11000, 3000});
	buildWall(cw, {7000, 6000}, {11000, 6000});
	buildWall(cw, {9000, 6000}, {9000, 9000});

	// Whether a side of the outline runs along an edge: what they share ends at an end of one that is near the other.
	const auto runsAlong = [](const geometry::OccluderSegment& edge, const Vec2i64& from, const Vec2i64& to, std::int64_t nearMm, double acrossMm) {
		std::vector<Vec2i64> shared;
		for (const Vec2i64& end : {from, to}) {
			if (geometry::withinDistanceOfSegment(end, edge.a, edge.b, nearMm)) {
				shared.push_back(end);
			}
		}
		for (const Vec2i64& end : {edge.a, edge.b}) {
			if (geometry::withinDistanceOfSegment(end, from, to, nearMm)) {
				shared.push_back(end);
			}
		}
		const auto lengthOf = [](const Vec2i64& point) { return std::hypot(static_cast<double>(point.x), static_cast<double>(point.y)); };
		double	   across = 0.0;
		for (const Vec2i64& first : shared) {
			for (const Vec2i64& second : shared) {
				const double turn = static_cast<double>(first.x) * static_cast<double>(second.y) -
									static_cast<double>(first.y) * static_cast<double>(second.x);
				across = std::max(across, std::abs(turn) / std::max({lengthOf(first), lengthOf(second), 1.0}));
			}
		}
		return across >= acrossMm;
	};

	constexpr float kSightMeters = 6.0F;
	constexpr float kGridMeters	 = 0.7F;
	int				differ		 = 0;
	for (float x = -2.0F; x <= 13.0F; x += kGridMeters) {
		for (float y = -2.0F; y <= 10.0F; y += kGridMeters) {
			World		  world;
			world.registerSystem<TimeSystem>(testPlanetClock());
			VisionSystem& sys = world.registerSystem<VisionSystem>();
			sys.setConstructionWorld(&cw);
			const EntityID observer							 = spawnObserver(world, {x, y});
			world.getComponent<Memory>(observer)->sightRadius = kSightMeters;
			tick(sys);
			const auto shape = sys.sightShape(observer);
			ASSERT_TRUE(shape.has_value());
			// The walls surely in sight, and those that may be by a hair.
			std::set<SegmentId> sure;
			std::set<SegmentId> possible;
			if (shape->polygon != nullptr) {
				const std::int64_t	 radiusMm = std::llround(static_cast<double>(shape->radius) * 1000.0);
				const geometry::Ring sight	  = geometry::starClippedToConvex(*shape->polygon, {0, 0}, geometry::sightPolygon({0, 0}, radiusMm));
				for (const auto& [wall, edge] : sys.walls().wallEdges(*sys.sightBodies(observer)->bodies, radiusMm)) {
					bool seen = geometry::pointInPolygon(edge.a, sight) != geometry::PointInPolygon::Outside ||
								geometry::pointInPolygon(edge.b, sight) != geometry::PointInPolygon::Outside;
					bool maybeSeen = false;
					for (std::size_t side = 0; side < sight.size() && !seen; ++side) {
						const Vec2i64& from = sight[side];
						const Vec2i64& to = sight[(side + 1) % sight.size()];
						const bool	   facesEye = !geometry::globe::SightBodies::facesAway(edge);
						seen = geometry::intersectSegments(edge.a, edge.b, from, to).relation != geometry::SegmentRelation::Disjoint ||
							   (facesEye && runsAlong(edge, from, to, 1, 8.0));
						maybeSeen |= facesEye && runsAlong(edge, from, to, 3, 2.0);
					}
					if (seen) {
						sure.insert(wall);
					}
					if (seen || maybeSeen) {
						possible.insert(wall);
					}
				}
			}
			const std::set<SegmentId> found(shape->segmentsSeen->begin(), shape->segmentsSeen->end());
			if ((!std::ranges::includes(found, sure) || !std::ranges::includes(possible, found)) && ++differ <= 5) {
				ADD_FAILURE() << "from (" << x << ", " << y << ") the pass sees " << found.size() << " walls, every edge "
							  << sure.size() << " to " << possible.size();
			}
		}
	}
	EXPECT_EQ(differ, 0);
}

// An outdoor observer (no walls in range) records no structures.
TEST_F(VisionSystemTest, OutdoorObserverRecordsNoStructures) {
	ConstructionWorld cw;
	buildWall(cw, {50000, 0}, {50000, 3000}); // 50m away, far outside default sight radius

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.0F, 0.0F});

	tick(sys);

	const Memory* mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	EXPECT_EQ(mem->knownSegmentCount(), 0u) << "no walls in range => no structures recorded";
	EXPECT_EQ(sys.polygonBuildCount(), 0u) << "no occluder in range => outdoor fast path, no polygon";
}

// rememberSegment returns true on first discovery, false on repeat.
TEST_F(VisionSystemTest, RememberSegmentReturnsTrueOnce) {
	Memory mem;
	EXPECT_TRUE(mem.rememberSegment(42));
	EXPECT_FALSE(mem.rememberSegment(42));
	EXPECT_TRUE(mem.knowsSegment(42));
	EXPECT_EQ(mem.knownSegmentCount(), 1u);
}

// --- Stale-memory reconciliation (Pass: continuous away-from-target corrector) -

// Observer discovers a placed entity via a normal tick, the entity is then removed
// from the placement index (destructive harvest / pickup), and on the next tick --
// with the spot still in view -- the observer forgets it.
TEST_F(VisionSystemTest, RemovedEntityInViewIsForgotten) {
	AssetRegistry&						reg = AssetRegistry::Get();
	PlacementExecutor					executor(reg);

	const glm::vec2 targetPos{3.0F, 0.0F};
	placeTargets(executor, {targetPos});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);

	EntityID observer = spawnObserver(world, {0.0F, 0.0F});

	tick(sys);
	ASSERT_TRUE(remembers(world, observer, targetPos)) << "precondition: observer discovers the placed entity";

	// Destructive removal: gone from the index.
	const ChunkCoordinate coord = (kLanding + glm::vec2(targetPos.x, targetPos.y)).chunk();
	ASSERT_TRUE(executor.removeEntity(coord, kLanding + targetPos, kTargetDefName));

	tick(sys);
	EXPECT_FALSE(remembers(world, observer, targetPos)) << "seeing the empty spot must forget the stale entry";
}

// One of two alike a hand apart across a chunk line is forgotten once it is gone: the other is not taken for it.
TEST_F(VisionSystemTest, RemovedEntityIsNotTakenForItsLikeAcrossAChunkLine) {
	PlacementExecutor executor(AssetRegistry::Get());
	// The chunk line east of the landing.
	const ChunkCoordinate landingChunk = kLanding.chunk();
	float inside = 0.0F;
	float outside = 1000.0F;
	ASSERT_NE((kLanding + glm::vec2(outside, 0.0F)).chunk(), landingChunk);
	while (outside - inside > 0.001F) {
		const float middle = (inside + outside) / 2.0F;
		((kLanding + glm::vec2(middle, 0.0F)).chunk() == landingChunk ? inside : outside) = middle;
	}
	const glm::vec2 west{inside - 0.05F, 0.0F};
	const glm::vec2 east{outside + 0.05F, 0.0F};
	placeTargets(executor, {west, east});

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);
	const EntityID observer = spawnObserver(world, east + glm::vec2(3.0F, 3.0F));

	tick(sys);
	ASSERT_TRUE(remembers(world, observer, west));
	ASSERT_TRUE(remembers(world, observer, east));
	ASSERT_NE((kLanding + west).chunk(), (kLanding + east).chunk());

	ASSERT_TRUE(executor.removeEntity((kLanding + west).chunk(), kLanding + west, kTargetDefName));
	tick(sys);
	EXPECT_FALSE(remembers(world, observer, west));
	EXPECT_TRUE(remembers(world, observer, east));
}

// An entity still present in the index (e.g. on a regrowth cooldown -- cooldown
// lives in a separate map, the entity stays indexed) is NOT forgotten.
TEST_F(VisionSystemTest, PresentEntityInViewIsKept) {
	AssetRegistry&						reg = AssetRegistry::Get();
	PlacementExecutor					executor(reg);

	const glm::vec2 targetPos{3.0F, 0.0F};
	placeTargets(executor, {targetPos});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);

	EntityID observer = spawnObserver(world, {0.0F, 0.0F});

	tick(sys);
	ASSERT_TRUE(remembers(world, observer, targetPos));

	// Put it on cooldown: still in the index, just not harvestable -> must be kept.
	executor.startRegrowth(kLanding + targetPos, reg.getDefNameId(kTargetDefName), 0.0, 30.0);
	ASSERT_TRUE(executor.regrowthReadyAt(kLanding + targetPos, reg.getDefNameId(kTargetDefName), 0.0).has_value());

	tick(sys);
	EXPECT_TRUE(remembers(world, observer, targetPos)) << "a cooldowned (still-indexed) entity must not be forgotten";
}

// An entity the observer cannot currently see is NOT forgotten even after removal:
// here a solid wall stands between observer and the (removed) spot. You only forget
// what you can see is gone.
TEST_F(VisionSystemTest, RemovedButOccludedEntityIsKept) {
	ConstructionWorld cw;
	buildWall(cw, {1500, 0}, {1500, 3000}); // vertical wall at x=1.5m, y in [0,3]

	AssetRegistry&						reg = AssetRegistry::Get();
	PlacementExecutor					executor(reg);

	// Target east of the wall, directly behind it from the observer's view.
	const glm::vec2 targetPos{2.5F, 1.5F};
	placeTargets(executor, {targetPos});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);

	EntityID observer = spawnObserver(world, {0.5F, 1.5F}); // west of wall

	tick(sys);
	// The wall hides it from discovery in the first place, so seed memory directly:
	// the colonist remembers it from before the wall (or from a different vantage).
	Memory* mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	mem->rememberWorldEntity(
		kLanding + targetPos, reg.getDefNameId(kTargetDefName),
		reg.getCapabilityMask(reg.getDefNameId(kTargetDefName)));
	ASSERT_TRUE(remembers(world, observer, targetPos));

	// Remove it from the world. The observer still can't SEE the spot (wall).
	const ChunkCoordinate coord = (kLanding + glm::vec2(targetPos.x, targetPos.y)).chunk();
	ASSERT_TRUE(executor.removeEntity(coord, kLanding + targetPos, kTargetDefName));

	tick(sys);
	EXPECT_TRUE(remembers(world, observer, targetPos)) << "can't see behind the wall -> must not forget";
}

// An entity outside the sight radius is NOT forgotten even after removal.
TEST_F(VisionSystemTest, RemovedButOutOfRadiusEntityIsKept) {
	AssetRegistry&						reg = AssetRegistry::Get();
	PlacementExecutor					executor(reg);

	// Well beyond the default 30m sight radius.
	const glm::vec2 targetPos{100.0F, 0.0F};
	placeTargets(executor, {targetPos});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);

	EntityID observer = spawnObserver(world, {0.0F, 0.0F});
	Memory*	 mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	mem->rememberWorldEntity(
		kLanding + targetPos, reg.getDefNameId(kTargetDefName),
		reg.getCapabilityMask(reg.getDefNameId(kTargetDefName)));
	ASSERT_TRUE(remembers(world, observer, targetPos));

	const ChunkCoordinate coord = (kLanding + glm::vec2(targetPos.x, targetPos.y)).chunk();
	ASSERT_TRUE(executor.removeEntity(coord, kLanding + targetPos, kTargetDefName));

	tick(sys);
	EXPECT_TRUE(remembers(world, observer, targetPos)) << "out of sight radius -> must not forget";
}

// Shore memory entries are synthetic terrain, never reconciled away: even with
// placement data wired and the spot in view, the shore entry survives.
TEST_F(VisionSystemTest, ShoreNeverReconciled) {
	AssetRegistry&						reg = AssetRegistry::Get();
	PlacementExecutor					executor(reg);
	// Store an EMPTY placement index for the shore's chunk so reconciliation's index path is
	// genuinely live (getChunkIndex returns non-null). A placement entity here would
	// be forgotten; the shore entry must survive via the shore exemption, not
	// merely because no index exists.
	{
		assets::AsyncChunkPlacementResult emptyChunk{};
		emptyChunk.coord = fromLanding(2.0, 0.0).chunk();
		executor.storeChunkResult(std::move(emptyChunk));
	}

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);

	EntityID observer = spawnObserver(world, {0.0F, 0.0F});

	// Run a tick so the system registers its synthetic shore def and we can look up id.
	tick(sys);

	const uint32_t shoreId = reg.getDefNameId("Terrain_Shore");
	ASSERT_NE(shoreId, 0u);
	const glm::vec2 shorePos{2.0F, 0.0F}; // in view, in the (empty) placed chunk
	Memory*			mem = world.getComponent<Memory>(observer);
	ASSERT_NE(mem, nullptr);
	mem->rememberWorldEntity(kLanding + shorePos, shoreId, reg.getCapabilityMask(shoreId));
	ASSERT_TRUE(mem->knowsWorldEntity(kLanding + shorePos, shoreId));

	tick(sys);
	EXPECT_TRUE(mem->knowsWorldEntity(kLanding + shorePos, shoreId)) << "the shore is terrain, never reconciled away";
}

// Piles and storage containers live only in the ECS, never in the placement index. Seen by pass 2 each tick, they
// stay remembered without a memory write: the set of remembered entities doesn't change, so
// worldEntityChanges holds. One destroyed while in view is forgotten on the next tick.
TEST_F(VisionSystemTest, EcsEntitiesInViewAreKeptWithoutChurn) {
	AssetRegistry&						reg = AssetRegistry::Get();
	PlacementExecutor					executor(reg);
	const glm::vec2						placedPos{6.0F, 6.0F};
	placeTargets(executor, {placedPos}); // a live index for the chunk the pile and storage container stand in

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);

	const glm::vec2 pilePos{3.0F, 1.0F};
	const glm::vec2 containerPos{1.0F, 3.0F};
	const EntityID	pile = spawnTarget(world, pilePos);
	spawnTarget(world, containerPos);
	const EntityID observer = spawnObserver(world, {0.5F, 0.5F});
	const Memory*  mem = world.getComponent<Memory>(observer);

	tick(sys);
	ASSERT_TRUE(remembers(world, observer, pilePos));
	ASSERT_TRUE(remembers(world, observer, containerPos));
	ASSERT_TRUE(remembers(world, observer, placedPos));
	const std::uint64_t version = mem->worldEntityChanges.version();

	for (int i = 0; i < 4; ++i) {
		tick(sys);
	}
	EXPECT_EQ(mem->worldEntityChanges.version(), version) << "an unchanged pile and storage container in view write nothing to memory";
	EXPECT_TRUE(remembers(world, observer, pilePos));
	EXPECT_TRUE(remembers(world, observer, containerPos));

	world.destroyEntity(pile);
	tick(sys);
	EXPECT_FALSE(remembers(world, observer, pilePos)) << "a pile gone from in view is forgotten";
	EXPECT_TRUE(remembers(world, observer, containerPos));
	EXPECT_TRUE(remembers(world, observer, placedPos));
}

// The parts of sight are timed, and the looks counted, only while movers are timed.
TEST_F(VisionSystemTest, SightIsCountedByPartOnlyWhileMoversAreTimed) {
	PlacementExecutor executor(AssetRegistry::Get());
	const glm::vec2	  plantPos{6.0F, 6.0F};
	placeTargets(executor, {plantPos});
	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);
	spawnObserver(world, {0.5F, 0.5F});
	spawnTarget(world, {3.0F, 1.0F});

	tick(sys);
	EXPECT_EQ(sys.sightCounts().passes, 0U);
	EXPECT_EQ(sys.sightCounts().looks, 0U);
	EXPECT_EQ(sys.sightCounts().milliseconds, 0.0);

	world.timeMovers(true);
	constexpr std::uint64_t kPasses = 200;
	for (std::uint64_t pass = 0; pass < kPasses; ++pass) {
		tick(sys);
	}
	const SightCounts& counts = sys.sightCounts();
	EXPECT_EQ(counts.passes, kPasses);
	EXPECT_EQ(counts.looks, kPasses);
	double parts = 0.0;
	for (const double part : counts.partMilliseconds) {
		parts += part;
	}
	EXPECT_LE(parts, counts.milliseconds * 1.0001);
	EXPECT_GT(parts, counts.milliseconds * 0.5);

	world.timeMovers(false);
	const double before = counts.milliseconds;
	tick(sys);
	EXPECT_EQ(counts.passes, kPasses);
	EXPECT_EQ(counts.milliseconds, before);
}

// A look is unchanged when he stands where he last looked from and only movers have changed in his reach.
TEST_F(VisionSystemTest, OnlyALookThatCouldFindNothingNewCountsAsUnchanged) {
	PlacementExecutor executor(AssetRegistry::Get());
	const glm::vec2	  plantPos{6.0F, 6.0F};
	placeTargets(executor, {plantPos});
	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);
	const EntityID observer = spawnObserver(world, {0.5F, 0.5F});
	const EntityID pile = spawnTarget(world, {3.0F, 1.0F});
	const EntityID crate = spawnTarget(world, {1.0F, 3.0F});
	world.addComponent<Packaged>(crate, Packaged{});
	ConstructionWorld walls;
	sys.setConstructionWorld(&walls);
	const EntityID mover = world.createEntity();
	ecs::setPosition(world, mover, kLanding + glm::vec2(2.0F, 2.0F));
	Appearance appearance;
	appearance.defName = kMoverDefName;
	world.addComponent<Appearance>(mover, appearance);
	world.addComponent<AgentRadius>(mover, AgentRadius{});

	world.timeMovers(true);
	const auto lookAgain = [&] {
		sys.resetSightCounts();
		tick(sys);
		return std::pair(sys.sightCounts().stoodStill, sys.sightCounts().unchanged);
	};
	const std::pair<std::uint64_t, std::uint64_t> kMoved{0, 0};
	const std::pair<std::uint64_t, std::uint64_t> kChanged{1, 0};
	const std::pair<std::uint64_t, std::uint64_t> kUnchanged{1, 1};
	EXPECT_EQ(lookAgain(), kMoved) << "his first";
	EXPECT_EQ(lookAgain(), kUnchanged);

	ecs::setPosition(world, mover, kLanding + glm::vec2(2.0F, 3.0F));
	EXPECT_EQ(lookAgain(), kUnchanged) << "a mover walked";

	ecs::setPosition(world, pile, kLanding + glm::vec2(3.0F, 2.0F));
	EXPECT_EQ(lookAgain(), kChanged) << "a thing moved";
	EXPECT_EQ(lookAgain(), kUnchanged);

	ASSERT_TRUE(executor.removeEntity((kLanding + plantPos).chunk(), kLanding + plantPos, kTargetDefName));
	EXPECT_EQ(lookAgain(), kChanged) << "a plant went";
	EXPECT_EQ(lookAgain(), kUnchanged);

	world.getComponent<Memory>(observer)->forgetWorldEntity(kLanding + glm::vec2(3.0F, 2.0F), AssetRegistry::Get().getDefNameId(kTargetDefName));
	EXPECT_EQ(lookAgain(), kChanged) << "he forgot something";
	EXPECT_EQ(lookAgain(), kUnchanged);

	world.getComponent<Packaged>(crate)->beingCarried = true;
	EXPECT_EQ(lookAgain(), kChanged) << "a crate was lifted";
	EXPECT_EQ(lookAgain(), kUnchanged);

	buildWall(walls, {-5000, 0}, {-5000, 3000});
	EXPECT_EQ(lookAgain(), kChanged) << "a wall was built, and his sight shape with it";
	EXPECT_EQ(lookAgain(), kUnchanged);

	ecs::setPosition(world, observer, kLanding + glm::vec2(0.6F, 0.5F));
	EXPECT_EQ(lookAgain(), kMoved) << "he moved";
}

// Ground that lands without a plant he remembers there has him forget it, though there is no plant to read before or after.
TEST_F(VisionSystemTest, ALookThatForgetsSomethingIsNotUnchanged) {
	PlacementExecutor executor(AssetRegistry::Get());
	const glm::vec2	  plantPos{6.0F, 6.0F};
	World			  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);
	const EntityID observer = spawnObserver(world, {0.5F, 0.5F});
	const uint32_t target = AssetRegistry::Get().getDefNameId(kTargetDefName);
	world.getComponent<Memory>(observer)->rememberWorldEntity(kLanding + plantPos, target, AssetRegistry::Get().getCapabilityMask(target));

	world.timeMovers(true);
	tick(sys);
	tick(sys);
	ASSERT_EQ(sys.sightCounts().unchanged, 1U);
	ASSERT_TRUE(remembers(world, observer, plantPos));

	placeTargets(executor, {plantPos});
	const ChunkCoordinate chunk = (kLanding + plantPos).chunk();
	ASSERT_TRUE(executor.removeEntity(chunk, kLanding + plantPos, kTargetDefName));
	tick(sys);
	EXPECT_FALSE(remembers(world, observer, plantPos));
	EXPECT_EQ(sys.sightCounts().unchanged, 1U);
	tick(sys);
	EXPECT_EQ(sys.sightCounts().unchanged, 2U);
}

// A colonist who looks where he remembers a pile and sees it gone knows it is gone while another still remembers it, and no
// longer once something lies there again in his sight.
TEST_F(VisionSystemTest, WhoeverSeesAPileGoneKnowsItIsGone) {
	AssetRegistry&	  reg = AssetRegistry::Get();
	const uint32_t	  target = reg.registerSyntheticDefinition("Test_VisionPile", static_cast<uint16_t>(1U << static_cast<unsigned>(CapabilityType::Carryable)));
	const auto		  spawnPile = [&](World& world, glm::vec2 at) {
		const EntityID pile = spawnTarget(world, at);
		world.getComponent<Appearance>(pile)->defName = "Test_VisionPile";
		return pile;
	};
	PlacementExecutor executor(reg);
	placeTargets(executor, {{6.0F, 6.0F}}); // a live index for the chunk the pile lies in

	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);

	const glm::vec2 pilePos{3.0F, 1.0F};
	const EntityID	pile = spawnPile(world, pilePos);
	const EntityID	bob = spawnObserver(world, {0.5F, 0.5F});
	const EntityID	ann = spawnObserver(world, {0.5F, 90.0F});
	joinColony(world, bob);
	joinColony(world, ann);
	world.getComponent<Memory>(ann)->rememberWorldEntity(kLanding + pilePos, target, reg.getCapabilityMask(target));
	tick(sys);
	ASSERT_TRUE(world.getComponent<Memory>(bob)->knowsWorldEntity(kLanding + pilePos, target));

	world.destroyEntity(pile);
	tick(sys);
	EXPECT_EQ(world.getComponent<Memory>(bob)->knownGone, std::vector<ecs::PlaceKey>{ecs::placeKey(kLanding + pilePos, target)});
	EXPECT_TRUE(world.getComponent<Memory>(ann)->knowsWorldEntity(kLanding + pilePos, target)) << "she hasn't looked";

	spawnPile(world, pilePos);
	tick(sys);
	EXPECT_TRUE(world.getComponent<Memory>(bob)->knownGone.empty());
}

// A crated item is used for nothing (a crated bed is no bed), so it is not remembered; one the player
// re-crates where it stood is forgotten, and remembered again once it is set up.
TEST_F(VisionSystemTest, CratedItemIsNotRememberedAndRecratingForgetsIt) {
	AssetRegistry&						reg = AssetRegistry::Get();
	PlacementExecutor					executor(reg);
	placeTargets(executor, {{6.0F, 6.0F}}); // a live index for the chunk the item stands in

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);

	const glm::vec2 itemPos{3.0F, 1.0F};
	const EntityID	item = spawnTarget(world, itemPos);
	world.addComponent<Packaged>(item, Packaged{});
	const EntityID observer = spawnObserver(world, {0.5F, 0.5F});

	tick(sys);
	EXPECT_FALSE(remembers(world, observer, itemPos)) << "a crate is not remembered as what it holds";
	const Memory&  memory = *world.getComponent<Memory>(observer);
	const uint32_t inside = reg.getDefNameId(world.getComponent<Appearance>(item)->defName);
	const auto	   lying = [&] { return placeKey(world.getComponent<Location>(item)->point, inside); };
	EXPECT_TRUE(memory.knowsCrate(item, lying())) << "it is known as a crate";
	EXPECT_TRUE(memory.knownDynamicEntities.empty()) << "and as nobody";
	const std::uint64_t version = memory.worldEntityChanges.version();
	tick(sys);
	EXPECT_EQ(memory.worldEntityChanges.version(), version) << "seen again where it was, it writes nothing";

	const world::WorldPoint first = world.getComponent<Location>(item)->point;
	world.getComponent<Packaged>(item)->beingCarried = true;
	setPosition(world, item, first + glm::vec2{1.0F, 0.0F});
	tick(sys);
	EXPECT_FALSE(memory.knowsCrate(item, lying())) << "one in somebody's arms is not seen where it was lifted";
	world.getComponent<Packaged>(item)->beingCarried = false;
	tick(sys);
	EXPECT_TRUE(memory.knowsCrate(item, lying())) << "set down in sight, it is known there";
	setPosition(world, item, first);

	world.removeComponent<Packaged>(item);
	tick(sys);
	EXPECT_TRUE(remembers(world, observer, itemPos)) << "set up, it is";
	EXPECT_TRUE(memory.knownCrates.empty()) << "and no longer a crate";

	world.addComponent<Packaged>(item, Packaged{});
	tick(sys);
	EXPECT_FALSE(remembers(world, observer, itemPos)) << "re-crated where it stood, it is forgotten";
}

// Pass 3: every shore point within sight is remembered as the drinkable Terrain_Shore, and none beyond it or behind a
// wall; each stands on land at the water's edge. The same at every place.
TEST_F(VisionSystemTest, ShorePointsInSightAreRemembered) {
	for (const world::test::TestPlace& place : world::test::kTestPlaces) {
		SCOPED_TRACE(place.name);
		const world::WorldPoint					 middle = world::test::pointAt(place);
		const world::Frame						 frame = world::Frame::at(middle);
		world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
		// A straight shore 12 m south of him, 100 m long, the water beyond it.
		ground.addLake({.shore = frame.point(glm::dvec2(0.0, 12.0)).place(), .heading = std::numbers::pi, .shoreMeters = 100.0});
		ground.stand(middle.place(), 100.0);
		placeEveryChunk(ground.keeper());
		const std::vector<geometry::globe::Place> shore =
			ground.keeper().shorePointsNear(middle.place(), 80.0, world::globe::GroundScope::Simulation);
		ASSERT_GT(shore.size(), 80U) << "the lake's shore, a point a meter";

		ConstructionWorld		  construction;
		const SegmentCommitResult wall = construction.commitSegment(
			frame,
			{5000, 10000},
			{15000, 10000},
			"Wood",
			"Standard",
			kInvalidFoundation,
			construction.version()
		);
		ASSERT_TRUE(wall.ok());
		for (const SegmentId id : wall.createdSegments) {
			construction.setSegmentState(id, FoundationState::Built);
		}
		World world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& sys = world.registerSystem<VisionSystem>();
		sys.setGround(&ground.keeper());
		const EntityID observer = spawnObserver(world, {0.0F, 0.0F});
		ecs::setPosition(world, observer, middle);
		tick(sys);

		const uint32_t shoreId = AssetRegistry::Get().getDefNameId("Terrain_Shore");
		ASSERT_NE(shoreId, 0u);
		const Memory* mem = world.getComponent<Memory>(observer);
		ASSERT_NE(mem, nullptr);
		int inSight = 0;
		for (const world::WorldPoint at : shore) {
			const bool seen = world::distanceMeters(middle, at) <= mem->sightRadius;
			inSight += seen ? 1 : 0;
			const glm::vec2 meters = world::offset(middle, at);
			EXPECT_EQ(mem->knowsWorldEntity(at, shoreId), seen) << meters.x << ", " << meters.y;
			const double toWater = ground.keeper().metersToWater(at.place(), 5.0, world::globe::GroundScope::Simulation);
			EXPECT_GT(toWater, 0.0) << meters.x << ", " << meters.y;
			EXPECT_LE(toWater, 0.301) << meters.x << ", " << meters.y;
		}
		EXPECT_GT(inSight, 20);

		sys.setConstructionWorld(&construction);
		const EntityID walled = spawnObserver(world, {0.0F, 0.0F});
		ecs::setPosition(world, walled, middle);
		tick(sys);
		const Memory& behindWall = *world.getComponent<Memory>(walled);
		for (const world::WorldPoint at : shore) {
			const glm::vec2 meters = world::offset(middle, at);
			if (meters.y > 13.0F) {
				continue; // the far shore
			}
			if (meters.x > 8.0F && meters.x < 14.0F) {
				EXPECT_FALSE(behindWall.knowsWorldEntity(at, shoreId)) << "behind the wall, " << meters.x << ", " << meters.y;
			} else if (std::abs(meters.x) < 4.0F) {
				EXPECT_TRUE(behindWall.knowsWorldEntity(at, shoreId)) << "past its end, " << meters.x << ", " << meters.y;
			}
		}
	}
}

// --- Landing memory (player-visibility.md 3.8) --------------------------------

// The landing crew knows the landing area at tick 0: placed and ECS things 100 m from the drop,
// far past his own sight, and nothing past kLandingSightMeters. A thing the landing cleared from
// round the crew before the call is not remembered. It is the plain disc the seen record commits
// (sight-softening.md 5.3): a wall between the drop and a thing hides nothing, and no structure is
// remembered.
TEST_F(VisionSystemTest, LandingCrewKnowsTheLandingArea) {
	ConstructionWorld cw;
	const SegmentId	  wall = buildWall(cw, {250000, 195000}, {250000, 205000});
	const glm::vec2	  drop{200.0F, 200.0F};
	const glm::vec2	  nearPlaced = drop + glm::vec2{100.0F, 0.0F};
	const glm::vec2	  farPlaced = drop + glm::vec2{160.0F, 0.0F};
	const glm::vec2	  cleared = drop + glm::vec2{2.0F, 0.0F};
	AssetRegistry&	  reg = AssetRegistry::Get();
	PlacementExecutor executor(reg);
	placeTargets(executor, {nearPlaced, farPlaced, cleared});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);
	sys.setConstructionWorld(&cw);
	const glm::vec2 nearEcs = drop + glm::vec2{0.0F, 100.0F};
	const glm::vec2 farEcs = drop + glm::vec2{0.0F, -160.0F};
	spawnTarget(world, nearEcs);
	spawnTarget(world, farEcs);

	ASSERT_TRUE(executor.removeEntity((kLanding + glm::vec2(cleared.x, cleared.y)).chunk(), kLanding + cleared, kTargetDefName));
	const EntityID member = spawnObserver(world, drop + glm::vec2{0.5F, 0.0F});
	sys.rememberArea(member, kLanding + drop, NavigationSystem::kLandingSightMeters);

	EXPECT_TRUE(remembers(world, member, nearPlaced)) << "a placed thing 100 m from the drop, behind a wall";
	EXPECT_FALSE(world.getComponent<Memory>(member)->knowsSegment(wall)) << "no structure pass";
	EXPECT_TRUE(remembers(world, member, nearEcs)) << "an ECS thing 100 m from the drop";
	EXPECT_FALSE(remembers(world, member, farPlaced)) << "160 m is past the landing area";
	EXPECT_FALSE(remembers(world, member, farEcs)) << "160 m is past the landing area";
	EXPECT_FALSE(remembers(world, member, cleared)) << "cleared before the crew remembered the area";
	EXPECT_FALSE(sys.sightShape(member).has_value()) << "the landing is not his sight";
}

// A colonist who joins after the landing starts with his own sight only.
TEST_F(VisionSystemTest, LaterColonistDoesNotKnowTheLandingArea) {
	const glm::vec2						drop{200.0F, 200.0F};
	const glm::vec2						nearPlaced = drop + glm::vec2{100.0F, 0.0F};
	const glm::vec2						inSight = drop + glm::vec2{10.0F, 0.0F};
	PlacementExecutor					executor(AssetRegistry::Get());
	placeTargets(executor, {nearPlaced, inSight});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setGround(ecs::testing::openLand());
	sys.setPlacementData(&executor);
	const EntityID member = spawnObserver(world, drop);
	sys.rememberArea(member, kLanding + drop, NavigationSystem::kLandingSightMeters);
	tick(sys);

	const EntityID arrival = spawnObserver(world, drop);
	tick(sys);
	EXPECT_TRUE(remembers(world, arrival, inSight));
	EXPECT_FALSE(remembers(world, arrival, nearPlaced)) << "a later arrival was not in the crash";
	EXPECT_TRUE(remembers(world, member, nearPlaced)) << "the crew keeps the landing area past its first look";
}

// --- Movers -------------------------------------------------------------------

// Two colonists in sight of each other each remember the other: its kind, where it stood, and the game
// time of the sighting. Neither remembers itself, and neither becomes a world entity.
TEST_F(VisionSystemTest, MoverInSightIsRememberedWithKindPositionAndTime) {
	World		  world;
	TimeSystem&	  clock = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	clock.skipTime(42.0F);

	const EntityID first = spawnMover(world, {0.0F, 0.0F});
	const EntityID second = spawnMover(world, {5.0F, 0.0F});
	tick(sys);

	const KnownDynamicEntity* sighting = sightingOf(world, first, second);
	ASSERT_NE(sighting, nullptr);
	EXPECT_EQ(sighting->who, MoverName(second));
	EXPECT_EQ(sighting->defNameId, AssetRegistry::Get().getDefNameId(kMoverDefName));
	EXPECT_EQ(sighting->lastKnownPosition, fromLanding(5.0, 0.0));
	EXPECT_DOUBLE_EQ(sighting->lastSeenAt, clock.simulationSeconds());
	EXPECT_NE(sightingOf(world, second, first), nullptr) << "the other looks back";
	EXPECT_EQ(sightingOf(world, first, first), nullptr) << "a colonist does not record itself";
	EXPECT_EQ(world.getComponent<Memory>(first)->knownDynamicEntities.size(), 1u);
	EXPECT_EQ(world.getComponent<Memory>(first)->worldEntityCount(), 0u);
}

// The rule static things go by holds for movers: out of sight radius, or behind a wall, is unseen.
TEST_F(VisionSystemTest, MoverOutOfRangeOrBehindAWallIsNotRemembered) {
	ConstructionWorld cw;
	buildWall(cw, {1500, 0}, {1500, 3000});

	World		  world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	sys.setConstructionWorld(&cw);

	const EntityID observer = spawnMover(world, {0.5F, 1.5F});
	const EntityID behindWall = spawnMover(world, {2.5F, 1.5F});
	const EntityID farAway = spawnMover(world, {0.5F, 1.5F + kDefaultSightRadius + 5.0F});
	const EntityID sameSide = spawnMover(world, {0.5F, -3.0F});
	tick(sys);

	EXPECT_EQ(sightingOf(world, observer, behindWall), nullptr) << "a wall hides him";
	EXPECT_EQ(sightingOf(world, observer, farAway), nullptr) << "past sight radius";
	EXPECT_NE(sightingOf(world, observer, sameSide), nullptr);
}

// Pass 2 reads the movers near him from an index of 32 m cells. From where he stands, with movers in far
// cells too so the index reads only the cells his sight touches, one just inside his sight is seen and one just past it
// is not, in every direction; the same over the pole itself, and where three faces of the places' cube meet.
TEST_F(VisionSystemTest, MoversJustInsideSightAreSeenAndJustPastItAreNotAnywhere) {
	const auto expectRing = [](world::WorldPoint eye) {
		World world;
		world.registerSystem<TimeSystem>(testPlanetClock());
		VisionSystem& sys = world.registerSystem<VisionSystem>();
		const auto	  moverAt = [&world](world::WorldPoint at) {
			   const EntityID mover = world.createEntity();
			   ecs::setPosition(world, mover, at);
			   world.addComponent<Memory>(mover, Memory{});
			   world.getComponent<Memory>(mover)->owner = mover;
			   world.addComponent<Appearance>(mover, Appearance{.defName = kMoverDefName});
			   world.addComponent<AgentRadius>(mover, AgentRadius{});
			   return mover;
		};

		const EntityID		  observer = moverAt(eye);
		std::vector<EntityID> inside;
		std::vector<EntityID> outside;
		for (int step = 0; step < 16; ++step) {
			const double	 angle = 6.283185307179586 * static_cast<double>(step) / 16.0;
			const glm::dvec2 along{std::cos(angle), std::sin(angle)};
			inside.push_back(moverAt(eye + along * static_cast<double>(kDefaultSightRadius - 0.05F)));
			outside.push_back(moverAt(eye + along * static_cast<double>(kDefaultSightRadius + 0.05F)));
			moverAt(eye + along * (100.0 + 6.0 * static_cast<double>(step)));
		}
		tick(sys);

		for (std::size_t index = 0; index < inside.size(); ++index) {
			EXPECT_NE(sightingOf(world, observer, inside[index]), nullptr) << "just inside, direction " << index;
			EXPECT_EQ(sightingOf(world, observer, outside[index]), nullptr) << "just past, direction " << index;
		}
		EXPECT_EQ(world.getComponent<Memory>(observer)->knownDynamicEntities.size(), inside.size()) << "nothing far off";
	};
	const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
	{
		SCOPED_TRACE("the landing");
		expectRing(kLanding);
	}
	{
		SCOPED_TRACE("the pole");
		expectRing(geometry::globe::placeAtLatitudeLongitude(planet, 90.0, 0.0));
	}
	SCOPED_TRACE("a corner of the cube");
	expectRing(geometry::globe::placeAtLatitudeLongitude(planet, 35.2643897, 45.0));
}

// Seeing a mover again moves its one entry to the new place and time.
TEST_F(VisionSystemTest, SecondSightingUpdatesTheSameEntry) {
	World		  world;
	TimeSystem&	  clock = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();

	const EntityID observer = spawnMover(world, {0.0F, 0.0F});
	const EntityID walker = spawnMover(world, {5.0F, 0.0F});
	tick(sys);
	const double firstSeen = sightingOf(world, observer, walker)->lastSeenAt;

	ecs::setPosition(world, walker, fromLanding(8.0F, 3.0F));
	clock.skipTime(15.0F);
	tick(sys);

	const KnownDynamicEntity* sighting = sightingOf(world, observer, walker);
	ASSERT_NE(sighting, nullptr);
	EXPECT_EQ(world.getComponent<Memory>(observer)->knownDynamicEntities.size(), 1u);
	EXPECT_EQ(sighting->lastKnownPosition, fromLanding(8.0, 3.0));
	EXPECT_DOUBLE_EQ(sighting->lastSeenAt, firstSeen + 15.0);
}

// A mover that no longer exists stays in memory as last seen (memory is a snapshot), ages out of the
// recency query, and is never read back through the world. One born into its reused index is another
// mover with its own entry, not an update of the old one.
TEST_F(VisionSystemTest, DestroyedMoverStaysAsSeenAndAReusedIndexIsAnotherMover) {
	World		  world;
	TimeSystem&	  clock = world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();

	const EntityID observer = spawnMover(world, {0.0F, 0.0F});
	const EntityID gone = spawnMover(world, {5.0F, 0.0F});
	tick(sys);
	const double seenAt = sightingOf(world, observer, gone)->lastSeenAt;

	world.destroyEntity(gone);
	clock.skipTime(10.0 * 60.0);
	tick(sys);
	const KnownDynamicEntity* kept = sightingOf(world, observer, gone);
	ASSERT_NE(kept, nullptr);
	EXPECT_EQ(kept->lastKnownPosition, fromLanding(5.0, 0.0));
	EXPECT_DOUBLE_EQ(kept->lastSeenAt, seenAt);

	const EntityID newcomer = spawnMover(world, {-4.0F, 2.0F});
	ASSERT_EQ(getIndex(newcomer), getIndex(gone)) << "precondition: the index is reused";
	ASSERT_NE(newcomer, gone);
	tick(sys);

	const Memory& memory = *world.getComponent<Memory>(observer);
	EXPECT_EQ(memory.knownDynamicEntities.size(), 2u);
	EXPECT_EQ(sightingOf(world, observer, gone)->lastKnownPosition, fromLanding(5.0, 0.0)) << "the old entry is untouched";
	EXPECT_EQ(sightingOf(world, observer, newcomer)->lastKnownPosition, fromLanding(-4.0, 2.0));

	const uint32_t			   kind = AssetRegistry::Get().getDefNameId(kMoverDefName);
	std::vector<EntityID>	   company;
	memory.forEachDynamicEntitySeenWithin(kind, clock.simulationSeconds(), 5.0, [&](const KnownDynamicEntity& known) {
		company.push_back(std::get<EntityID>(known.who));
		return true;
	});
	EXPECT_EQ(company, std::vector<EntityID>{newcomer}) << "the gone mover was seen 10 minutes ago";
}

// A wild animal is remembered by its key: taken out of the simulation it stays as last seen, seen again under another
// entity it moves its one entry, and another animal in its old index has an entry of its own.
TEST_F(VisionSystemTest, AnAnimalSeenAgainUnderAnotherEntityIsTheSameSighting) {
	World world;
	world.registerSystem<TimeSystem>(testPlanetClock());
	VisionSystem& sys = world.registerSystem<VisionSystem>();
	const auto	  spawnAnimal = [&world, this](std::uint32_t number, glm::vec2 where) {
		   const EntityID animal = spawnMover(world, where);
		   world.addComponent<WildAnimal>(animal, ecs::test::testAnimal(number));
		   return animal;
	};

	const EntityID observer = spawnMover(world, {0.0F, 0.0F});
	const EntityID seen = spawnAnimal(0, {5.0F, 0.0F});
	tick(sys);
	const auto memory = [&]() -> const Memory& { return *world.getComponent<Memory>(observer); };
	ASSERT_TRUE(memory().knowsDynamicEntity(ecs::test::testAnimalKey(0)));
	EXPECT_FALSE(memory().knowsDynamicEntity(MoverName(seen))) << "an animal is not known by its entity";

	world.destroyEntity(seen);
	const EntityID other = spawnAnimal(1, {-4.0F, 2.0F});
	ASSERT_EQ(getIndex(other), getIndex(seen)) << "precondition: the index is reused";
	tick(sys);
	EXPECT_EQ(memory().knownDynamicEntities.at(ecs::test::testAnimalKey(0)).lastKnownPosition, fromLanding(5.0, 0.0));
	EXPECT_EQ(memory().knownDynamicEntities.at(ecs::test::testAnimalKey(1)).lastKnownPosition, fromLanding(-4.0, 2.0));

	spawnAnimal(0, {3.0F, 3.0F});
	tick(sys);
	EXPECT_EQ(memory().knownDynamicEntities.size(), 2U);
	EXPECT_EQ(memory().knownDynamicEntities.at(ecs::test::testAnimalKey(0)).lastKnownPosition, fromLanding(3.0, 3.0));
}
