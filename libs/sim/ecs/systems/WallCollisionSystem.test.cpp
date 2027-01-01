#include "WallCollisionSystem.h"
#include <construction/ConstructionPoints.test.h>

#include "CollisionSystem.h"
#include "DoorSystem.h"
#include "MovementSystem.h"
#include "PhysicsSystem.h"
#include "TimeSystem.h"

#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Transform.h"
#include "../AnimalKeys.test.h"
#include "../components/WildAnimal.h"

#include <ecs/EntityPosition.h>
#include <ecs/RouteMeters.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

using ecs::test::kLanding;

using namespace ecs;
using assets::ConstructionRegistry;
using construction::ConstructionWorld;
using construction::DoorSetting;
using construction::FoundationState;
using construction::kInvalidFoundation;
using construction::kInvalidOpening;
using construction::OpeningId;
using construction::SegmentCommitResult;
using construction::SegmentId;
using geometry::Vec2i64;

namespace {

	std::string constructionConfigFolder() {
		return (test_support::repoRoot() / "assets" / "config" / "construction").string();
	}

	// Build a built wall segment (every created sub-segment marked Built). Mirrors
	// NavigationSystem.test.cpp's helper.
	SegmentId buildWall(ConstructionWorld& cw, Vec2i64 a, Vec2i64 b, const char* thicknessPreset = "Standard") {
		SegmentCommitResult r = cw.commitSegment(construction::test::landingFrame(), a, b, "Wood", thicknessPreset, kInvalidFoundation, cw.version());
		EXPECT_TRUE(r.ok());
		for (SegmentId id : r.createdSegments) {
			cw.setSegmentState(id, FoundationState::Built);
		}
		return r.id;
	}

	// Standard "Standard" Wood preset half-thickness in meters, read from config so
	// the asserts track the real band, not a hard-coded guess.
	float halfThicknessMeters(const char* thicknessPreset) {
		const auto* preset = ConstructionRegistry::Get().getThicknessPreset("Wood", thicknessPreset);
		if (preset == nullptr) {
			ADD_FAILURE() << "Wood/" << thicknessPreset << " thickness preset missing from config";
			return 0.1F; // safe fallback so the test fails cleanly instead of dereferencing null
		}
		return static_cast<float>(preset->halfThicknessMm) / 1000.0F;
	}

	float standardHalfThicknessMeters() {
		return halfThicknessMeters("Standard");
	}

	// Distance from point p to the infinite line through a..b (the wall centerline).
	float distToCenterline(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
		const glm::vec2 d = b - a;
		const float		len = std::sqrt(glm::dot(d, d));
		const glm::vec2 n = {-d.y / len, d.x / len};
		return std::abs(glm::dot(p - a, n));
	}

	// Fixture: load construction config once per test (singleton), spawn one agent.
	class WallCollisionSystemTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		EntityID spawnAgent(World& world, glm::vec2 pos, float radius = 0.3F) {
			EntityID e = world.createEntity();
			ecs::setPosition(world, e, kLanding + pos);
			world.addComponent<AgentRadius>(e, AgentRadius{radius, 1.0F});
			return e;
		}

		// Walking, pushing past each other, and held by the walls.
		void addWalkingSystems(World& world, ConstructionWorld& cw, GameSpeed speed) {
			world.registerSystem<TimeSystem>(testPlanetClock()).setSpeed(speed);
			world.registerSystem<MovementSystem>();
			world.registerSystem<PhysicsSystem>();
			world.registerSystem<CollisionSystem>();
			world.registerSystem<WallCollisionSystem>().setConstructionWorld(&cw);
		}

		EntityID spawnWalker(World& world, glm::vec2 from, const std::vector<glm::vec2>& way) {
			const EntityID colonist = spawnAgent(world, from);
			world.addComponent<Velocity>(colonist, Velocity{});
			world.addComponent<MovementTarget>(colonist, MovementTarget{});
			world.addComponent<NavPath>(colonist, NavPath{});
			walkOn(world, colonist, way);
			return colonist;
		}

