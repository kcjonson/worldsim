// A hole in the ground, from the player placing it to its being dug or given up, in a whole game.

#include "ForestGame.test.h"
#include "HeadlessGame.h"

#include "scenes/game/world/recording/OrderRecorder.h"
#include "scenes/game/world/recording/RecordedGame.h"
#include "scenes/game/world/selection/LiveSelection.h"

#include <assets/AssetRegistry.h>
#include <assets/TurnQuanta.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/MarkRegistry.h>
#include <ecs/PlaceKey.h>
#include <ecs/TakeApart.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

	using namespace world_sim;

	constexpr const char*	kHole = "HoleInTheGround";
	constexpr const char*	kSite = "HoleInTheGroundSite";
	constexpr const char*	kShovel = "ShovelPrimitive";
	constexpr std::uint32_t kTurn = 5;

	ecs::EntityID only(ecs::World& entities, std::string_view defName) {
		ecs::EntityID found = ecs::kInvalidEntity;
		entities.visitEach<ecs::Appearance>([&](ecs::EntityID entity, const ecs::Appearance& appearance) {
			if (appearance.defName == defName) {
				EXPECT_EQ(found, ecs::kInvalidEntity) << "two of " << defName;
				found = entity;
			}
			return true;
		});
		return found;
	}

	/// Places a hole as the player does, on the first ground near the crew that takes one; the site it puts down.
	ecs::EntityID placeHole(HeadlessGame& game) {
		for (int index = 0; index < 200; ++index) {
			const world::WorldPoint at =
				game.home() + glm::vec2(static_cast<float>(index % 15) * 2.0F - 14.0F, static_cast<float>(index / 15) * 2.0F + 4.0F);
			if (!game.items().refusalAt(kHole, at, kTurn, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev)) {
				return game.items().place(kHole, at, kTurn);
			}
		}
		return ecs::kInvalidEntity;
	}

	class HoleInTheGroundTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ASSERT_EQ(data.errors(), std::vector<std::string>{});
			game.step();
			entities.visitEach<ecs::Colonist>([this](ecs::EntityID entity, const ecs::Colonist&) {
				ann = entity;
				return false;
			});
			ASSERT_NE(ann, ecs::kInvalidEntity);
		}

		void setSpeed(ecs::GameSpeed speed) { entities.getSystem<ecs::TimeSystem>().setSpeed(speed); }
		void giveShovel() { ASSERT_EQ(ecs::addItem(entities, *entities.getComponent<ecs::Inventory>(ann), kShovel, 1), 1U); }

		[[nodiscard]] world::WorldPoint pointOf(ecs::EntityID thing) { return entities.getComponent<ecs::Location>(thing)->point; }
		[[nodiscard]] static ecs::PlaceKey siteKey(world::WorldPoint at) {
			return ecs::placeKey(at, assets::AssetRegistry::Get().getDefNameId(kSite));
		}
		[[nodiscard]] ecs::MarkRegistry& marks() { return entities.getSystem<ecs::MarkSystem>().registry(); }
		[[nodiscard]] float workOn(const ecs::PlaceKey& site) { return entities.getSystem<ecs::ActionSystem>().cutWork().doneOn(site); }

		template <typename Done> bool runUntil(Done done, int steps) {
			for (int step = 0; step < steps; ++step) {
				game.step();
				if (done()) {
					return true;
				}
			}
			return false;
		}

		static constexpr int kLongEnoughToDig = 12'000;

		GameData	  data;
		HeadlessGame  game{world_sim::testing::forestGame(data)};
		ecs::World&	  entities = game.entities();
		ecs::EntityID ann = ecs::kInvalidEntity;
	};

	TEST_F(HoleInTheGroundTest, ItsSiteIsDugIntoItWhereItWasPlaced) {
		const ecs::EntityID site = placeHole(game);
		ASSERT_NE(site, ecs::kInvalidEntity);
		EXPECT_EQ(only(entities, kSite), site);
		EXPECT_EQ(only(entities, kHole), ecs::kInvalidEntity);
		const world::WorldPoint at = pointOf(site);
		const float				turn = entities.getComponent<ecs::Rotation>(site)->radians;
		EXPECT_EQ(turn, assets::turnRadiansFromQuanta(kTurn));
		ASSERT_TRUE(marks().marked(siteKey(at)));
		game.step();
		ASSERT_TRUE(marks().marked(siteKey(at)));
		EXPECT_EQ(marks().find(siteKey(at))->wait, ecs::MarkWait::NeedsTool);
		EXPECT_FALSE(ecs::canBeTakenApart(entities, site)) << "its order is cancelled";
		EXPECT_FALSE(movableItem(entities, furnitureSelection(entities, site)).has_value());

		giveShovel();
		setSpeed(ecs::GameSpeed::VeryFast);
		ASSERT_TRUE(runUntil([&] { return !entities.isAlive(site); }, kLongEnoughToDig)) << "never dug";
		const ecs::EntityID hole = only(entities, kHole);
		ASSERT_NE(hole, ecs::kInvalidEntity);
		EXPECT_EQ(pointOf(hole), at);
		EXPECT_EQ(entities.getComponent<ecs::Rotation>(hole)->radians, turn);
		EXPECT_EQ(only(entities, kSite), ecs::kInvalidEntity);
		EXPECT_FALSE(marks().marked(siteKey(at)));
		EXPECT_TRUE(ecs::canBeTakenApart(entities, hole));
		EXPECT_TRUE(ecs::isMadeOfNothing(kHole)) << "its panel's button reads Remove";
		EXPECT_FALSE(movableItem(entities, furnitureSelection(entities, hole)).has_value());
	}

	TEST_F(HoleInTheGroundTest, TakingItsOrderBackInAPauseRemovesTheSite) {
		setSpeed(ecs::GameSpeed::Paused);
		const ecs::EntityID site = placeHole(game);
		ASSERT_NE(site, ecs::kInvalidEntity);
		const world::WorldPoint at = pointOf(site);
		ASSERT_TRUE(marks().unmark(siteKey(at)));
		EXPECT_FALSE(entities.isAlive(site));
		EXPECT_EQ(only(entities, kSite), ecs::kInvalidEntity);

		ASSERT_FALSE(game.items().refusalAt(kHole, at, kTurn, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev).has_value()) << "its ground is held";
		const ecs::EntityID again = game.items().place(kHole, at, kTurn);
		ASSERT_NE(again, ecs::kInvalidEntity);
		game.step();
		EXPECT_EQ(only(entities, kSite), again);
		EXPECT_TRUE(marks().marked(siteKey(at)));
		EXPECT_EQ(only(entities, kHole), ecs::kInvalidEntity);
	}

	TEST_F(HoleInTheGroundTest, OneGivenUpHalfDugLeavesNothingBehind) {
		giveShovel();
		const ecs::EntityID site = placeHole(game);
		ASSERT_NE(site, ecs::kInvalidEntity);
		const world::WorldPoint at = pointOf(site);
		const ecs::PlaceKey		key = siteKey(at);
		const std::uint64_t		goal = marks().find(key)->goalId;
		const float				all = assets::AssetRegistry::Get().getDefinition(kSite)->capabilities.harvestable->durability;
		setSpeed(ecs::GameSpeed::VeryFast);
		ASSERT_TRUE(runUntil([&] { return workOn(key) > 0.5F * all; }, kLongEnoughToDig)) << "never half dug";
		ASSERT_EQ(entities.getComponent<ecs::Task>(ann)->chain.goal.goalId, goal);

		ASSERT_TRUE(marks().unmark(key));
		EXPECT_FALSE(entities.isAlive(site));
		game.step();
		EXPECT_NE(entities.getComponent<ecs::Task>(ann)->chain.goal.goalId, goal) << "Ann digs on";
		EXPECT_FALSE(runUntil([&] { return only(entities, kHole) != ecs::kInvalidEntity; }, 60));
		EXPECT_EQ(entities.getComponent<ecs::Inventory>(ann)->getQuantity(kShovel), 1U);
		EXPECT_EQ(workOn(key), 0.0F);

		ASSERT_NE(game.items().place(kHole, at, kTurn), ecs::kInvalidEntity);
		ASSERT_TRUE(runUntil([&] { return workOn(key) > 0.0F; }, kLongEnoughToDig)) << "never begun again";
		EXPECT_LT(workOn(key), 0.1F * all);
	}

	TEST(RecordedHoleTest, PlacingOneAndGivingItUpPlayAgain) {
		const GameData				   data;
		const HeadlessGame::Args	   args = world_sim::testing::forestGame(data);
		const test_support::TempFolder folder("recorded-hole");
		const auto					   file = folder.path() / "orders.txt";
		constexpr int				   kSteps = 60;

		std::vector<ecs::SimulationChecksum> played;
		{
			HeadlessGame						 game(args);
			const std::unique_ptr<OrderRecorder> recorder = OrderRecorder::begin(
				file,
				{.start = args.game.start,
				 .world = game.entities(),
				 .construction = game.plans().world(),
				 .fields = game.running().fields(),
				 .worked = game.running().workedGround(),
				 .entries = data.rules().entries}
			);
			ASSERT_NE(recorder, nullptr);
			ecs::MarkTarget given;
			for (int step = 0; step < kSteps; ++step) {
				if (step == 10 || step == 20) {
					const ecs::EntityID site = placeHole(game);
					ASSERT_NE(site, ecs::kInvalidEntity);
					given = ecs::placeKey(
						game.entities().getComponent<ecs::Location>(site)->point, assets::AssetRegistry::Get().getDefNameId(kSite)
					);
				} else if (step == 40) {
					ASSERT_TRUE(game.entities().getSystem<ecs::MarkSystem>().registry().unmark(given));
				}
				recorder->beforeUpdate();
				game.step();
				recorder->afterUpdate(1.0F / 60.0F);
				played.push_back(game.checksum());
			}
		}

		std::ifstream		written(file);
		const RecordingRead recording = readRecording(written);
		ASSERT_TRUE(recording.game.has_value()) << recording.problem;
		std::map<std::string, int> orders;
		for (const RecordedOrder& order : recording.game->orders) {
			++orders[order.line.verb];
		}
		EXPECT_EQ(orders, (std::map<std::string, int>{{"place", 2}, {"mark", 2}, {"unmark", 1}}));

		const Playthrough again =
			playThrough({.data = data, .planet = args.planet, .game = *recording.game, .workers = Workers::WaitedFor}, kSteps);
		EXPECT_EQ(again.refusals, std::vector<std::string>{});
		ASSERT_EQ(again.sums.size(), played.size());
		for (std::size_t step = 0; step < played.size(); ++step) {
			for (const ecs::ChecksumPart part : played[step].partsUnlike(again.sums[step])) {
				FAIL() << ecs::checksumPartName(part) << " first differs at step " << step + 1;
			}
		}
	}

} // namespace
