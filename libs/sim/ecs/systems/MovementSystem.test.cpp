// Movement integrates at the player's speed: PhysicsSystem scales the integration step by
// TimeSystem::speedScale, never the clock rate (so fast-forward moves colonists faster, pause freezes them,
// and a walk keeps its on-screen pace however fast the game clock runs),
// and MovementSystem caps each step to the current target so the larger fast-forward step can't
// overshoot the arrival threshold. These tests pin all three behaviors, with the still-arrives-at-10x
// case guarding the overshoot/ping-pong regression that the step cap exists to prevent.

#include "MovementSystem.h"
#include "NavigationSystem.h"
#include <construction/ConstructionPoints.test.h>
#include "PhysicsSystem.h"
#include "TimeSystem.h"

#include "../World.h"
#include "../components/FacingDirection.h"
#include "../components/Location.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Task.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <ecs/NearPlaces.test.h>
#include <ecs/RouteMeters.test.h>
#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>
#include <ecs/systems/OpenLand.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs {
namespace {

class MovementTimeScaleTest : public ::testing::Test {
  protected:
	void SetUp() override {
		world = std::make_unique<World>();
		timeSystem = &world->registerSystem<TimeSystem>(testPlanetClock());
		world->registerSystem<MovementSystem>();
		world->registerSystem<PhysicsSystem>();
	}

	EntityID createMover(glm::vec2 start, glm::vec2 target, float speed = 2.0F) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + start);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{kLanding + target, speed, true});
		return entity;
	}

	// Tick `dt` up to maxUpdates times; return the tick on which the mover arrived (MovementTarget
	// cleared its active flag), or -1 if it never did.
	int runToArrival(EntityID entity, float dt, int maxUpdates) {
		for (int i = 1; i <= maxUpdates; ++i) {
			world->update(dt);
			if (!world->getComponent<MovementTarget>(entity)->active) {
				return i;
			}
		}
		return -1;
	}

	std::unique_ptr<World> world;
	TimeSystem*			   timeSystem = nullptr;
};

// At 1x the step is 0.1 m/tick and the target is a multiple of it, so the mover lands cleanly.
constexpr float kDt = 0.05F;
constexpr glm::vec2 kTarget{9.5F, 0.0F};

// Pause freezes movement: an active mover holds position and never arrives.
TEST_F(MovementTimeScaleTest, PauseFreezesMovement) {
	timeSystem->setSpeed(GameSpeed::Paused);
	auto entity = createMover({0.0F, 0.0F}, kTarget);

	for (int i = 0; i < 20; ++i) {
		world->update(kDt);
	}

	const auto* location = world->getComponent<Location>(entity);
	EXPECT_FLOAT_EQ(world::offset(kLanding, location->point).x, 0.0F) << "Paused colonist must not move";
	EXPECT_FLOAT_EQ(world::offset(kLanding, location->point).y, 0.0F);
	EXPECT_TRUE(world->getComponent<MovementTarget>(entity)->active) << "Still en route, just frozen";
}

// A walk runs at the speed alone, never the clock rate (game-clock.md, Walking is the exception): a real
// second walks 2 m at 1x and 20 m at 10x while the game clock runs 60 and 600 game seconds.
TEST_F(MovementTimeScaleTest, WalkingKeepsItsOnScreenPaceWhateverTheClockRate) {
	constexpr int		kTicksPerRealSecond = 20;
	constexpr glm::vec2 kFarAway{100.0F, 0.0F};
	const auto			walkedInOneRealSecond = [&](GameSpeed speed) {
		 timeSystem->setSpeed(speed);
		 const EntityID mover = createMover({0.0F, 0.0F}, kFarAway);
		 for (int i = 0; i < kTicksPerRealSecond; ++i) {
			 world->update(kDt);
		 }
		 return world::offset(kLanding, world->getComponent<ecs::Location>(mover)->point).x;
	};
	const double clockBefore = timeSystem->simulationSeconds();
	EXPECT_NEAR(walkedInOneRealSecond(GameSpeed::Normal), 2.0F, 1e-3F);
	EXPECT_NEAR(timeSystem->simulationSeconds() - clockBefore, 60.0, 1e-3) << "the clock ran a game minute meanwhile";
	EXPECT_NEAR(walkedInOneRealSecond(GameSpeed::VeryFast), 20.0F, 1e-2F);
}