		void walkOn(World& world, EntityID walker, const std::vector<glm::vec2>& way) {
			*world.getComponent<MovementTarget>(walker) = MovementTarget{kLanding + way.back(), 2.0F, true};
			NavPath route;
			route.waypoints = test::pointsFromLanding(way);
			route.valid = true;
			*world.getComponent<NavPath>(walker) = route;
		}

		// Runs until each has stopped, or for `frames`.
		void runUntilAllStop(World& world, const std::vector<EntityID>& walkers, int frames) {
			constexpr float kSecondsPerFrame = 1.0F / 144.0F;
			const auto		active = [&](EntityID walker) { return world.getComponent<MovementTarget>(walker)->active; };
			for (int frame = 0; frame < frames && std::ranges::any_of(walkers, active); ++frame) {
				world.update(kSecondsPerFrame);
			}
		}

		// The same, and expects each to have stopped where he was going.
		void expectAllArrive(World& world, const std::vector<EntityID>& walkers, int frames) {
			runUntilAllStop(world, walkers, frames);
			for (const EntityID walker : walkers) {
				EXPECT_FALSE(world.getComponent<MovementTarget>(walker)->active);
				EXPECT_LT(metersApart(placeOf(world, walker), world.getComponent<MovementTarget>(walker)->target), 2.0F * MovementSystem::kArrivalMeters);
			}
		}
	};

	// Endpoints of a horizontal wall along y=0 from x=0 to x=4 (meters).
	const glm::vec2 kWallA{0.0F, 0.0F};
	const glm::vec2 kWallB{4.0F, 0.0F};

} // namespace

// An agent overlapping a solid built wall band is pushed clear: after update() its
// distance to the centerline is >= halfThickness + radius, on the side it started.
TEST_F(WallCollisionSystemTest, AgentInSolidWallIsPushedOut) {
	ConstructionWorld cw;
	buildWall(cw, {0, 0}, {4000, 0});

	World			world;
	const float		radius = 0.3F;
	const glm::vec2 start{2.0F, 0.05F}; // just above the centerline, inside the band
	EntityID		agent = spawnAgent(world, start, radius);

	auto& sys = world.registerSystem<WallCollisionSystem>();
	sys.setConstructionWorld(&cw);
	sys.update(0.0F);

	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);

	const float clearance = standardHalfThicknessMeters() + radius;
	const float d = distToCenterline(world::offset(kLanding, location->point), kWallA, kWallB);
	EXPECT_GE(d, clearance - 1e-3F) << "agent not cleared of the band";
	EXPECT_GT(world::offset(kLanding, location->point).y, 0.0F) << "agent pushed to the wrong side"; // stayed above
}

// An agent centered in a DOOR gap (built pathable opening) is NOT pushed: the wall
// has a real gap there, so it stays put inside the gap. Proves doors stay passable.
TEST_F(WallCollisionSystemTest, AgentInDoorGapIsNotPushed) {
	ConstructionWorld cw;
	SegmentId		  north = buildWall(cw, {0, 0}, {4000, 0});
	OpeningId		  door = cw.addOpening(north, 0.5F, "Door", "Wood", "Regular"); // t=0.5 -> x=2.0
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(door, FoundationState::Built));

	World			world;
	const glm::vec2 start{2.0F, 0.0F}; // dead center of the door, on the centerline
	EntityID		agent = spawnAgent(world, start, 0.3F);

	auto& sys = world.registerSystem<WallCollisionSystem>();
	sys.setConstructionWorld(&cw);
	sys.update(0.0F);

	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);
	EXPECT_EQ(location->point, kLanding + start);
}

namespace {
	// The wall along y = 0 with a built door at its middle, x = 2, and the doors opening and shutting.
	class DoorCollisionTest : public WallCollisionSystemTest {
	  protected:
		void SetUp() override {
			WallCollisionSystemTest::SetUp();
			door = walls.addOpening(buildWall(walls, {0, 0}, {4000, 0}), 0.5F, "Door", "Wood", "Regular");
			ASSERT_TRUE(walls.setOpeningState(door, FoundationState::Built));
			doors = &world.registerSystem<DoorSystem>();
			doors->setConstructionWorld(&walls);
			world.registerSystem<WallCollisionSystem>().setConstructionWorld(&walls);
		}

