#include "scenes/game/dev/TestBase.h"
#include "scenes/game/dev/DevCoordinate.h"
#include <construction/ConstructionPoints.test.h>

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
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace {

	// A construction world with the wiring the game gives it, so a foundation completed here is Built there.
	struct BaseScene {
		BaseScene() {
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

		world_sim::TestBaseResult build(int buildings) {
			return world_sim::buildTestBase(*drawing, seen.world, ecs::test::fromLanding(0.0, 0.0), buildings, [](const world_sim::TestBaseBuilding&) {
				return std::string();
			});
		}

		world_sim::testing::SeenWorld			  seen;
		std::unique_ptr<world_sim::DrawingSystem> drawing;
	};

	class TestBaseTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			if (construction::tooCloseToPole(ecs::test::kLanding)) {
				GTEST_SKIP() << "nobody builds this near a pole";
			}
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		}
		void TearDown() override {
			ecs::GoalTaskRegistry::Get().clear();
			assets::ConstructionRegistry::Get().clear();
		}

		const world_sim::DevLanding landing{ecs::test::kLanding};
	};

	// The ids of `"<name>":[...]` in the answer.
	std::vector<std::uint64_t> idsIn(const std::string& json, const std::string& name) {
		std::vector<std::uint64_t> ids;
		const std::string		   key = "\"" + name + "\":[";
		const std::size_t		   open = json.find(key);
		if (open == std::string::npos) {
			return ids;
		}
		const std::size_t close = json.find(']', open);
		std::size_t		  at = open + key.size();
		while (at < close) {
			std::size_t used = 0;
			ids.push_back(std::stoull(json.substr(at), &used));
			at += used + 1;
		}
		return ids;
	}

	bool sameFootprint(const world_sim::TestBaseBuilding& first, const world_sim::TestBaseBuilding& second) {
		return first.footprint.size() == second.footprint.size() &&
			   std::equal(first.footprint.begin(), first.footprint.end(), second.footprint.begin(), [](cedar::Vec2 a, cedar::Vec2 b) {
				   return a.x == b.x && a.y == b.y;
			   });
	}

} // namespace

TEST_F(TestBaseTest, TheAnswerListsTheFoundationsWallsAndDoorsTheWorldHolds) {
	BaseScene			scene;
	const auto			result = scene.build(6);
	const std::string	json = world_sim::testBaseJson(result, 0);
	ASSERT_TRUE(world_sim::testBaseFailure(result).empty()) << world_sim::testBaseFailure(result);

	const construction::ConstructionWorld& built = scene.drawing->world();
	std::vector<std::uint64_t>			   foundations;
	std::vector<std::uint64_t>			   walls;
	std::vector<std::uint64_t>			   doors;
	for (const construction::Foundation& foundation : built.foundations()) {
		EXPECT_EQ(foundation.state, construction::FoundationState::Built);
		foundations.push_back(foundation.id);
	}
	for (const construction::WallSegment& segment : built.segments()) {
		EXPECT_EQ(segment.state, construction::FoundationState::Built);
		walls.push_back(segment.id);
	}
	for (const construction::Opening& opening : built.openings()) {
		EXPECT_EQ(opening.type, "Door");
		EXPECT_EQ(opening.state, construction::FoundationState::Built);
		doors.push_back(opening.id);
	}
	EXPECT_EQ(idsIn(json, "foundations"), foundations);
	EXPECT_EQ(idsIn(json, "walls"), walls);
	EXPECT_EQ(idsIn(json, "doors"), doors);
	EXPECT_EQ(walls.size(), 24U);
	EXPECT_EQ(construction::detectRooms(built).size(), 6U);
}