// The game clock runs kClockRate game seconds a real second at 1x, times the player's speed.
TEST_F(MovementTimeScaleTest, GameClockRunsSixtyTimesTheSpeed) {
	const std::pair<GameSpeed, float> expected[] = {
		{GameSpeed::Paused, 0.0F}, {GameSpeed::Normal, 60.0F}, {GameSpeed::Fast, 180.0F}, {GameSpeed::VeryFast, 600.0F}};
	for (const auto& [speed, gameSecondsPerRealSecond] : expected) {
		timeSystem->setSpeed(speed);
		EXPECT_FLOAT_EQ(timeSystem->gameTimeScale(), gameSecondsPerRealSecond);
	}
	timeSystem->setSpeed(GameSpeed::Normal);
	const double before = timeSystem->simulationSeconds();
	world->update(kDt);
	EXPECT_NEAR(timeSystem->simulationSeconds() - before, static_cast<double>(kDt) * 60.0, 1e-6) << "dt * 60 at 1x";
}

// Regression guard: at 10x the per-tick step (~1.0 m) dwarfs the 0.1 m arrival threshold, so without
// the step cap the mover would overshoot and circle its target forever, never registering Arrived
// (which would freeze chopping/crafting at fast speeds). Assert it both arrives and stops on target.
TEST_F(MovementTimeScaleTest, FastForwardStillArrivesWithoutOvershoot) {
	timeSystem->setSpeed(GameSpeed::VeryFast);
	auto entity = createMover({0.0F, 0.0F}, kTarget);

	const int ticks = runToArrival(entity, kDt, 200);
	ASSERT_GT(ticks, 0) << "10x movement must still arrive, not ping-pong around the goal";

	const auto* location = world->getComponent<Location>(entity);
	EXPECT_LT(glm::distance(world::offset(kLanding, location->point), kTarget), 0.1F) << "Stops on the target, not short or past it";
}

// The in-game path: MovementSystem follows a NavPath's waypoints (the direct-movement branch above is
// only the headless no-NavigationSystem fallback). At 10x the step cap must still land on each corner,
// so the mover advances through the intermediates and registers Arrived rather than cutting a corner or
// circling the goal.
TEST_F(MovementTimeScaleTest, FastForwardFollowsNavPathAndArrives) {
	timeSystem->setSpeed(GameSpeed::VeryFast);
	const glm::vec2 goal{6.0F, 3.0F};
	auto			entity = createMover({0.0F, 0.0F}, goal);

	NavPath path;
	path.waypoints = test::pointsFromLanding({{3.0F, 0.0F}, {3.0F, 3.0F}, goal}); // right, down, right -- two corners to round
	path.valid	   = true;
	world->addComponent<NavPath>(entity, path);

	const int ticks = runToArrival(entity, kDt, 400);
	ASSERT_GT(ticks, 0) << "10x NavPath movement must advance through the waypoints and arrive";

	const auto* location = world->getComponent<Location>(entity);
	EXPECT_LT(glm::distance(world::offset(kLanding, location->point), goal), 0.1F + test::kPlaceRoundingMeters) << "stops on the final waypoint";
	EXPECT_TRUE(world->getComponent<NavPath>(entity)->done()) << "the path is fully consumed";
}