		// Where `body` is a tick after it is set at `at`, or a tick from now where it stands.
		glm::vec2 afterATickAt(EntityID body, glm::vec2 at) {
			ecs::setPosition(world, body, kLanding + at);
			return afterATick(body);
		}
		glm::vec2 afterATick(EntityID body) {
			world.update(1.0F / 60.0F);
			return world::offset(kLanding, world.getComponent<Location>(body)->point);
		}
		[[nodiscard]] bool isOpen() const { return doors->stateOf(door).value().isOpen; }

		static constexpr float kMoved = 0.01F; // more than rounding a place can
		static constexpr float kRadius = 0.3F;

		ConstructionWorld walls;
		World			  world;
		DoorSystem*		  doors = nullptr;
		OpeningId		  door = kInvalidOpening;
	};
} // namespace

// Whoever has any part of him in the doorway when it is locked is left there, the door open round him. Once he is out and it
// is shut it is wall, until it is unlocked.
TEST_F(DoorCollisionTest, ALockedDoorIsWallToAPersonOnlyOnceItIsShut) {
	const float		clear = standardHalfThicknessMeters() + kRadius;
	const glm::vec2 outside{2.0F, -1.0F};
	const EntityID	person = spawnAgent(world, outside, kRadius);
	for (const glm::vec2 at : {glm::vec2{2.0F, 0.0F}, glm::vec2{2.0F, -0.35F}}) {
		SCOPED_TRACE(at.y);
		EXPECT_LT(glm::distance(afterATickAt(person, at), at), kMoved) << "ordinary";
		ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::LockedClosed));
		for (int tick = 0; tick < 10; ++tick) {
			ASSERT_LT(glm::distance(afterATick(person), at), kMoved) << "squeezed out";
			ASSERT_TRUE(isOpen());
		}

		afterATickAt(person, outside);
		ASSERT_FALSE(isOpen());
		const glm::vec2 held = afterATickAt(person, {2.0F, -0.2F});
		EXPECT_NEAR(held.x, 2.0F, kMoved);
		EXPECT_NEAR(held.y, -clear, kMoved);
		EXPECT_FALSE(isOpen());

		ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::Ordinary));
		afterATickAt(person, outside);
	}
}

// To an animal a door is wall unless it is always open, though it stand open for a person. One in the doorway when the door is
// finished, or when that setting ends, is left there, and once out is held out.
TEST_F(DoorCollisionTest, AnAnimalIsHeldOutOfEveryDoorNotAlwaysOpen) {
	const float		clear = standardHalfThicknessMeters() + kRadius;
	const glm::vec2 inIt{1.9F, -0.2F};
	const EntityID	animal = spawnAgent(world, inIt, kRadius);
	world.addComponent<WildAnimal>(animal, ecs::test::testAnimal());
	for (int tick = 0; tick < 100; ++tick) {
		ASSERT_LT(glm::distance(afterATick(animal), inIt), kMoved) << "squeezed out as it was finished";
		ASSERT_TRUE(isOpen());
	}
	afterATickAt(animal, {2.0F, -1.0F});
	for (int tick = 0; tick < 100; ++tick) {
		afterATick(animal);
	}
	ASSERT_FALSE(isOpen());
	EXPECT_NEAR(afterATickAt(animal, inIt).y, -clear, kMoved);
	EXPECT_FALSE(isOpen());

	const glm::vec2 personAt{2.2F, 0.0F};
	const EntityID	person = spawnAgent(world, personAt, kRadius);
	EXPECT_NEAR(afterATickAt(animal, inIt).y, -clear, kMoved);
	EXPECT_TRUE(isOpen());
	EXPECT_LT(glm::distance(world::offset(kLanding, world.getComponent<Location>(person)->point), personAt), kMoved);
	world.destroyEntity(person);

	for (const DoorSetting after : {DoorSetting::Ordinary, DoorSetting::LockedClosed}) {
		SCOPED_TRACE(static_cast<int>(after));
		ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::AlwaysOpen));
		EXPECT_LT(glm::distance(afterATickAt(animal, inIt), inIt), kMoved);
		ASSERT_TRUE(walls.setDoorSetting(door, after));
		for (int tick = 0; tick < 100; ++tick) {
			ASSERT_LT(glm::distance(afterATick(animal), inIt), kMoved) << "squeezed out";
			ASSERT_TRUE(isOpen());
		}
		afterATickAt(animal, {2.0F, -1.0F});
		EXPECT_NEAR(afterATickAt(animal, inIt).y, -clear, kMoved);
	}
}