TEST_F(TestBaseTest, EachDoorIsInTheMiddleOfItsBuildingsSouthWall) {
	BaseScene		  scene;
	const auto		  result = scene.build(5);
	const auto&		  built = scene.drawing->world();
	ASSERT_EQ(built.openings().size(), result.buildings.size());
	for (std::size_t i = 0; i < result.buildings.size(); ++i) {
		const construction::Opening&	 door = built.openings()[i];
		const construction::WallSegment* wall = built.getSegment(door.segment);
		ASSERT_NE(wall, nullptr);
		const geometry::Vec2i64 start = construction::test::millimeters(built.getVertex(wall->v0)->point);
		const geometry::Vec2i64 end = construction::test::millimeters(built.getVertex(wall->v1)->point);
		const double			t = static_cast<double>(door.t);
		const double			x = (static_cast<double>(start.x) + (static_cast<double>(end.x) - static_cast<double>(start.x)) * t) / 1000.0;
		const double			y = (static_cast<double>(start.y) + (static_cast<double>(end.y) - static_cast<double>(start.y)) * t) / 1000.0;
		EXPECT_NEAR(x, static_cast<double>(result.buildings[i].doorAt.x), 0.01) << "building " << i;
		EXPECT_NEAR(y, static_cast<double>(result.buildings[i].doorAt.y), 0.01) << "building " << i;
	}
}

TEST_F(TestBaseTest, HalfTheBuildingsAreSquareToTheScreenAndTheRestAreNot) {
	BaseScene  scene;
	const auto result = scene.build(8);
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

TEST_F(TestBaseTest, ARefusedCellFailsTheWholeCallNamesTheCellAndBuildsNothing) {
	BaseScene  scene;
	const auto result = world_sim::buildTestBase(*scene.drawing, scene.seen.world, ecs::test::fromLanding(0.0, 0.0), 6, [](const world_sim::TestBaseBuilding& building) {
		return building.rank == 2 || building.rank == 4 ? std::string("in the river") : std::string();
	});
	ASSERT_EQ(result.refused.size(), 2U);
	EXPECT_EQ(result.refused[0].rank, 2);
	EXPECT_EQ(result.refused[1].rank, 4);
	const std::string failure = world_sim::testBaseFailure(result);
	EXPECT_NE(failure.find("rank 2"), std::string::npos) << failure;
	EXPECT_NE(failure.find("rank 4"), std::string::npos) << failure;
	EXPECT_NE(failure.find("in the river"), std::string::npos) << failure;
	EXPECT_TRUE(scene.drawing->world().foundations().empty());
	EXPECT_TRUE(scene.drawing->world().segments().empty());
	EXPECT_TRUE(scene.drawing->world().openings().empty());

	BaseScene occupied;
	const world_sim::TestBaseBuilding standing = world_sim::testBaseBuilding(world_sim::testBaseCells({0.0F, 0.0F}, 6)[3], 3);
	ASSERT_TRUE(construction::test::commitFoundation(occupied.drawing->world(), construction::test::pointsAtMeters(standing.footprint), "Wood").ok());
	const auto over = occupied.build(6);
	const std::string overFailure = world_sim::testBaseFailure(over);
	EXPECT_NE(overFailure.find("rank 3"), std::string::npos) << overFailure;
	EXPECT_TRUE(over.buildings.empty());
	EXPECT_EQ(occupied.drawing->world().foundations().size(), 1U);
	EXPECT_TRUE(occupied.drawing->world().segments().empty());
}

TEST_F(TestBaseTest, TheSameCallOnTwoFreshWorldsAnswersTheSameAndBuildingsDoNotDependOnTheCount) {
	BaseScene  first;
	BaseScene  second;
	BaseScene  smaller;
	const auto big = first.build(6);
	const auto again = second.build(6);
	const auto few = smaller.build(3);
	EXPECT_EQ(world_sim::testBaseJson(big, 0), world_sim::testBaseJson(again, 0));
	ASSERT_EQ(few.buildings.size(), 3U);
	for (std::size_t i = 0; i < few.buildings.size(); ++i) {
		EXPECT_TRUE(sameFootprint(big.buildings[i], few.buildings[i])) << "building " << i;
		EXPECT_EQ(big.buildings[i].turnDegrees, few.buildings[i].turnDegrees);
	}
}
