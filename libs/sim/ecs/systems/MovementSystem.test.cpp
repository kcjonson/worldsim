// Movement integrates at the player's speed: PhysicsSystem scales the integration step by
// TimeSystem::speedScale, never the clock rate (so fast-forward moves colonists faster, pause freezes them,
// and a walk keeps its on-screen pace however fast the game clock runs),
// and MovementSystem caps each step to the current target so the larger fast-forward step can't
// overshoot the arrival threshold. These tests pin all three behaviors, with the still-arrives-at-10x
// case guarding the overshoot/ping-pong regression that the step cap exists to prevent.

#include "MovementSystem.h"
#include "PhysicsSystem.h"
#include "TimeSystem.h"

#include "../World.h"
#include "../components/FacingDirection.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Transform.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/GroundSpeedModifiers.h>
#include <assets/TerrainConfig.h>
#include <construction/ConstructionWorld.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>
#include <world/chunk/TerrainSpeeds.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <utility>
#include <ecs/TestPlanetClock.test.h>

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
		world->addComponent<Position>(entity, Position{start});
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{target, speed, true});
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

	const auto* pos = world->getComponent<Position>(entity);
	EXPECT_FLOAT_EQ(pos->value.x, 0.0F) << "Paused colonist must not move";
	EXPECT_FLOAT_EQ(pos->value.y, 0.0F);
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
		 return world->getComponent<Position>(mover)->value.x;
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

	const auto* pos = world->getComponent<Position>(entity);
	EXPECT_LT(glm::distance(pos->value, kTarget), 0.1F) << "Stops on the target, not short or past it";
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
	path.waypoints = {{3.0F, 0.0F}, {3.0F, 3.0F}, goal}; // right, down, right -- two corners to round
	path.valid	   = true;
	world->addComponent<NavPath>(entity, path);

	const int ticks = runToArrival(entity, kDt, 400);
	ASSERT_GT(ticks, 0) << "10x NavPath movement must advance through the waypoints and arrive";

	const auto* pos = world->getComponent<Position>(entity);
	EXPECT_LT(glm::distance(pos->value, goal), 0.1F) << "stops on the final waypoint";
	EXPECT_TRUE(world->getComponent<NavPath>(entity)->done()) << "the path is fully consumed";
}

// A route through trees has corners a few centimetres apart, closer than one tick's stride. The
// stride is spent along the route through every corner it reaches, so the mover never overshoots a
// corner and steps back to it, and covers speed times dt each tick. A 0.1 s tick makes the 0.2 m
// stride longer than the corner advance radius, as in the game at low frame rates.
TEST_F(MovementTimeScaleTest, DenseCornersAreWalkedWithoutSteppingBack) {
	timeSystem->setSpeed(GameSpeed::Normal);
	constexpr float kLongDt = 0.1F;
	const glm::vec2 goal{3.0F, 0.0F};
	auto			entity = createMover({0.0F, 0.0F}, goal);
	NavPath			path;
	for (int i = 1; i <= 10; ++i) {
		path.waypoints.push_back({0.5F + 0.05F * static_cast<float>(i), i % 2 == 0 ? 0.0F : 0.01F});
	}
	path.waypoints.push_back(goal);
	path.valid = true;
	world->addComponent<NavPath>(entity, path);

	const auto* pos	  = world->getComponent<Position>(entity);
	glm::vec2	last  = pos->value;
	const float stride = 2.0F * kLongDt;
	for (int i = 0; i < 12; ++i) {
		world->update(kLongDt);
		ASSERT_GE(pos->value.x, last.x) << "tick " << i << ": stepped back";
		EXPECT_NEAR(glm::distance(pos->value, last), stride, 0.05F * stride) << "tick " << i;
		last = pos->value;
	}
	EXPECT_GT(pos->value.x, 1.1F) << "through the corners at full speed";
}

// At 10x the stride is a metre a tick: it runs through dense corners and stops on the goal, never
// past it.
TEST_F(MovementTimeScaleTest, FastForwardThroughDenseCornersStopsOnTheGoal) {
	timeSystem->setSpeed(GameSpeed::VeryFast);
	const glm::vec2 goal{3.0F, 0.0F};
	auto			entity = createMover({0.0F, 0.0F}, goal);
	NavPath			path;
	for (int i = 1; i <= 10; ++i) {
		path.waypoints.push_back({0.5F + 0.05F * static_cast<float>(i), i % 2 == 0 ? 0.0F : 0.01F});
	}
	path.waypoints.push_back(goal);
	path.valid = true;
	world->addComponent<NavPath>(entity, path);

	const auto* pos	 = world->getComponent<Position>(entity);
	float		last = pos->value.x;
	const int	ticks = [&] {
		  for (int i = 1; i <= 100; ++i) {
			  world->update(kDt);
			  EXPECT_GE(pos->value.x, last) << "tick " << i;
			  EXPECT_LE(pos->value.x, goal.x + 1e-4F) << "tick " << i << ": past the goal";
			  last = pos->value.x;
			  if (!world->getComponent<MovementTarget>(entity)->active) {
				  return i;
			  }
		  }
		  return -1;
	}();
	EXPECT_GT(ticks, 0) << "arrives";
	EXPECT_LT(glm::distance(pos->value, goal), 0.1F);
}

