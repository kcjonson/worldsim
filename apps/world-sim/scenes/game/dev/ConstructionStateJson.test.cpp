#include "scenes/game/dev/ConstructionStateJson.h"
#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DoorCommand.h"
#include "scenes/game/dev/JsonZero.test.h"
#include <construction/ConstructionPoints.test.h>
#include <construction/CourtyardFloor.test.h>
#include <ecs/World.h>
#include <ecs/systems/DoorSystem.h>

#include <assets/ConstructionRegistry.h>
#include <core/Vec2i64.h>
#include <ecs/LandingPoints.test.h>
#include <fields/FieldTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <string>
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
	const ecs::StripSystem strips;
	EXPECT_EQ(world_sim::fieldsJson(store, strips), "[]");
	ASSERT_EQ(store.add(construction::test::landingFrame(), {{0, 0}, {4000, 0}, {4000, 3000}, {0, 3000}}, 30'500).refusal, "");
	ASSERT_EQ(store.rename(1, "The \"big\" one"), "");
	EXPECT_EQ(
		world_sim::fieldsJson(store, strips),
		"[{\"id\":1,\"name\":\"The \\\"big\\\" one\",\"entity\":0,\"rowDegrees\":30.500,\"crop\":\"\",\"openStrips\":0,\"corners\":" +
			world_sim::cornersJson(store.get(1)->outline) + "}]"
	);
}

TEST_F(ConstructionStateJsonTest, NoOpeningsIsAnEmptyList) {
	const construction::ConstructionWorld world;
	EXPECT_EQ(world_sim::openingsJson(world, kNoBlueprint), "[]");
}