// A route through trees has corners a few centimetres apart, closer than one tick's stride. The
// stride is spent along the route through every corner it reaches, so the mover never overshoots a
// corner and steps back to it, and covers speed times dt each tick.
TEST_F(MovementTimeScaleTest, DenseCornersAreWalkedWithoutSteppingBack) {
	timeSystem->setSpeed(GameSpeed::Normal);
	constexpr float kLongDt = 0.1F;
	const glm::vec2 goal{3.0F, 0.0F};
	auto			entity = createMover({0.0F, 0.0F}, goal);
	NavPath			path;
	for (int i = 1; i <= 10; ++i) {
		path.waypoints.push_back(kLanding + glm::vec2{0.5F + 0.05F * static_cast<float>(i), i % 2 == 0 ? 0.0F : 0.01F});
	}
	path.waypoints.push_back(kLanding + goal);
	path.valid = true;
	world->addComponent<NavPath>(entity, path);

	const auto* location = world->getComponent<Location>(entity);
	glm::vec2 last = world::offset(kLanding, location->point);
	const float stride = 2.0F * kLongDt;
	for (int i = 0; i < 12; ++i) {
		world->update(kLongDt);
		ASSERT_GE(world::offset(kLanding, location->point).x, last.x) << "tick " << i << ": stepped back";
		EXPECT_NEAR(glm::distance(world::offset(kLanding, location->point), last), stride, 0.05F * stride) << "tick " << i;
		last = world::offset(kLanding, location->point);
	}
	EXPECT_GT(world::offset(kLanding, location->point).x, 1.1F) << "through the corners at full speed";
}

// The route keeps his clearance, so he walks it to its corners, sharp or not, a hairpin's a few centimetres apart too, at
// every speed: each place he stands is on it.
TEST_F(MovementTimeScaleTest, CornersAreNotCut) {
	const std::vector<std::vector<glm::vec2>> routes{
		{{0.0F, 0.0F}, {1.03F, 0.0F}, {1.03F, 1.07F}, {2.0F, 1.6F}, {1.1F, 1.7F}, {3.0F, 3.0F}},
		{{0.003F, 0.0F}, {1.0F, 0.0F}, {0.95F, 0.05F}, {0.95F, 3.0F}},
	};
	for (const std::vector<glm::vec2>& route : routes) {
		for (const GameSpeed speed : {GameSpeed::Normal, GameSpeed::Fast, GameSpeed::VeryFast}) {
			timeSystem->setSpeed(speed);
			const EntityID entity = createMover(route.front(), route.back());
			world->addComponent<NavPath>(entity, NavPath{.waypoints = test::pointsFromLanding(route), .valid = true});
			const auto offRoute = [&] {
				const glm::vec2 at = world::offset(kLanding, world->getComponent<Location>(entity)->point);
				float			nearest = std::numeric_limits<float>::max();
				for (std::size_t leg = 0; leg + 1 < route.size(); ++leg) {
					const glm::vec2 along = route[leg + 1] - route[leg];
					const float		share = std::clamp(glm::dot(at - route[leg], along) / glm::dot(along, along), 0.0F, 1.0F);
					nearest = std::min(nearest, glm::distance(at, route[leg] + along * share));
				}
				return nearest;
			};
			int tick = 0;
			for (; tick < 400 && world->getComponent<MovementTarget>(entity)->active; ++tick) {
				world->update(1.0F / 60.0F);
				EXPECT_LE(offRoute(), 2.0F * test::kPlaceRoundingMeters) << "speed " << static_cast<int>(speed) << ", tick " << tick;
			}
			EXPECT_LT(tick, 400) << "arrives";
		}
	}
}

// Kept off a corner within reach, by a wall or somebody in the way, he goes on to the next; kept off one farther away he
// goes on trying for it. A pause isn't being kept off.
TEST_F(MovementTimeScaleTest, ACornerHeIsKeptOffIsPassedBy) {
	for (const auto& [offBy, passes] : {std::pair{0.1F, true}, std::pair{0.3F, false}}) {
		const world::WorldPoint held = kLanding + glm::vec2{1.0F - offBy, 0.0F};
		const EntityID			entity = createMover({1.0F - offBy, 0.0F}, {1.0F, 3.0F});
		world->addComponent<NavPath>(
			entity,
			NavPath{.waypoints = test::pointsFromLanding({{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 3.0F}}), .current = 1, .valid = true}
		);
		const auto tick = [&] {
			world->update(1.0F / 60.0F);
			world->getComponent<Location>(entity)->point = held;
			return world->getComponent<NavPath>(entity)->current;
		};
		timeSystem->setSpeed(GameSpeed::Normal);
		EXPECT_EQ(tick(), 1U);
		timeSystem->setSpeed(GameSpeed::Paused);
		EXPECT_EQ(tick(), 1U);
		timeSystem->setSpeed(GameSpeed::Normal);
		EXPECT_EQ(tick(), passes ? 2U : 1U) << offBy;
	}
}