// An agent at a WINDOW (built non-pathable opening) IS pushed out: windows leave
// the band solid. Proves the door exemption is pathable-only.
TEST_F(WallCollisionSystemTest, AgentAtWindowIsPushedOut) {
	ConstructionWorld cw;
	SegmentId		  north = buildWall(cw, {0, 0}, {4000, 0});
	OpeningId		  win = cw.addOpening(north, 0.5F, "Window", "Wood", "Regular");
	ASSERT_NE(win, kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(win, FoundationState::Built));

	World		world;
	const float radius = 0.3F;
	EntityID	agent = spawnAgent(world, {2.0F, 0.0F}, radius);

	auto& sys = world.registerSystem<WallCollisionSystem>();
	sys.setConstructionWorld(&cw);
	sys.update(0.0F);

	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);
	const float clearance = standardHalfThicknessMeters() + radius;
	EXPECT_GE(distToCenterline(world::offset(kLanding, location->point), kWallA, kWallB), clearance - 1e-3F);
}

// An agent against a BLUEPRINT (not built) wall is NOT pushed: only built walls are
// physical.
TEST_F(WallCollisionSystemTest, BlueprintWallDoesNotCollide) {
	ConstructionWorld cw;
	// Commit but leave Blueprint (do NOT setSegmentState to Built).
	SegmentCommitResult r = cw.commitSegment(construction::test::landingFrame(), {0, 0}, {4000, 0}, "Wood", "Standard", kInvalidFoundation, cw.version());
	ASSERT_TRUE(r.ok());

	World			world;
	const glm::vec2 start{2.0F, 0.0F};
	EntityID		agent = spawnAgent(world, start, 0.3F);

	auto& sys = world.registerSystem<WallCollisionSystem>();
	sys.setConstructionWorld(&cw);
	sys.update(0.0F);

	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);
	EXPECT_EQ(location->point, kLanding + start);
}

// An agent far from any wall is unchanged.
TEST_F(WallCollisionSystemTest, AgentFarFromWallIsUnchanged) {
	ConstructionWorld cw;
	buildWall(cw, {0, 0}, {4000, 0});

	World			world;
	const glm::vec2 start{2.0F, 5.0F}; // 5 m above the wall, well clear
	EntityID		agent = spawnAgent(world, start, 0.3F);

	auto& sys = world.registerSystem<WallCollisionSystem>();
	sys.setConstructionWorld(&cw);
	sys.update(0.0F);

	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);
	EXPECT_EQ(location->point, kLanding + start);
}

