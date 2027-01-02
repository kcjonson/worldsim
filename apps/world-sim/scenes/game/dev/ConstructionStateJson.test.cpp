#include "scenes/game/dev/ConstructionStateJson.h"
#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DoorCommand.h"
#include "scenes/game/dev/JsonZero.test.h"
#include <construction/ConstructionPoints.test.h>
#include <construction/CourtyardFloor.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <ecs/LandingPoints.test.h>
#include <fields/FieldTestSupport.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <test-support/RepoRoot.h>

#include <string>
#include <utility>
#include <vector>

namespace {

	class ConstructionStateJsonTest : public ::testing::Test {
	  protected:
		const world_sim::DevLanding landing{ecs::test::kLanding};
	};

	using cedar::Vec2;

	bool contains(const std::string& json, const std::string& piece) {
		return world_sim::testing::withoutSignOfZero(json).find(piece) != std::string::npos;
	}

	construction::SegmentId commitWall(construction::ConstructionWorld& world, Vec2 start, Vec2 end) {
		const construction::SegmentCommitResult wall = world.commitSegment(
			construction::test::landingFrame(), geometry::quantize(start), geometry::quantize(end), "Wood", "Standard", construction::kInvalidFoundation, world.version()
		);
		EXPECT_TRUE(wall.ok());
		return wall.id;
	}

	const world_sim::BlueprintFragment kNoBlueprint = [](ecs::EntityID) { return std::string(); };

} // namespace

TEST_F(ConstructionStateJsonTest, AFoundationsCornersKeepTheRingsOrderWithoutRepeatingTheFirst) {
	construction::ConstructionWorld world;
	const construction::CommitResult floor = construction::test::commitFoundation(world, construction::test::pointsAtMeters(std::vector<Vec2>{{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 3.0F}, {0.0F, 3.0F}}), "Wood");
	ASSERT_TRUE(floor.ok());
	const std::string json = world_sim::cornersJson(world.get(floor.id)->ring);
	EXPECT_TRUE(world_sim::testing::containsNear(json, "[{\"x\":0.000,\"y\":0.000},{\"x\":4.000,\"y\":0.000},{\"x\":4.000,\"y\":3.000},{\"x\":0.000,\"y\":3.000}]")) << json;
}

TEST_F(ConstructionStateJsonTest, HolesAreCornersOfTheirOwn) {
	construction::ConstructionWorld	 world;
	const construction::FoundationId floor = construction::test::floorRoundACourtyard(world, construction::test::landingFrame());
	const std::string				 hole = world_sim::cornersJson(world.get(floor)->holes.front());
	EXPECT_EQ(world_sim::holesJson({}), "[]");
	EXPECT_EQ(world_sim::holesJson(world.get(floor)->holes), "[" + hole + "]");

	const geometry::Ring part = construction::test::boxRing({9000, 0}, {12000, 12000});
	ASSERT_TRUE(world
					.commitRemoval(
						floor,
						construction::test::landingFrame(),
						part,
						geometry::RegionPolygon{construction::test::boxRing({0, 0}, {9000, 12000}), {construction::test::kCourtyardOpen}}
					)
					.ok());
	const construction::FloorRemoval& removal = world.removals().front();
	const std::string				  json = world_sim::removalsJson(world, kNoBlueprint);
	EXPECT_NE(
		json.find(
			"\"holes\":[],\"outline\":" + world_sim::cornersJson(removal.outline) +
			",\"outlineHoles\":" + world_sim::holesJson(removal.outlineHoles)
		),
		std::string::npos
	) << json;
	EXPECT_EQ(removal.outlineHoles.size(), 1U);
}