// At 10x the stride is a metre a tick: it runs through dense corners and stops on the goal, never
// past it.
TEST_F(MovementTimeScaleTest, FastForwardThroughDenseCornersStopsOnTheGoal) {
	timeSystem->setSpeed(GameSpeed::VeryFast);
	const glm::vec2 goal{3.0F, 0.0F};
	auto			entity = createMover({0.0F, 0.0F}, goal);
	NavPath			path;
	for (int i = 1; i <= 10; ++i) {
		path.waypoints.push_back(kLanding + glm::vec2{0.5F + 0.05F * static_cast<float>(i), i % 2 == 0 ? 0.0F : 0.01F});
	}
	path.waypoints.push_back(kLanding + goal);
	path.valid = true;
	world->addComponent<NavPath>(entity, path);

	const auto* location = world->getComponent<Location>(entity);
	float last = world::offset(kLanding, location->point).x;
	const int	ticks = [&] {
		  for (int i = 1; i <= 100; ++i) {
			  world->update(kDt);
			  EXPECT_GE(world::offset(kLanding, location->point).x, last) << "tick " << i;
			  EXPECT_LE(world::offset(kLanding, location->point).x, goal.x + test::kPlaceRoundingMeters) << "tick " << i << ": past the goal";
			  last = world::offset(kLanding, location->point).x;
			  if (!world->getComponent<MovementTarget>(entity)->active) {
				  return i;
			  }
		  }
		  return -1;
	}();
	EXPECT_GT(ticks, 0) << "arrives";
	EXPECT_LT(glm::distance(world::offset(kLanding, location->point), goal), 0.1F + test::kPlaceRoundingMeters);
}

// Paused, a mover on a route doesn't move, and still faces where it is going.
TEST_F(MovementTimeScaleTest, PausedRouteHoldsStill) {
	timeSystem->setSpeed(GameSpeed::Paused);
	auto	entity = createMover({0.0F, 0.0F}, {0.0F, 5.0F});
	NavPath path;
	path.waypoints = test::pointsFromLanding({{0.0F, 5.0F}});
	path.valid	   = true;
	world->addComponent<NavPath>(entity, path);
	world->addComponent<FacingDirection>(entity, FacingDirection{});
	for (int i = 0; i < 10; ++i) {
		world->update(kDt);
	}
	EXPECT_EQ(world::offset(kLanding, world->getComponent<ecs::Location>(entity)->point), glm::vec2(0.0F, 0.0F));
	EXPECT_EQ(world->getComponent<FacingDirection>(entity)->direction, CardinalDirection::Down);
	EXPECT_TRUE(world->getComponent<MovementTarget>(entity)->active);
}

// A mover is held only when it is told to walk and gets nowhere: one walking very slowly, and one waiting for ground to
// be meshed, keep their routes however long it takes.
TEST_F(MovementTimeScaleTest, SlowWalkOrAWaitForGroundKeepsItsRoute) {
	timeSystem->setSpeed(GameSpeed::Normal);
	const glm::vec2 goal{6.0F, 0.0F};
	const EntityID	entity = createMover({0.0F, 0.0F}, goal, 0.02F);
	NavPath			path;
	path.waypoints = test::pointsFromLanding({goal});
	path.valid = true;
	world->addComponent<NavPath>(entity, path);
	const auto keepsWalking = [&] { return world->getComponent<NavPath>(entity)->valid && world->getComponent<MovementTarget>(entity)->active; };

	for (int i = 0; i < 1200; ++i) {
		world->update(kDt);
	}
	EXPECT_TRUE(keepsWalking()) << "a minute's walk of 1.2 m";

	// Nav with no ground meshed lets nobody take a step.
	world->registerSystem<NavigationSystem>();
	world->getComponent<MovementTarget>(entity)->speed = 2.0F;
	const world::WorldPoint waitsAt = world->getComponent<Location>(entity)->point;
	for (int i = 0; i < 1200; ++i) {
		world->update(kDt);
	}
	EXPECT_EQ(world->getComponent<Location>(entity)->point, waitsAt);
	EXPECT_TRUE(keepsWalking()) << "a minute's wait at the edge of meshed ground";
}