// An agent wedged into the inside corner of two perpendicular built walls ends up
// clear of BOTH after the relaxation iterations. Walls: north along y=0 and west
// along x=0; the inside corner is at the origin, interior is +x,+y. The agent
// starts just inside that corner.
TEST_F(WallCollisionSystemTest, CornerWedgeClearsBothWalls) {
	ConstructionWorld cw;
	buildWall(cw, {0, 0}, {4000, 0}); // north, along y=0
	buildWall(cw, {0, 0}, {0, 4000}); // west,  along x=0

	World			world;
	const float		radius = 0.3F;
	const glm::vec2 start{0.05F, 0.05F}; // deep in the corner, inside both bands
	EntityID		agent = spawnAgent(world, start, radius);

	auto& sys = world.registerSystem<WallCollisionSystem>();
	sys.setConstructionWorld(&cw);
	sys.update(0.0F);

	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);

	const float clearance = standardHalfThicknessMeters() + radius;
	// Clear of north wall (centerline y=0) => |y| >= clearance.
	EXPECT_GE(std::abs(world::offset(kLanding, location->point).y), clearance - 1e-3F) << "not clear of north wall";
	// Clear of west wall (centerline x=0) => |x| >= clearance.
	EXPECT_GE(std::abs(world::offset(kLanding, location->point).x), clearance - 1e-3F) << "not clear of west wall";
	// Pushed into the interior, not out the back.
	EXPECT_GT(world::offset(kLanding, location->point).x, 0.0F);
	EXPECT_GT(world::offset(kLanding, location->point).y, 0.0F);
}

namespace {
	// The wall the free-end tests stand at, from (0,0) to (4,0) m. A point given beside its start is mirrored
	// across x = 2 to stand beside its end.
	constexpr float kWallLengthMeters = 4.0F;
	glm::vec2		atWallEnd(glm::vec2 besideStart, bool byTheEnd) {
		  return byTheEnd ? glm::vec2{kWallLengthMeters - besideStart.x, besideStart.y} : besideStart;
	}
} // namespace

// Past a wall's free end, either end and either thickness, the band is its flat cap, as the navmesh meshes it
// and the game draws it: an agent there is held his radius off the cap, not half the thickness plus his radius
// off the end's vertex.
TEST_F(WallCollisionSystemTest, FreeEndHoldsTheAgentHisRadiusOffTheFlatCap) {
	constexpr float kRadiusMeters = 0.3F;
	for (const char* preset : {"Standard", "Heavy"}) {
		for (const bool byTheEnd : {false, true}) {
			SCOPED_TRACE(std::string(preset) + (byTheEnd ? ", free end" : ", free start"));
			ConstructionWorld cw;
			buildWall(cw, {0, 0}, {4000, 0}, preset);

			World			world;
			const float		half = halfThicknessMeters(preset);
			EntityID		atTheCorner = spawnAgent(world, atWallEnd({-0.2F, half}, byTheEnd), kRadiusMeters);
			const glm::vec2 roundEndHolds = atWallEnd({-0.32F, 0.0F}, byTheEnd);
			EntityID		leftAlone = spawnAgent(world, roundEndHolds, kRadiusMeters);

			auto& sys = world.registerSystem<WallCollisionSystem>();
			sys.setConstructionWorld(&cw);
			sys.update(0.0F);

			const glm::vec2 pushed = world::offset(kLanding, world.getComponent<ecs::Location>(atTheCorner)->point);
			EXPECT_NEAR(glm::distance(pushed, atWallEnd({0.0F, half}, byTheEnd)), kRadiusMeters, 1e-3F)
				<< "his radius off the cap's corner";
			EXPECT_NEAR(pushed.y, half, 1e-3F) << "straight out from the cap";
			EXPECT_EQ(world.getComponent<ecs::Location>(leftAlone)->point, kLanding + roundEndHolds)
				<< "clear of the cap, though a round end would hold him";
		}
	}
}

