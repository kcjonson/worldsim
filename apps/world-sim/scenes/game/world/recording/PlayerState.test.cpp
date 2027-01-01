#include "scenes/game/world/recording/PlayerState.h"

#include "headless/ForestGame.test.h"
#include "headless/MadeUpWork.h"
#include "scenes/game/world/recording/OrderRecorder.h"

#include <construction/ConstructionWorld.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/StructureBlueprint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace world_sim;

	using world_sim::testing::forestGame;

	/// A plan 4 m square, on ground that takes one.
	construction::FoundationId planFloor(HeadlessGame& game) {
		EXPECT_EQ(giveWork(game, {.colonists = 1}), "");
		return game.plans().world().foundations().back().id;
	}
	construction::SegmentId planWall(HeadlessGame& game, construction::FoundationId floor, float south) {
		construction::ConstructionWorld& built = game.plans().world();
		const world::WorldPoint			 from = built.get(floor)->ring.front() + glm::vec2(0.5F, south);
		EXPECT_EQ(game.plans().devCommitWalls({from, from + glm::vec2(3.0F, 0.0F)}, "Wood", "Standard", floor, false).committed, 1);
		return built.segments().back().id;
	}
	construction::OpeningId planDoor(HeadlessGame& game, construction::SegmentId wall) {
		const construction::OpeningId door = game.plans().devCommitOpening(wall, 0.5F, "Door", "Regular", false);
		EXPECT_NE(door, construction::kInvalidOpening);
		return door;
	}

	/// A floor, a wall 3 m along it, and a door in that, all plans.
	class CanceledPlansTest : public ::testing::Test {
	  protected:
		CanceledPlansTest() {
			before.floors[1] = {.ring = {at(0.0, 0.0), at(8.0, 0.0), at(8.0, 8.0), at(0.0, 8.0)}, .material = "Wood"};
			before.walls[1] = {
				.from = at(1.0, 1.0),
				.to = at(4.0, 1.0),
				.endsMillimeters = {{1000, 1000}, {4000, 1000}},
				.origin = at(0.0, 0.0),
				.host = 1,
				.line = {{1000, 1000}, {4000, 1000}},
			};
			before.openings[1] = {.wall = 1, .along = 0.5F, .type = "Door"};
			after = before;
		}
		static world::WorldPoint at(double east, double south) {
			return world::test::origin() + glm::vec2(static_cast<float>(east), static_cast<float>(south));
		}
		/// What each line written takes, in order.
		[[nodiscard]] std::vector<std::string> written() const {
			std::vector<std::string> lines;
			for (const RecordedLine& line : ordersBetween(before, after, assets::EntryLibrary{})) {
				lines.push_back(line.verb + (line.verb == "demolish" ? " " + line.values.front().first : ""));
			}
			return lines;
		}
		using Lines = std::vector<std::string>;

		PlayerState before;
		PlayerState after;
	};

} // namespace

TEST_F(CanceledPlansTest, EachIsWrittenOnceWithWhatWentWithIt) {
	after.openings.clear();
	EXPECT_EQ(written(), Lines{"demolish opening"});
	after.walls.clear();
	EXPECT_EQ(written(), Lines{"demolish wall"});
	after.floors.clear();
	EXPECT_EQ(written(), Lines{"demolish building"});
	before.walls.clear();
	before.openings.clear();
	EXPECT_EQ(written(), Lines{"demolish foundation"});
}

// The floor is only marked, for there is work to undo on it.
TEST_F(CanceledPlansTest, ThoseOnAFloorOrderedDownGoWithIt) {
	after.openings.clear();
	after.walls.clear();
	after.floors[1].orderedDown = true;
	EXPECT_EQ(written(), Lines{"demolish building"});
}

TEST_F(CanceledPlansTest, AnExtensionGoesWithItsFloorAndIsWrittenWhenItGoesAlone) {
	before.floors[2] = {.ring = {at(8.0, 0.0), at(12.0, 0.0), at(12.0, 8.0), at(8.0, 8.0)}, .material = "Wood", .extensionOf = 1};
	after = before;
	after.floors.erase(2);
	EXPECT_EQ(written(), Lines{"demolish foundation"});
	after.floors[1].orderedDown = true;
	EXPECT_EQ(written(), Lines{"demolish building"});
}

// Its two pieces are walls the replay's own cut makes; the door stays, in one of them.
TEST_F(CanceledPlansTest, AWallCutInTwoIsNotCanceled) {
	PlayerState::Wall first = before.walls[1];
	PlayerState::Wall second = first;
	first.to = second.from = at(2.0, 1.0);
	after.walls = {{2, first}, {3, second}};
	after.openings[1].wall = 3;
	EXPECT_EQ(written(), Lines{});
}

TEST_F(CanceledPlansTest, AWallDrawnAgainWhereOneWasCanceledIsWrittenAfterIt) {
	after.openings.clear();
	after.walls = {{2, before.walls[1]}};
	EXPECT_EQ(written(), (Lines{"demolish wall", "wall"}));
}