// Paused, a mover on a route doesn't move, and still faces where it is going.
TEST_F(MovementTimeScaleTest, PausedRouteHoldsStill) {
	timeSystem->setSpeed(GameSpeed::Paused);
	auto	entity = createMover({0.0F, 0.0F}, {0.0F, 5.0F});
	NavPath path;
	path.waypoints = {{0.0F, 5.0F}};
	path.valid	   = true;
	world->addComponent<NavPath>(entity, path);
	world->addComponent<FacingDirection>(entity, FacingDirection{});
	for (int i = 0; i < 10; ++i) {
		world->update(kDt);
	}
	EXPECT_EQ(world->getComponent<Position>(entity)->value, glm::vec2(0.0F, 0.0F));
	EXPECT_EQ(world->getComponent<FacingDirection>(entity)->direction, CardinalDirection::Down);
	EXPECT_TRUE(world->getComponent<MovementTarget>(entity)->active);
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
	const construction::CommitResult built = floors.commitFoundation(floorOutline(kBuiltY), "Wood");
	ASSERT_TRUE(built.ok());
	ASSERT_TRUE(floors.setState(built.id, construction::FoundationState::Built));
	ASSERT_TRUE(floors.commitFoundation(floorOutline(kBlueprintY), "Wood").ok());
	const construction::CommitResult builtLater = floors.commitFoundation(floorOutline(kBuiltLaterY), "Wood");
	ASSERT_TRUE(builtLater.ok());
	world->getSystem<MovementSystem>().setConstructionWorld(&floors);

	timeSystem->setSpeed(GameSpeed::Normal);
	const auto walkTicks = [&](float y, float firstStepMeters) {
		const glm::vec2 goal = kTarget + glm::vec2{0.0F, y};
		auto			entity = createMover({0.0F, y}, goal);
		NavPath			path;
		path.waypoints = {goal};
		path.valid	   = true;
		world->addComponent<NavPath>(entity, path);

		const auto* pos = world->getComponent<Position>(entity);
		world->update(kDt);
		EXPECT_NEAR(pos->value.x, firstStepMeters, 1e-5F) << "at y " << y;
		EXPECT_FLOAT_EQ(pos->value.y, y);
		const int ticks = runToArrival(entity, kDt, 1000);
		EXPECT_GT(ticks, 0) << "at y " << y;
		EXPECT_LT(glm::distance(pos->value, goal), 0.1F) << "at y " << y;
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

// Every mover walks at the terrain's pace, read from the tile under him: Sand's from its ground def, and a
// stream's (a Water tile) the wading pace from the terrain config. A built floor wins over whatever is under it,
// a floor whose modifier is 1 included.
TEST_F(MovementTimeScaleTest, TerrainSetsThePaceAndABuiltFloorWinsOverIt) {
	assets::AssetRegistry& definitions = assets::AssetRegistry::Get();
	definitions.clearDefinitions();
	ASSERT_GT(definitions.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / "ground").string(), assets::AssetChecks::Game), 0U);
	assets::TerrainConfig terrainConfig;
	ASSERT_TRUE(terrainConfig.loadFromFile(test_support::repoRoot() / "assets" / "config", std::filesystem::path("terrain") / "terrain.xml"));

	assets::ConstructionRegistry& construction = assets::ConstructionRegistry::Get();
	construction.clear();
	ASSERT_TRUE(construction.load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	const test_support::TempFolder temporary{"terrain-pace"};
	const std::filesystem::path	   plainPath = temporary.path() / "materials.xml";
	std::ofstream(plainPath)
		<< R"(<ConstructionMaterials><Foundation><Material name="Plain"><speedModifier>1.0</speedModifier></Material></Foundation></ConstructionMaterials>)";
	ASSERT_TRUE(construction.loadMaterials(plainPath.string()));
	const assets::MaterialDef* wood = construction.getMaterial("Wood");
	ASSERT_NE(wood, nullptr);

	// One desert chunk, sand with a few rock outcrops, and a pond well away from the sand rows walked.
	constexpr worldgen::PondNetwork2D::Pond kPond{.cx = 400.0, .cy = 400.0, .radius = 20.0F, .phaseA = 0.0F, .phaseB = 0.0F, .depth = 60};
	world::ChunkManager chunks(std::make_unique<world::SyntheticWorldSampler>(7U, world::SyntheticMap{.biome = world::Biome::HotDesert, .pond = kPond}));
	chunks.setLoadRadius(0);
	chunks.update({256.0F, 256.0F});
	chunks.finishPendingGeneration();
	const world::TerrainSpeeds terrain(chunks, assets::groundSpeedModifiers(definitions, terrainConfig.wadingSpeedModifier()));
	MovementSystem&			   movement = world->getSystem<MovementSystem>();
	movement.setTerrainSpeeds(&terrain);

	constexpr float kStartX = 20.5F;
	const auto		surfaceAlong = [&](glm::vec2 start, world::Surface surface) {
		 for (float x = start.x - 1.0F; x <= start.x + kTarget.x + 1.0F; x += 1.0F) {
			 const world::TileData* tile = chunks.tileAt({x, start.y});
			 if (tile == nullptr || tile->surface != surface) {
				 return false;
			 }
		 }
		 return true;
	};
	float sandY = 0.0F;
	for (float y = 20.5F; y < 200.0F && sandY == 0.0F; y += 1.0F) {
		sandY = surfaceAlong({kStartX, y}, world::Surface::Sand) && surfaceAlong({kStartX, y + 4.0F}, world::Surface::Sand) ? y : 0.0F;
	}
	ASSERT_NE(sandY, 0.0F) << "two sand rows 4 m apart, every tile of the walk";
	constexpr glm::vec2 kWaterStart{395.5F, 400.5F};
	ASSERT_TRUE(surfaceAlong(kWaterStart, world::Surface::Water)) << "the walk crosses the pond, which the tiles say is water";

	timeSystem->setSpeed(GameSpeed::Normal);
	const auto walkTicks = [&](glm::vec2 start, float firstStepMeters) {
		const glm::vec2 goal = start + kTarget;
		auto			entity = createMover(start, goal);
		NavPath			path;
		path.waypoints = {goal};
		path.valid	   = true;
		world->addComponent<NavPath>(entity, path);

		const auto* pos = world->getComponent<Position>(entity);
		world->update(kDt);
		EXPECT_NEAR(pos->value.x, start.x + firstStepMeters, 1e-4F) << "from " << start.x << ", " << start.y;
		const int ticks = runToArrival(entity, kDt, 1000);
		EXPECT_GT(ticks, 0) << "from " << start.x << ", " << start.y;
		return ticks + 1;
	};

	const glm::vec2 sandStart{kStartX, sandY};
	EXPECT_FLOAT_EQ(movement.groundSpeedScale(sandStart), 0.75F) << "Sand's ground def";
	movement.setTerrainSpeeds(nullptr);
	const int unscaledTicks = walkTicks(sandStart, 2.0F * kDt);
	movement.setTerrainSpeeds(&terrain);
	const int sandTicks = walkTicks(sandStart, 2.0F * 0.75F * kDt);
	EXPECT_NEAR(static_cast<float>(sandTicks), static_cast<float>(unscaledTicks) / 0.75F, 1.0F) << "Sand's pace";

	EXPECT_FLOAT_EQ(movement.groundSpeedScale(kWaterStart), 0.5F) << "the wading pace";
	EXPECT_NEAR(static_cast<float>(walkTicks(kWaterStart, 2.0F * 0.5F * kDt)), static_cast<float>(unscaledTicks) / 0.5F, 1.0F) << "wading";

	// Floors 12 m long and 2 m wide over the two sand rows: Wood on the first, Plain (modifier 1) on the second.
	construction::ConstructionWorld floors;
	const auto						floorOutline = [&](float centreY) {
		 const std::int64_t centreMm = static_cast<std::int64_t>(std::lround(centreY * 1000.0F));
		 const std::int64_t startMm = static_cast<std::int64_t>(kStartX * 1000.0F) - 1000;
		 return geometry::Ring{{startMm, centreMm - 1000}, {startMm + 12000, centreMm - 1000}, {startMm + 12000, centreMm + 1000}, {startMm, centreMm + 1000}};
	};
	const construction::CommitResult woodFloor = floors.commitFoundation(floorOutline(sandY), "Wood");
	const construction::CommitResult plainFloor = floors.commitFoundation(floorOutline(sandY + 4.0F), "Plain");
	ASSERT_TRUE(woodFloor.ok());
	ASSERT_TRUE(plainFloor.ok());
	ASSERT_TRUE(floors.setState(woodFloor.id, construction::FoundationState::Built));
	ASSERT_TRUE(floors.setState(plainFloor.id, construction::FoundationState::Built));
	movement.setConstructionWorld(&floors);
	EXPECT_FLOAT_EQ(movement.groundSpeedScale(sandStart), wood->speedModifier) << "the floor wins over the sand under it";
	EXPECT_NEAR(static_cast<float>(walkTicks(sandStart, 2.0F * wood->speedModifier * kDt)), static_cast<float>(unscaledTicks) / wood->speedModifier, 1.0F)
		<< "the floor's pace";
	const glm::vec2 plainStart{kStartX, sandY + 4.0F};
	EXPECT_FLOAT_EQ(movement.groundSpeedScale(plainStart), 1.0F) << "a floor of modifier 1 still wins over sand";
	EXPECT_EQ(walkTicks(plainStart, 2.0F * kDt), unscaledTicks);

	movement.setConstructionWorld(nullptr);
	movement.setTerrainSpeeds(nullptr);
	construction.clear();
	definitions.clearDefinitions();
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