// A route round a wall's free end, as one was planned in the game: its corner past the cap is 0.23 m from the
// cap, within the colonist's radius of it, as the string-pull leaves a corner at an oblique edge. Walking it at
// 60 frames a second he is held off the corner by the wall and still rounds it, and arrives, round either end
// and at either thickness. An end held round, half the thickness plus his radius off its vertex, would hold him
// 0.153 m from that corner at the Standard thickness, outside the 0.15 m at which a corner counts as rounded,
// steering straight into the push for good.
TEST_F(WallCollisionSystemTest, RouteRoundAFreeEndArrives) {
	constexpr float kRadiusMeters = 0.3F;
	constexpr float kFrameSeconds = 1.0F / 60.0F;
	constexpr int	kFrames = 300;
	for (const char* preset : {"Standard", "Heavy"}) {
		for (const bool byTheEnd : {false, true}) {
			SCOPED_TRACE(std::string(preset) + (byTheEnd ? ", free end" : ", free start"));
			ConstructionWorld cw;
			buildWall(cw, {0, 0}, {4000, 0}, preset);

			World world;
			world.registerSystem<TimeSystem>(testPlanetClock());
			world.registerSystem<MovementSystem>();
			world.registerSystem<PhysicsSystem>();
			world.registerSystem<WallCollisionSystem>().setConstructionWorld(&cw);

			const glm::vec2 start = atWallEnd({1.42F, -1.43F}, byTheEnd);
			const glm::vec2 goal = atWallEnd({0.65F, 1.38F}, byTheEnd);
			EntityID		colonist = spawnAgent(world, start, kRadiusMeters);
			world.addComponent<Velocity>(colonist, Velocity{{0.0F, 0.0F}});
			world.addComponent<MovementTarget>(colonist, MovementTarget{kLanding + goal, 2.0F, true});
			NavPath route;
			route.waypoints = test::pointsFromLanding({
				start,
				atWallEnd({-0.118F, -0.376F}, byTheEnd),
				atWallEnd({-0.236F, -0.285F}, byTheEnd),
				atWallEnd({-0.228F, -0.096F}, byTheEnd),
				atWallEnd({-0.067F, 0.393F}, byTheEnd),
				goal
			});
			route.current = 1;
			route.valid = true;
			world.addComponent<NavPath>(colonist, route);

			for (int frame = 0; frame < kFrames && world.getComponent<MovementTarget>(colonist)->active; ++frame) {
				world.update(kFrameSeconds);
			}
			const glm::vec2 stoodAt = world::offset(kLanding, world.getComponent<ecs::Location>(colonist)->point);
			EXPECT_FALSE(world.getComponent<MovementTarget>(colonist)->active)
				<< "stood at (" << stoodAt.x << ", " << stoodAt.y << ") steering for waypoint "
				<< world.getComponent<NavPath>(colonist)->current;
			EXPECT_LT(glm::distance(stoodAt, goal), MovementSystem::kArrivalMeters);
		}
	}
}

// Two who meet in a doorway too narrow for both abreast get past each other at every speed, rather than pushing until
// both give up: dead centre, a little off it, and both making for one corner of their routes in it.
TEST_F(WallCollisionSystemTest, TwoMeetingHeadOnInADoorwayBothGetThrough) {
	for (const GameSpeed speed : {GameSpeed::Normal, GameSpeed::Fast, GameSpeed::VeryFast}) {
		for (const auto& [aside, sharedCorner] : {std::pair{0.0F, false}, std::pair{0.004F, false}, std::pair{0.1F, true}}) {
			SCOPED_TRACE(::testing::Message() << "speed " << static_cast<int>(speed) << ", " << aside << " m off centre, "
											  << (sharedCorner ? "one corner" : "straight"));
			ConstructionWorld cw;
			const OpeningId	  door = cw.addOpening(buildWall(cw, {0, 0}, {4000, 0}), 0.5F, "Door", "Wood", "Regular");
			ASSERT_TRUE(cw.setOpeningState(door, FoundationState::Built));

			World world;
			addWalkingSystems(world, cw, speed);
			const auto walk = [&](glm::vec2 from, glm::vec2 to) {
				std::vector<glm::vec2> way(sharedCorner ? 1 : 0, glm::vec2{2.0F + aside, 0.0F});
				way.push_back(to);
				return spawnWalker(world, from, way);
			};
			const glm::vec2 north{2.0F, -3.0F};
			const glm::vec2 south{2.0F + aside, 3.0F};
			const EntityID	southward = walk(north, south);
			const EntityID	northward = walk(south, north);
			expectAllArrive(world, {southward, northward}, 1200);
		}
	}
}