// Held on his way to a creature that walks on, he is held all the same and gives the route up. Sent after another creature,
// he starts the count over.
TEST_F(MovementTimeScaleTest, HeldOnTheWayToACreatureThatWalksOnHeGivesTheRouteUp) {
	timeSystem->setSpeed(GameSpeed::Normal);
	const EntityID entity = createMover({0.0F, 0.0F}, {20.0F, 0.0F});
	NavPath		   path;
	path.waypoints = test::pointsFromLanding({{20.0F, 0.0F}});
	path.valid = true;
	world->addComponent<NavPath>(entity, path);
	world->addComponent<Task>(entity, Task{});
	Task& task = *world->getComponent<Task>(entity);
	task.state = TaskState::Moving;
	task.chain.stepTarget.identity = MoverKey{world->createEntity()};
	const auto& walk = *world->getComponent<MovementTarget>(entity);
	float		creatureX = 20.0F;
	const auto	holdUntil = [&](auto&& until) {
		 for (int i = 0; i < 600 && !until(); ++i) {
			 creatureX += 0.1F;
			 task.targetPosition = fromLanding(creatureX, 0.0F);
			 world->update(kDt);
			 ecs::setPosition(*world, entity, kLanding);
		 }
		 return until();
	};

	ASSERT_TRUE(holdUntil([&] { return walk.progress.looksHeld == 5; }));
	task.chain.stepTarget.identity = MoverKey{world->createEntity()};
	EXPECT_TRUE(holdUntil([&] { return walk.progress.looksHeld == 0; }));
	EXPECT_TRUE(walk.active) << "stopped for what held him on the way to another creature";
	EXPECT_TRUE(holdUntil([&] { return !walk.active; }));
	EXPECT_FALSE(world->getComponent<NavPath>(entity)->valid);
}