TEST_F(ConstructionStateJsonTest, AnOpeningAtTheMiddleOfAWallIsOnTheWallsLine) {
	if (construction::tooCloseToPole(ecs::test::kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	construction::ConstructionWorld world;
	const construction::SegmentId wall = commitWall(world, {13.0F, 0.5F}, {17.0F, 0.5F});
	const construction::OpeningId door = world.addOpening(wall, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, construction::kInvalidOpening);
	const std::string json = world_sim::openingsJson(world, kNoBlueprint);
	EXPECT_TRUE(contains(json, "\"wall\":" + std::to_string(wall) + ",\"fractionAlongWall\":0.500,")) << json;
	EXPECT_TRUE(world_sim::testing::containsNear(json, "\"x\":15.000,\"y\":0.500")) << json;
	EXPECT_TRUE(contains(json, "\"type\":\"Door\"")) << json;
}

// Far from the landing its own east and north are not the landing's: the step along the wall is taken where the wall is.
TEST_F(ConstructionStateJsonTest, AnOpeningFarFromTheLandingIsOnItsWall) {
	if (construction::tooCloseToPole(ecs::test::kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	construction::ConstructionWorld world;
	const world::Frame				far = world::Frame::at(construction::test::landingFrame().point(glm::dvec2(300000.0, 0.0)));
	if (construction::tooCloseToPole(far.origin())) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	const construction::SegmentCommitResult wall = world.commitSegment(far, {0, 0}, {4000, 3000}, "Wood", "Standard", construction::kInvalidFoundation, world.version());
	ASSERT_TRUE(wall.ok());
	ASSERT_NE(world.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
	const glm::dvec2 middle = world_sim::devMetersFromLanding(far.point(geometry::Vec2i64{2000, 1500}));
	const auto		 json = nlohmann::json::parse(world_sim::openingsJson(world, kNoBlueprint));
	EXPECT_NEAR(json.at(0).at("x").get<double>(), middle.x, 0.003);
	EXPECT_NEAR(json.at(0).at("y").get<double>(), middle.y, 0.003);
}

TEST_F(ConstructionStateJsonTest, AnOpeningNamesItsOwnThicknessAndWhatTheRegistryMakesOfIt) {
	construction::ConstructionWorld world;
	const construction::SegmentId wall = commitWall(world, {13.0F, 0.5F}, {17.0F, 0.5F});
	ASSERT_NE(world.addOpening(wall, 0.5F, "Door", "Wood", "Thick"), construction::kInvalidOpening);

	assets::ConstructionRegistry::Get().clear();
	EXPECT_TRUE(contains(world_sim::openingsJson(world, kNoBlueprint), "\"thicknessPreset\":\"Thick\",\"thicknessMeters\":0.000,"))
		<< "a preset the registry does not hold";
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	const std::string json = world_sim::openingsJson(world, kNoBlueprint);
	assets::ConstructionRegistry::Get().clear();
	EXPECT_TRUE(contains(json, "\"material\":\"Wood\",\"thicknessPreset\":\"Thick\",\"thicknessMeters\":0.120,\"wall\":")) << json;
}

TEST_F(ConstructionStateJsonTest, ASplitWallKeepsItsOpeningOnAWallThatExists) {
	if (construction::tooCloseToPole(ecs::test::kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	construction::ConstructionWorld world;
	const construction::SegmentId wall = commitWall(world, {0.0F, 0.0F}, {8.0F, 0.0F});
	ASSERT_NE(world.addOpening(wall, 0.75F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
	commitWall(world, {4.0F, -4.0F}, {4.0F, 0.0F});
	ASSERT_EQ(world.openings().size(), 1U);
	const construction::SegmentId onWall = world.openings().front().segment;
	ASSERT_NE(world.getSegment(onWall), nullptr);
	const std::string json = world_sim::openingsJson(world, kNoBlueprint);
	EXPECT_TRUE(contains(json, "\"wall\":" + std::to_string(onWall) + ",\"fractionAlongWall\":0.500,")) << json;
	EXPECT_TRUE(world_sim::testing::containsNear(json, "\"x\":6.000,\"y\":0.000")) << json;
}

TEST_F(ConstructionStateJsonTest, AnOpeningWithABlueprintEntityTakesTheFragment) {
	construction::ConstructionWorld world;
	const construction::SegmentId wall = commitWall(world, {0.0F, 0.0F}, {4.0F, 0.0F});
	const construction::OpeningId door = world.addOpening(wall, 0.5F, "Door", "Wood", "Regular");
	ASSERT_NE(door, construction::kInvalidOpening);
	const world_sim::BlueprintFragment fragment = [](ecs::EntityID) { return std::string(",\"phase\":\"Clearing\""); };
	EXPECT_FALSE(contains(world_sim::openingsJson(world, fragment), "\"phase\"")) << "no entity yet";
	ASSERT_TRUE(world.setOpeningEntity(door, 7));
	EXPECT_TRUE(contains(world_sim::openingsJson(world, fragment), ",\"entity\":7,\"x\":2.000,\"y\":0.000,\"phase\":\"Clearing\"}"));
}

// The door verb sets what the doors view reads, for a blueprint too, and refuses what is no door. The view lists doors alone,
// each at the middle of its doorway.
TEST_F(ConstructionStateJsonTest, TheDoorVerbSetsWhatTheDoorsViewReads) {
	if (construction::tooCloseToPole(ecs::test::kLanding)) {
		GTEST_SKIP() << "nobody builds this near a pole";
	}
	assets::ConstructionRegistry::Get().clear();
	ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
	construction::ConstructionWorld world;
	const construction::SegmentId	wall = commitWall(world, {13.0F, 0.5F}, {17.0F, 0.5F});
	const construction::OpeningId	built = world.addOpening(wall, 0.25F, "Door", "Wood", "Regular");
	const construction::OpeningId	window = world.addOpening(wall, 0.5F, "Window", "Wood", "Regular");
	const construction::OpeningId	planned = world.addOpening(wall, 0.75F, "Door", "Wood", "Regular");
	world.setOpeningState(built, construction::FoundationState::Built);

	EXPECT_EQ(world_sim::setDoorNamed(world, std::to_string(planned), "locked-closed"), "");
	ecs::World ecsWorld;
	auto&	   doors = ecsWorld.registerSystem<ecs::DoorSystem>();
	doors.setConstructionWorld(&world);
	ecsWorld.update(0.1F);
	const std::string json = world_sim::doorsJson(world, doors);
	EXPECT_TRUE(contains(json, "{\"settingVersion\":1,\"doors\":[{\"id\":" + std::to_string(built) + ",\"wall\":" + std::to_string(wall))) << json;
	EXPECT_TRUE(world_sim::testing::containsNear(json, "\"x\":14.000,\"y\":0.500,\"built\":true,\"setting\":\"ordinary\",\"state\":\"closed\"}")) << json;
	EXPECT_TRUE(world_sim::testing::containsNear(json, "\"x\":16.000,\"y\":0.500,\"built\":false,\"setting\":\"locked-closed\",\"state\":null}]}")) << json;
	EXPECT_FALSE(contains(json, "\"id\":" + std::to_string(window) + ",")) << json;

	EXPECT_EQ(world_sim::setDoorNamed(world, "99", "always-open"), "door: no door #99");
	EXPECT_EQ(
		world_sim::setDoorNamed(world, std::to_string(window), "always-open"),
		"door: opening #" + std::to_string(window) + " is a Window, not a door"
	);
	EXPECT_EQ(
		world_sim::setDoorNamed(world, std::to_string(built), "open"), "door: set= is ordinary, always-open, or locked-closed, not 'open'"
	);
	EXPECT_EQ(world_sim::doorsJson(world, doors), json) << "a refusal sets nothing";

	ASSERT_EQ(world_sim::setDoorNamed(world, std::to_string(built), "always-open"), "");
	ecsWorld.update(0.1F);
	EXPECT_TRUE(contains(world_sim::doorsJson(world, doors), "\"setting\":\"always-open\",\"state\":\"open\"}"));
	assets::ConstructionRegistry::Get().clear();
}

TEST_F(ConstructionStateJsonTest, AFieldSaysItsNameItsRowsAndItsCorners) {
	fields::FieldStore		  store(fields::test::kRules);
	const ecs::StripSystem	   strips;
	const ecs::CropSystem	   crops;
	const fields::WorkedGround worked;
	EXPECT_EQ(world_sim::fieldsJson(store, strips, crops, worked), "[]");
	ASSERT_EQ(store.add(construction::test::landingFrame(), {{0, 0}, {4000, 0}, {4000, 3000}, {0, 3000}}, 30'500).refusal, "");
	ASSERT_EQ(store.rename(1, "The \"big\" one"), "");
	EXPECT_EQ(
		world_sim::fieldsJson(store, strips, crops, worked),
		"[{\"id\":1,\"name\":\"The \\\"big\\\" one\",\"entity\":0,\"rowDegrees\":30.500,\"crop\":\"\",\"openStrips\":0,\"stripsToSow\":0,\"stripsToReap\":0,\"plantings\":[],\"corners\":" +
			world_sim::cornersJson(store.get(1)->outline) + "}]"
	);
}

// Without it a tester reads a crop as Ripe days before anybody may cut it, or can't tell one that is losing its yield.
TEST_F(ConstructionStateJsonTest, AFieldSaysWhatStandsInIt) {
	assets::AssetDefinition plant;
	plant.defName = "Test_Grower";
	plant.ageClasses = {{.name = "Young"}, {.name = "Ripe"}, {.name = "PastRipe"}};
	plant.cultivation = assets::Cultivation{
		.ceilingC = 30.0F,
		.stages = {{.ageClass = 0, .degreeDays = 100.0F}, {.ageClass = 1, .degreeDays = 100.0F}},
		.ripe = 1,
		.pastRipe = 2,
		.holdsDays = 10.0F,
		.lossPerDay = 0.1F,
	};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(plant));

	fields::FieldStore	 store(fields::test::kRules);
	fields::WorkedGround worked;
	ecs::World			 world;
	world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
	auto& crops = world.registerSystem<ecs::CropSystem>();
	crops.setFields(&store, &worked);
	const ecs::StripSystem strips;
	ASSERT_EQ(store.add(construction::test::landingFrame(), {{0, 0}, {4000, 0}, {4000, 3000}, {0, 3000}}, 0).refusal, "");
	ASSERT_EQ(store.setCrop(1, assets::AssetRegistry::Get().getDefNameId("Test_Grower")), "");
	store.setEntity(1, 7);
	const std::vector<geometry::RegionPolygon> ground{{{{0, 0}, {4000, 0}, {4000, 1000}, {0, 1000}}, {}}};
	worked.join(fields::axesOf(*store.get(1)), ground);
	const fields::PlantingId id = crops.sow(*store.get(1), ground);

	struct Case {
		fields::Growth growth;
		const char*	   json;
	};
	for (const Case& each : {
			 Case{{}, "\"degreeDays\":0.000,\"daysSinceRipe\":0.000,\"stage\":\"Sown\",\"shareLeft\":1.000,"},
			 Case{{.degreeDays = 100.0}, "\"degreeDays\":100.000,\"daysSinceRipe\":0.000,\"stage\":\"Young\",\"shareLeft\":1.000,"},
			 Case{{.degreeDays = 200.0}, "\"degreeDays\":200.000,\"daysSinceRipe\":0.000,\"stage\":\"Young\",\"shareLeft\":1.000,"},
			 Case{{.degreeDays = 210.0}, "\"degreeDays\":210.000,\"daysSinceRipe\":0.000,\"stage\":\"Ripe\",\"shareLeft\":1.000,"},
			 Case{{.degreeDays = 210.0, .daysSinceRipe = 30.0},
				  "\"degreeDays\":210.000,\"daysSinceRipe\":30.000,\"stage\":\"PastRipe\",\"shareLeft\":0.000,"},
		 }) {
		crops.setGrowth(id, each.growth);
		const std::string json = world_sim::fieldsJson(store, strips, crops, worked);
		EXPECT_TRUE(contains(
			json, std::string("\"plantings\":[{\"id\":1,\"crop\":\"Test_Grower\",\"daySown\":1,") + each.json + "\"area\":4.000}]"
		)) << json;
	}
	assets::AssetRegistry::Get().clearDefinitions();
}

TEST_F(ConstructionStateJsonTest, NoOpeningsIsAnEmptyList) {
	const construction::ConstructionWorld world;
	EXPECT_EQ(world_sim::openingsJson(world, kNoBlueprint), "[]");
}