// One meeting three in a corridor too narrow to pass in is pushed back out of it by them, though his id is the lowest, and
// all arrive: he doesn't hold the three off until everyone gives up. Left outside, he may be held on the end of a wall between
// him and where he was going, for which the game gives him a new route (NavigationSystemTest.ShovedOntoAKnownWallsEndHeAsksForHisRouteAgainAndWalksOn).
TEST_F(WallCollisionSystemTest, OneMeetingThreeInANarrowCorridorIsPushedBackOut) {
	for (const GameSpeed speed : {GameSpeed::Normal, GameSpeed::Fast}) {
		for (const int wallAt : {550, 450}) { // mm each side of the middle: 0.9 m and 0.7 m between the faces
			SCOPED_TRACE(::testing::Message() << "speed " << static_cast<int>(speed) << ", walls " << wallAt << " mm off");
			ConstructionWorld cw;
			buildWall(cw, {2000 - wallAt, -2000}, {2000 - wallAt, 2000});
			buildWall(cw, {2000 + wallAt, -2000}, {2000 + wallAt, 2000});

			World world;
			addWalkingSystems(world, cw, speed);
			std::vector<EntityID> walkers{spawnWalker(world, {2.0F, -2.5F}, {{2.0F, 2.3F}, {2.0F, 6.5F}})};
			for (const float behind : {0.0F, 0.7F, 1.4F}) {
				walkers.push_back(spawnWalker(world, {2.0F, 2.5F + behind}, {{2.0F, -2.3F}, {2.0F, -6.5F + behind}}));
			}
			runUntilAllStop(world, walkers, 3000);
			const glm::vec2 stoodAt = world::offset(kLanding, placeOf(world, walkers.front()));
			if (stoodAt.y < 6.0F) {
				EXPECT_LT(stoodAt.y, -2.0F) << "held in the corridor";
				walkOn(world, walkers.front(), {{2.0F, -2.5F}, {2.0F, 2.3F}, {2.0F, 6.5F}});
			}
			expectAllArrive(world, walkers, 3000);
		}
	}
}

// What a body is against: a wall it touches, with the built opening of it that it touches too, and no wall or opening
// farther off or still a blueprint.
TEST_F(WallCollisionSystemTest, WallsAndOpeningsTouchedAreThoseTheBodyReaches) {
	ConstructionWorld cw;
	const SegmentId	  wall = buildWall(cw, {0, 0}, {4000, 0});
	const OpeningId	  door = cw.addOpening(wall, 0.25F, "Door", "Wood", "Regular");
	const OpeningId	  planned = cw.addOpening(wall, 0.75F, "Door", "Wood", "Regular");
	ASSERT_NE(door, kInvalidOpening);
	ASSERT_NE(planned, kInvalidOpening);
	ASSERT_TRUE(cw.setOpeningState(door, FoundationState::Built));

	const float beside = standardHalfThicknessMeters() + 0.3F;
	const auto	touched = [&](glm::vec2 at) { return builtWallsTouched(cw, kLanding + at, 0.35F); };

	const BuiltWallsTouched atTheDoor = touched({1.0F, beside});
	EXPECT_EQ(atTheDoor.walls, std::vector<SegmentId>{wall});
	EXPECT_EQ(atTheDoor.openings, std::vector<OpeningId>{door});

	const BuiltWallsTouched atThePlannedDoor = touched({3.0F, beside});
	EXPECT_EQ(atThePlannedDoor.walls, std::vector<SegmentId>{wall});
	EXPECT_TRUE(atThePlannedDoor.openings.empty());

	EXPECT_TRUE(touched({1.0F, beside + 0.1F}).walls.empty());
}

// update() with no construction world wired is a safe no-op.
TEST_F(WallCollisionSystemTest, UnwiredUpdateIsNoOp) {
	World			world;
	const glm::vec2 start{1.0F, 1.0F};
	EntityID		agent = spawnAgent(world, start, 0.3F);

	auto& sys = world.registerSystem<WallCollisionSystem>();
	// Deliberately do NOT setConstructionWorld.
	sys.update(0.0F);

	auto* location = world.getComponent<Location>(agent);
	ASSERT_NE(location, nullptr);
	EXPECT_EQ(location->point, kLanding + start);
}