// A single far waypoint is walked straight at it, arriving on it, at speed times dt a tick on bare ground and on
// a floor still a blueprint, and at that times the floor material's speed modifier on a built floor: the same
// walk takes the bare time divided by the modifier. A floor built, or removed, while the world is wired changes
// the pace of the next walk.
TEST_F(MovementTimeScaleTest, SingleWaypointIsWalkedStraight) {
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	const assets::MaterialDef* wood = assets::ConstructionRegistry::Get().getMaterial("Wood");
	ASSERT_NE(wood, nullptr);
	ASSERT_NE(wood->speedModifier, 1.0F) << "the test needs a floor that changes the pace";

	// Floors 12 m long and 2 m wide round y = 0 (built), y = 10 (a blueprint), and y = 30 (built once the world is
	// wired); bare ground at y = 20.
	constexpr float					kBareY = 20.0F;
	constexpr float					kBuiltY = 0.0F;
	constexpr float					kBlueprintY = 10.0F;
	constexpr float					kBuiltLaterY = 30.0F;
	construction::ConstructionWorld floors;
	const auto						floorOutline = [&](float centreY) {
		 const std::int64_t centreMm = static_cast<std::int64_t>(centreY * 1000.0F);
		 return geometry::Ring{{-1000, centreMm - 1000}, {12000, centreMm - 1000}, {12000, centreMm + 1000}, {-1000, centreMm + 1000}};
	};
	const construction::CommitResult built = floors.commitFoundation(construction::test::landingFrame(), floorOutline(kBuiltY), "Wood");
	ASSERT_TRUE(built.ok());
	ASSERT_TRUE(floors.setState(built.id, construction::FoundationState::Built));
	ASSERT_TRUE(floors.commitFoundation(construction::test::landingFrame(), floorOutline(kBlueprintY), "Wood").ok());
	const construction::CommitResult builtLater = floors.commitFoundation(construction::test::landingFrame(), floorOutline(kBuiltLaterY), "Wood");
	ASSERT_TRUE(builtLater.ok());
	world->getSystem<MovementSystem>().setConstructionWorld(&floors);

	timeSystem->setSpeed(GameSpeed::Normal);
	const auto walkTicks = [&](float y, float firstStepMeters) {
		const glm::vec2 goal = kTarget + glm::vec2{0.0F, y};
		auto			entity = createMover({0.0F, y}, goal);
		NavPath			path;
		path.waypoints = test::pointsFromLanding({goal});
		path.valid	   = true;
		world->addComponent<NavPath>(entity, path);

		const auto* location = world->getComponent<Location>(entity);
		world->update(kDt);
		EXPECT_TRUE(test::isNear(location->point, {firstStepMeters, y}));
		const int ticks = runToArrival(entity, kDt, 1000);
		EXPECT_GT(ticks, 0) << "at y " << y;
		EXPECT_LT(glm::distance(world::offset(kLanding, location->point), goal), 0.1F + test::kPlaceRoundingMeters) << "at y " << y;
		return ticks + 1;
	};
	const int bareTicks = walkTicks(kBareY, 2.0F * kDt);
	EXPECT_EQ(walkTicks(kBlueprintY, 2.0F * kDt), bareTicks) << "a blueprint floor is bare ground to walk on";
	const int builtTicks = walkTicks(kBuiltY, 2.0F * wood->speedModifier * kDt);
	EXPECT_NEAR(static_cast<float>(builtTicks), static_cast<float>(bareTicks) / wood->speedModifier, 1.0F) << "the built floor's pace";

	EXPECT_EQ(walkTicks(kBuiltLaterY, 2.0F * kDt), bareTicks) << "still a blueprint";
	ASSERT_TRUE(floors.setState(builtLater.id, construction::FoundationState::Built));
	EXPECT_EQ(walkTicks(kBuiltLaterY, 2.0F * wood->speedModifier * kDt), builtTicks) << "built while the world is wired";
	ASSERT_TRUE(floors.removeFoundation(built.id));
	EXPECT_EQ(walkTicks(kBuiltY, 2.0F * kDt), bareTicks) << "a removed floor is bare ground";

	world->getSystem<MovementSystem>().setConstructionWorld(nullptr);
	assets::ConstructionRegistry::Get().clear();
}