// What was brought lands with the next update, once; canceling moves nothing anyone carries, owns, or could pick up.
TEST(CanceledPlanGameTest, WhatWasBroughtToAPlanLandsWithTheNextUpdate) {
	const GameData data;
	ASSERT_EQ(data.errors(), std::vector<std::string>{});
	HeadlessGame game(forestGame(data));
	for (int step = 0; step < 10; ++step) {
		game.step();
	}
	const construction::FoundationId floor = planFloor(game);
	const ecs::EntityID				 site = game.plans().world().get(floor)->entity;
	auto&							 blueprint = *game.entities().getComponent<ecs::StructureBlueprint>(site);
	ASSERT_EQ(blueprint.required.size(), 1U);
	blueprint.delivered = blueprint.required;
	const auto [material, brought] = blueprint.delivered.front();
	const auto lying = [&game, &material] {
		std::uint32_t quantity = 0;
		game.entities().visitEach<ecs::ResourceStack>([&](ecs::EntityID pile, const ecs::ResourceStack& stack) {
			const auto* appearance = game.entities().getComponent<ecs::Appearance>(pile);
			quantity += appearance != nullptr && appearance->defName == material ? stack.quantity : 0U;
			return true;
		});
		return quantity;
	};
	const std::uint32_t			  lay = lying();
	const ecs::SimulationChecksum sum = game.checksum();
	ASSERT_TRUE(game.plans().demolishFoundation(floor).given);
	EXPECT_EQ(game.plans().world().get(floor), nullptr);
	EXPECT_EQ(lying(), lay);
	for (const ecs::ChecksumPart part : game.checksum().partsUnlike(sum)) {
		EXPECT_TRUE(part == ecs::ChecksumPart::Construction || part == ecs::ChecksumPart::Goals) << ecs::checksumPartName(part);
	}
	game.step();
	EXPECT_FALSE(game.entities().isAlive(site));
	EXPECT_EQ(lying(), lay + brought);
	game.step();
	EXPECT_EQ(lying(), lay + brought);
}

TEST(CanceledPlanGameTest, ARecordedCancelIsPlayedAgain) {
	const GameData data;
	ASSERT_EQ(data.errors(), std::vector<std::string>{});
	const test_support::TempFolder		 folder("recorded-cancel");
	const auto							 file = folder.path() / "orders.txt";
	std::vector<ecs::SimulationChecksum> played;
	{
		const RecordedStart					 start = forestGame(data).game.start;
		HeadlessGame						 game(forestGame(data));
		const std::unique_ptr<OrderRecorder> recorder = OrderRecorder::begin(
			file,
			{.start = start,
			 .world = game.entities(),
			 .construction = game.plans().world(),
			 .fields = game.running().fields(),
			 .worked = game.running().workedGround(),
			 .entries = data.rules().entries}
		);
		ASSERT_NE(recorder, nullptr);
		DrawingSystem&			   plans = game.plans();
		construction::FoundationId floor = construction::kInvalidFoundation;
		construction::SegmentId	   wall = construction::kInvalidSegment;
		construction::OpeningId	   door = construction::kInvalidOpening;
		const std::map<int, std::function<void()>> orders{
			{10, [&] { floor = planFloor(game); }},
			{12, [&] { wall = planWall(game, floor, 0.5F); }},
			{13, [&] { door = planDoor(game, wall); }},
			{15, [&] { EXPECT_TRUE(plans.demolishOpening(door).given); }},
			{16, [&] { planDoor(game, wall); }},
			{18, [&] { EXPECT_TRUE(plans.demolishWall(wall).given); }},
			{19, [&] { planDoor(game, planWall(game, floor, 0.5F)); }},
			{20, [&] { planWall(game, floor, 2.5F); }},
			{22, [&] { EXPECT_TRUE(plans.demolishBuilding(floor).given); }}
		};
		for (int step = 0; step < 40; ++step) {
			if (const auto order = orders.find(step); order != orders.end()) {
				order->second();
			}
			recorder->beforeUpdate();
			game.step();
			recorder->afterUpdate(1.0F / 60.0F);
			played.push_back(game.checksum());
		}
		EXPECT_EQ(plans.world().get(floor), nullptr);
	}

	std::ifstream		written(file);
	const RecordingRead recording = readRecording(written);
	ASSERT_TRUE(recording.game.has_value()) << recording.problem;
	std::vector<std::string> taken;
	for (const RecordedOrder& order : recording.game->orders) {
		EXPECT_NE(order.line.verb, kUnrecordedVerb) << textOf(order);
		if (order.line.verb == "demolish") {
			taken.push_back(order.line.values.front().first);
		}
	}
	EXPECT_EQ(taken, (std::vector<std::string>{"opening", "wall", "building"}));

	HeadlessGame::Args replayed = forestGame(data);
	replayed.game = *recording.game;
	const Playthrough again = playThrough(std::move(replayed), played.size());
	EXPECT_EQ(again.refusals, std::vector<std::string>{});
	for (std::size_t step = 0; step < played.size(); ++step) {
		const auto unlike = played[step].partsUnlike(again.sums[step]);
		ASSERT_TRUE(unlike.empty()) << ecs::checksumPartName(unlike.front()) << " first differs at step " << step + 1;
	}
}
