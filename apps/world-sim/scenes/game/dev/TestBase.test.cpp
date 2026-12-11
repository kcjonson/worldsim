#include "scenes/game/dev/TestBase.h"

#include "scenes/game/world/PlayerVisibilityFixture.test.h"
#include "scenes/game/world/construction/DrawingSystem.h"

#include <assets/ConstructionRegistry.h>
#include <construction/RoomDetection.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/components/Structure.h>
#include <ecs/systems/ConstructionSystem.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>

namespace {

	class TestBaseTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			seen.world.registerSystem<ecs::ConstructionSystem>();
			drawing = std::make_unique<world_sim::DrawingSystem>(
				world_sim::DrawingSystem::Args{.world = &seen.world, .camera = &seen.camera, .navigation = nullptr}
			);
			auto& constructionSystem = seen.world.getSystem<ecs::ConstructionSystem>();
			constructionSystem.setConstructionWorld(&drawing->world());
			constructionSystem.setStructureCompletedCallback([this](ecs::EntityID entity) {
				const auto* structure = seen.world.getComponent<ecs::Structure>(entity);
				if (structure != nullptr && structure->kind == ecs::StructureKind::Foundation) {
					drawing->world().setState(structure->graphId, construction::FoundationState::Built);
				}
			});
		}
		void TearDown() override {
			ecs::GoalTaskRegistry::Get().clear();
			assets::ConstructionRegistry::Get().clear();
		}

		static bool anywhere(const world_sim::TestBaseBuilding&) { return true; }

		world_sim::testing::SeenWorld			  seen;
		std::unique_ptr<world_sim::DrawingSystem> drawing;
	};

} // namespace

TEST_F(TestBaseTest, BuildsClosedBuiltRoomsWithADoorEachAndListsEveryWall) {
	const world_sim::TestBaseResult result = world_sim::buildTestBase(*drawing, seen.world, {0.0F, 0.0F}, 6, anywhere);
	ASSERT_EQ(result.buildings.size(), 6U);
	EXPECT_EQ(result.foundations.size(), 6U);
	EXPECT_EQ(result.walls.size(), 24U);
	EXPECT_EQ(result.doors.size(), 6U);

	const construction::ConstructionWorld& built = drawing->world();
	std::set<construction::SegmentId>	   inWorld;
	for (const construction::WallSegment& segment : built.segments()) {
		EXPECT_EQ(segment.state, construction::FoundationState::Built);
		inWorld.insert(segment.id);
	}
	EXPECT_EQ(inWorld, std::set<construction::SegmentId>(result.walls.begin(), result.walls.end())) << "the answer lists the world's walls";
	for (const construction::Foundation& foundation : built.foundations()) {
		EXPECT_EQ(foundation.state, construction::FoundationState::Built);
	}
	ASSERT_EQ(built.openings().size(), 6U);
	for (const construction::Opening& opening : built.openings()) {
		EXPECT_EQ(opening.type, "Door");
		EXPECT_EQ(opening.state, construction::FoundationState::Built);
	}
	EXPECT_EQ(construction::detectRooms(built).size(), 6U);
}

TEST_F(TestBaseTest, HalfTheBuildingsAreSquareToTheScreenAndTheRestAreNot) {
	const world_sim::TestBaseResult result = world_sim::buildTestBase(*drawing, seen.world, {0.0F, 0.0F}, 8, anywhere);
	ASSERT_EQ(result.buildings.size(), 8U);
	const auto square = std::count_if(result.buildings.begin(), result.buildings.end(), [](const world_sim::TestBaseBuilding& building) {
		return building.turnDegrees == 0.0F;
	});
	EXPECT_EQ(square, 4);
	for (const world_sim::TestBaseBuilding& building : result.buildings) {
		if (building.turnDegrees != 0.0F) {
			EXPECT_NE(std::fmod(building.turnDegrees, 45.0F), 0.0F);
		}
	}
}

TEST_F(TestBaseTest, ACellTheGroundRefusesIsSkippedAndAnotherTakesItsPlace) {
	int asked = 0;
	const world_sim::TestBaseResult result = world_sim::buildTestBase(*drawing, seen.world, {0.0F, 0.0F}, 4, [&asked](const world_sim::TestBaseBuilding&) {
		return ++asked % 2 == 0;
	});
	EXPECT_EQ(result.buildings.size(), 4U);
	EXPECT_EQ(result.cellsSkipped, 4);
	EXPECT_EQ(result.walls.size(), 16U);
}

TEST_F(TestBaseTest, GroundThatTakesNothingBuildsNothing) {
	const world_sim::TestBaseResult result = world_sim::buildTestBase(*drawing, seen.world, {0.0F, 0.0F}, 3, [](const world_sim::TestBaseBuilding&) {
		return false;
	});
	EXPECT_TRUE(result.buildings.empty());
	EXPECT_TRUE(drawing->world().segments().empty());
	EXPECT_EQ(result.cellsSkipped, 12);
}

TEST_F(TestBaseTest, TheAnswerNamesTheCountsAndTheIds) {
	const world_sim::TestBaseResult result = world_sim::buildTestBase(*drawing, seen.world, {0.0F, 0.0F}, 2, anywhere);
	const std::string				json = world_sim::testBaseJson(result, 1);
	EXPECT_NE(json.find(",\"buildings\":2,\"cellsSkipped\":0,\"colonists\":1,"), std::string::npos) << json;
	EXPECT_NE(json.find("\"walls\":[" + std::to_string(result.walls.front())), std::string::npos) << json;
	EXPECT_NE(json.find("\"turnDegrees\":[0.000,"), std::string::npos) << json;
}