// Every mover walks at the terrain's pace, the modifier of the surface drawn under him, and a built floor wins
// over whatever is under it, a floor whose modifier is 1 included.
TEST_F(MovementTimeScaleTest, TerrainSetsThePaceAndABuiltFloorWinsOverIt) {
	constexpr float kSandModifier = 0.75F;
	world::SurfaceSpeedModifiers modifiers;
	modifiers.fill(1.0F);
	modifiers[static_cast<std::size_t>(world::Surface::Sand)] = kSandModifier;
	modifiers[static_cast<std::size_t>(world::Surface::Rock)] = 1.05F;

	assets::ConstructionRegistry& construction = assets::ConstructionRegistry::Get();
	construction.clear();
	const test_support::TempFolder temporary{"terrain-pace"};
	const std::filesystem::path	   materialsPath = temporary.path() / "materials.xml";
	const std::string			   rates =
		"<costRatePerSquareMeter>2</costRatePerSquareMeter><workRatePerSquareMeter>12</workRatePerSquareMeter><hp>40</hp>"
		"<flammability>0.8</flammability><beauty>1</beauty>";
	std::ofstream(materialsPath) << R"(<ConstructionMaterials><Foundation>)"
								 << R"(<Material name="Wood">)" << rates << R"(<speedModifier>1.15</speedModifier>)"
								 << R"(<pattern><palette><color>#A8764BFF</color></palette></pattern></Material>)"
								 << R"(<Material name="Plain">)" << rates << R"(<speedModifier>1.0</speedModifier>)"
								 << R"(<pattern><palette><color>#808080FF</color></palette></pattern></Material>)"
								 << R"(</Foundation></ConstructionMaterials>)";
	ASSERT_TRUE(construction.loadMaterials(materialsPath.string()));

	// Desert: sand with a few rock outcrops.
	testing::LaidGround							   desert(worldgen::Biome::HotDesert, 500.0);
	world::globe::GroundKeeper&					   ground = desert.made.keeper();
	MovementSystem&								   movement = world->getSystem<MovementSystem>();
	movement.setGround(&ground, modifiers, 0.5F);
	const auto surfaceAt = [&ground](world::WorldPoint point) {
		return ground.groundAt(point.place(), world::globe::GroundScope::Simulation)->answers.surfaceAt(point.place());
	};

	// Two rows 4 m apart drawn Sand the whole walk, every half metre.
	constexpr float kStartX = 20.5F;
	const auto		sandAlong = [&](float y) {
		 for (float x = kStartX - 1.0F; x <= kStartX + kTarget.x + 1.0F; x += 0.5F) {
			 if (surfaceAt(kLanding + glm::vec2{x, y}) != world::Surface::Sand) {
				 return false;
			 }
		 }
		 return true;
	};
	float sandY = 0.0F;
	for (float y = 20.5F; y < 200.0F && sandY == 0.0F; y += 1.0F) {
		sandY = sandAlong(y) && sandAlong(y + 4.0F) ? y : 0.0F;
	}
	ASSERT_NE(sandY, 0.0F) << "two sand rows 4 m apart";

	timeSystem->setSpeed(GameSpeed::Normal);
	const auto walkTicks = [&](glm::vec2 start, float firstStepMeters) {
		const glm::vec2 goal = start + kTarget;
		auto			entity = createMover(start, goal);
		NavPath			path;
		path.waypoints = test::pointsFromLanding({goal});
		path.valid	   = true;
		world->addComponent<NavPath>(entity, path);

		const auto* location = world->getComponent<Location>(entity);
		world->update(kDt);
		EXPECT_NEAR(world::offset(kLanding, location->point).x, start.x + firstStepMeters, test::kPlaceRoundingMeters) << "from " << start.x << ", " << start.y;
		const int ticks = runToArrival(entity, kDt, 1000);
		EXPECT_GT(ticks, 0) << "from " << start.x << ", " << start.y;
		return ticks + 1;
	};

	const glm::vec2 sandStart{kStartX, sandY};
	EXPECT_FLOAT_EQ(movement.groundSpeedScale(kLanding + sandStart), kSandModifier);
	movement.setGround(nullptr, modifiers, 1.0F);
	const int unscaledTicks = walkTicks(sandStart, 2.0F * kDt);
	movement.setGround(&ground, modifiers, 0.5F);
	EXPECT_NEAR(static_cast<float>(walkTicks(sandStart, 2.0F * kSandModifier * kDt)), static_cast<float>(unscaledTicks) / kSandModifier, 1.0F)
		<< "Sand's pace";

	// Floors 12 m long and 2 m wide over the two sand rows: Wood on the first, Plain (modifier 1) on the second.
	construction::ConstructionWorld floors;
	const auto						floorOutline = [&](float centreY) {
		 const std::int64_t centreMm = std::llround(centreY * 1000.0F);
		 const std::int64_t startMm	 = std::llround(kStartX * 1000.0F) - 1000;
		 return geometry::Ring{{startMm, centreMm - 1000}, {startMm + 12000, centreMm - 1000}, {startMm + 12000, centreMm + 1000}, {startMm, centreMm + 1000}};
	};
	const construction::CommitResult woodFloor = floors.commitFoundation(construction::test::landingFrame(), floorOutline(sandY), "Wood");
	const construction::CommitResult plainFloor = floors.commitFoundation(construction::test::landingFrame(), floorOutline(sandY + 4.0F), "Plain");
	ASSERT_TRUE(woodFloor.ok());
	ASSERT_TRUE(plainFloor.ok());
	ASSERT_TRUE(floors.setState(woodFloor.id, construction::FoundationState::Built));
	ASSERT_TRUE(floors.setState(plainFloor.id, construction::FoundationState::Built));
	movement.setConstructionWorld(&floors);
	EXPECT_FLOAT_EQ(movement.groundSpeedScale(kLanding + sandStart), 1.15F) << "a Wood floor wins over the sand under it";
	const glm::vec2 plainStart{kStartX, sandY + 4.0F};
	EXPECT_FLOAT_EQ(movement.groundSpeedScale(kLanding + plainStart), 1.0F) << "a floor of modifier 1 still wins over sand";
	EXPECT_NEAR(walkTicks(plainStart, 2.0F * kDt), unscaledTicks, 1);

	movement.setConstructionWorld(nullptr);
	movement.setGround(nullptr, modifiers, 1.0F);
	construction.clear();
}

// A kilometre in tens of thousands of steps comes out as long as the steps and straight: what a step rounds off is
// never lost, so where he stands is all the steps he was given, to the nanometre a point is kept in.
TEST_F(MovementTimeScaleTest, AKilometreWalkedInSmallStepsIsAKilometreInItsDirection) {
	timeSystem->setSpeed(GameSpeed::Normal);
	constexpr float	 kTick = 1.0F / 60.0F;
	constexpr double kWalkMeters = 1000.0;
	constexpr double kWithinMeters = 0.002;
	struct Walk {
		EntityID   mover = kInvalidEntity;
		float	   speed = 0.0F;
		glm::dvec2 heading{0.0};
	};
	for (const float speed : {0.4F, 1.4F, 5.3F}) {
		std::vector<Walk> walks;
		for (const double degrees : {0.0, 17.0, 90.0, 133.7, 225.0, 359.9}) {
			const double	 radians = degrees * std::numbers::pi / 180.0;
			const glm::dvec2 heading{std::cos(radians), std::sin(radians)};
			const EntityID	 mover = createMover({0.0F, 0.0F}, glm::vec2(heading * 2.0 * kWalkMeters), speed);
			world->addComponent<NavPath>(mover, NavPath{.waypoints = {kLanding, kLanding + heading * 2.0 * kWalkMeters}, .valid = true});
			walks.push_back({.mover = mover, .speed = speed, .heading = heading});
		}
		const auto ticks = static_cast<int>(kWalkMeters / static_cast<double>(speed * kTick));
		for (int tick = 0; tick < ticks; ++tick) {
			world->update(kTick);
		}
		for (const Walk& walk : walks) {
			const glm::dvec2 walked = world::offsetExact(kLanding, world->getComponent<Location>(walk.mover)->point);
			const double	 along = glm::dot(walked, walk.heading);
			const double	 aside = walked.x * walk.heading.y - walked.y * walk.heading.x;
			EXPECT_NEAR(along, ticks * static_cast<double>(speed * kTick), kWithinMeters) << speed << " m/s toward " << walk.heading.x << ", " << walk.heading.y;
			EXPECT_NEAR(aside, 0.0, kWithinMeters) << speed << " m/s toward " << walk.heading.x << ", " << walk.heading.y;
			world->destroyEntity(walk.mover);
		}
	}
}

// World +Y draws lower on screen, so a mover heading +Y faces the camera (the _down sprite) and one
// heading -Y shows its back (_up). Guards the inverted quantization that rendered the back of the
// head while walking toward the viewer.
TEST_F(MovementTimeScaleTest, FacingFollowsScreenDirection) {
	timeSystem->setSpeed(GameSpeed::Normal);
	const struct {
		glm::vec2		  target;
		CardinalDirection expected;
	} cases[] = {
		{{0.0F, 5.0F}, CardinalDirection::Down},
		{{0.0F, -5.0F}, CardinalDirection::Up},
		{{5.0F, 0.0F}, CardinalDirection::Right},
		{{-5.0F, 0.0F}, CardinalDirection::Left},
	};
	for (const auto& c : cases) {
		auto entity = createMover({0.0F, 0.0F}, c.target);
		world->addComponent<FacingDirection>(entity, FacingDirection{});
		world->update(kDt);
		EXPECT_EQ(world->getComponent<FacingDirection>(entity)->direction, c.expected)
			<< "moving toward (" << c.target.x << ", " << c.target.y << ")";
	}
}

}  // namespace
}  // namespace ecs
