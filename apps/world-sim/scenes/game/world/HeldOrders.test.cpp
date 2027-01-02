#include "scenes/game/world/HeldOrders.h"

#include "headless/ForestGame.test.h"
#include "headless/MadeUpWork.h"
#include "scenes/game/ui/adapters/ColonistAdapter.h"
#include "scenes/game/ui/adapters/SelectionAdapter.h"

#include <ecs/components/Action.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/HeldControl.h>
#include <ecs/components/Location.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Task.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

	using namespace world_sim;
	using OrderRefusal = ecs::AIDecisionSystem::OrderRefusal;

	// Three colonists with plants to cut, stepped until `busy` is at work with goods claimed for it. One landing serves every
	// test: each starts with the game running, nobody controlled, and nobody in an episode.
	class HeldOrdersTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() {
			data = std::make_unique<GameData>();
			ASSERT_EQ(data->errors(), std::vector<std::string>{});
			game = std::make_unique<HeadlessGame>(world_sim::testing::forestGame(*data));
			for (int step = 0; step < 10; ++step) {
				game->step();
			}
			ASSERT_EQ(giveWork(*game, {.colonists = 3}), "");
		}
		static void TearDownTestSuite() {
			game.reset();
			data.reset();
		}

		void SetUp() override {
			ASSERT_NE(game, nullptr);
			std::vector<ecs::EntityID> colonists;
			world().visitEach<ecs::Colonist>([&](ecs::EntityID entity, const ecs::Colonist&) {
				colonists.push_back(entity);
				return true;
			});
			ASSERT_EQ(colonists.size(), 3U);
			setSpeed(ecs::GameSpeed::Normal);
			for (const ecs::EntityID colonist : colonists) {
				world().removeComponent<ecs::HeldControl>(colonist);
				world().removeComponent<ecs::LowMoodEpisode>(colonist);
				if (isControlled(colonist)) {
					world().getSystem<ecs::AIDecisionSystem>().releaseControl(colonist);
				}
			}
			for (int step = 0; step < 3000 && busy == ecs::kInvalidEntity; ++step) {
				game->step();
				const auto working = std::ranges::find_if(colonists, [this](ecs::EntityID colonist) {
					return world().getComponent<ecs::Action>(colonist)->isActive() && !taskOf(colonist).claims.empty();
				});
				busy = working != colonists.end() ? *working : busy;
			}
			ASSERT_NE(busy, ecs::kInvalidEntity) << "test setup: nobody set to work";
			other = *std::ranges::find_if(colonists, [this](ecs::EntityID colonist) { return colonist != busy; });
		}

		ecs::World&		 world() { return game->entities(); }
		const ecs::Task& taskOf(ecs::EntityID colonist) { return *world().getComponent<ecs::Task>(colonist); }
		void			 setSpeed(ecs::GameSpeed speed) { world().getSystem<ecs::TimeSystem>().setSpeed(speed); }
		bool			 isControlled(ecs::EntityID colonist) { return world().hasComponent<ecs::PlayerControlled>(colonist); }
		adapters::ColonistData cardOf(ecs::EntityID colonist) {
			const std::vector<adapters::ColonistData> roster = adapters::getColonists(world());
			const auto								  card = std::ranges::find(roster, colonist, &adapters::ColonistData::id);
			EXPECT_NE(card, roster.end());
			return card != roster.end() ? *card : adapters::ColonistData{};
		}
		// On his card and on his panel, where one controlled is at no task of his own.
		bool isShownControlled(ecs::EntityID colonist) {
			const adapters::ColonistData card = cardOf(colonist);
			const ColonistPanelData		 panel = *adaptColonistStatus(world(), colonist).colonist;
			EXPECT_EQ(card.playerControlled, panel.controlled);
			EXPECT_EQ(panel.currentTask == "Controlled", panel.controlled);
			if (card.playerControlled) {
				EXPECT_EQ(card.activity, "");
				EXPECT_LT(card.activityProgress, 0.0F);
				EXPECT_LT(panel.taskProgress, 0.0F);
			}
			return card.playerControlled;
		}
		// Where he can stand with his whole body, so an order there ends at that very point.
		world::WorldPoint beside(ecs::EntityID colonist, glm::vec2 meters) {
			const world::WorldPoint at = world().getComponent<ecs::Location>(colonist)->point;
			const float				radius = world().getComponent<ecs::AgentRadius>(colonist)->radiusMeters;
			return world().getSystem<ecs::NavigationSystem>().nearestPathablePoint(at + meters, radius).value_or(at);
		}
		// Every colonist as he was: his task, claims, action, route, memory, and goods, and all the rest with them.
		void expectAsAt(const ecs::SimulationChecksum& sum) {
			for (const ecs::ChecksumPart part : game->checksum().partsUnlike(sum)) {
				ADD_FAILURE() << ecs::checksumPartName(part) << " moved";
			}
		}
		void expectWalksTo(ecs::EntityID colonist, std::optional<world::WorldPoint> place) {
			EXPECT_EQ(taskOf(colonist).state, ecs::TaskState::Moving);
			EXPECT_EQ(std::optional(taskOf(colonist).targetPosition), place);
		}

		static inline std::unique_ptr<GameData> data;
		static inline std::unique_ptr<HeadlessGame> game;
		MoveOrder								walks;
		HeldOrders								held{walks};
		ecs::EntityID							busy = ecs::kInvalidEntity;
		ecs::EntityID							other = ecs::kInvalidEntity;
	};

} // namespace

TEST_F(HeldOrdersTest, WhileTheGameRunsAnOrderIsCarriedOutAtOnce) {
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	EXPECT_TRUE(isControlled(busy));
	const auto place = held.walk(world(), busy, beside(busy, {4.0F, 0.0F}));
	EXPECT_FALSE(held.holdsWalk(busy));
	expectWalksTo(busy, place);
	held.release(world(), busy);
	EXPECT_FALSE(isControlled(busy));
}

TEST_F(HeldOrdersTest, TakingControlAndLettingGoInOnePauseCostsHimNothing) {
	setSpeed(ecs::GameSpeed::Paused);
	const ecs::SimulationChecksum sum = game->checksum();
	const adapters::ColonistData  card = cardOf(busy);
	ASSERT_NE(card.activity, "");
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	EXPECT_TRUE(isShownControlled(busy));
	EXPECT_TRUE(held.walk(world(), busy, beside(busy, {4.0F, 0.0F})).has_value());
	EXPECT_TRUE(held.holdsWalk(busy));
	expectAsAt(sum);
	held.release(world(), busy);
	EXPECT_FALSE(isShownControlled(busy));
	EXPECT_FALSE(held.holdsWalk(busy));
	EXPECT_TRUE(held.give(world()).empty());
	expectAsAt(sum);
	EXPECT_TRUE(world().getComponent<ecs::Action>(busy)->isActive());
	EXPECT_EQ(cardOf(busy).activity, card.activity);
}

// Each switch takes the new one and then lets the old one go, as the panel's button does.
TEST_F(HeldOrdersTest, SwitchingToAnotherAndBackInOnePauseChangesNothing) {
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	const auto place = held.walk(world(), busy, beside(busy, {8.0F, 0.0F}));
	game->step();
	setSpeed(ecs::GameSpeed::Paused);
	const ecs::SimulationChecksum sum = game->checksum();
	ASSERT_EQ(held.control(world(), other), OrderRefusal::None);
	held.release(world(), busy);
	EXPECT_TRUE(isShownControlled(other));
	EXPECT_FALSE(isShownControlled(busy));
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	held.release(world(), other);
	EXPECT_TRUE(isShownControlled(busy));
	EXPECT_FALSE(isShownControlled(other));
	EXPECT_TRUE(held.give(world()).empty());
	expectAsAt(sum);
	expectWalksTo(busy, place);
}

TEST_F(HeldOrdersTest, SwitchingToAnotherInAPauseLeavesHimAloneControlled) {
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	setSpeed(ecs::GameSpeed::Paused);
	ASSERT_EQ(held.control(world(), other), OrderRefusal::None);
	held.release(world(), busy);
	const auto place = held.walk(world(), other, beside(other, {4.0F, 0.0F}));
	EXPECT_TRUE(held.give(world()).empty());
	EXPECT_FALSE(isControlled(busy));
	EXPECT_TRUE(isControlled(other));
	expectWalksTo(other, place);
}

TEST_F(HeldOrdersTest, EachOfTwoPausesHoldsItsOwn) {
	setSpeed(ecs::GameSpeed::Paused);
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	setSpeed(ecs::GameSpeed::Normal);
	EXPECT_TRUE(held.give(world()).empty());
	EXPECT_TRUE(isControlled(busy));
	game->step();

	setSpeed(ecs::GameSpeed::Paused);
	held.release(world(), busy);
	EXPECT_TRUE(isControlled(busy));
	EXPECT_FALSE(isShownControlled(busy));
	setSpeed(ecs::GameSpeed::Normal);
	EXPECT_TRUE(held.give(world()).empty());
	EXPECT_FALSE(isControlled(busy));
	EXPECT_FALSE(world().hasComponent<ecs::HeldControl>(busy));
}

// Paused again before an update came: it is all one pause.
TEST_F(HeldOrdersTest, WhatIsHeldOutlastsAPauseEndedAndBegunAgainWithNoUpdate) {
	setSpeed(ecs::GameSpeed::Paused);
	const ecs::SimulationChecksum sum = game->checksum();
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	setSpeed(ecs::GameSpeed::Normal);
	setSpeed(ecs::GameSpeed::Paused);
	EXPECT_TRUE(isShownControlled(busy));
	held.release(world(), busy);
	EXPECT_TRUE(held.give(world()).empty());
	expectAsAt(sum);
}

TEST_F(HeldOrdersTest, TheLastWalkOfAPauseWins) {
	setSpeed(ecs::GameSpeed::Paused);
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	const auto first = held.walk(world(), busy, beside(busy, {4.0F, 0.0F}));
	const auto last = held.walk(world(), busy, beside(busy, {-4.0F, 0.0F}));
	ASSERT_NE(first, last);
	EXPECT_FALSE(isControlled(busy));
	EXPECT_TRUE(held.give(world()).empty());
	EXPECT_TRUE(isControlled(busy));
	EXPECT_FALSE(world().hasComponent<ecs::HeldControl>(busy));
	EXPECT_FALSE(held.holdsWalk(busy));
	expectWalksTo(busy, last);
}

TEST_F(HeldOrdersTest, LettingGoDropsAHeldWalk) {
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	setSpeed(ecs::GameSpeed::Paused);
	ASSERT_TRUE(held.walk(world(), busy, beside(busy, {4.0F, 0.0F})).has_value());
	held.release(world(), busy);
	EXPECT_FALSE(held.holdsWalk(busy));
	EXPECT_FALSE(isShownControlled(busy));
	EXPECT_TRUE(isControlled(busy));
	EXPECT_TRUE(held.give(world()).empty());
	EXPECT_FALSE(isControlled(busy));
	EXPECT_NE(taskOf(busy).state, ecs::TaskState::Moving);
}

TEST_F(HeldOrdersTest, LetGoAndTakenBackHeKeepsTheWalkHeWasOn) {
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	const auto place = held.walk(world(), busy, beside(busy, {8.0F, 0.0F}));
	game->step();
	setSpeed(ecs::GameSpeed::Paused);
	const ecs::SimulationChecksum sum = game->checksum();
	held.release(world(), busy);
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	EXPECT_TRUE(isShownControlled(busy));
	EXPECT_TRUE(held.give(world()).empty());
	expectAsAt(sum);
	expectWalksTo(busy, place);
}

TEST_F(HeldOrdersTest, AnOrderForOneWhoIsGoneIsDropped) {
	setSpeed(ecs::GameSpeed::Paused);
	const std::vector<ecs::EntityID> came = game->running().spawnColonists(std::vector<Arrival>{{.point = beside(busy, {2.0F, 0.0F}), .name = "Cy"}});
	ASSERT_EQ(came.size(), 1U);
	const ecs::EntityID gone = came.front();
	ASSERT_EQ(held.control(world(), gone), OrderRefusal::None);
	ASSERT_TRUE(held.walk(world(), gone, beside(gone, {4.0F, 0.0F})).has_value());
	ASSERT_EQ(held.control(world(), other), OrderRefusal::None);
	world().destroyEntity(gone);
	EXPECT_TRUE(held.give(world()).empty());
	EXPECT_TRUE(isControlled(other));
	EXPECT_FALSE(held.holdsWalk(gone));
}

// The pause has ended and the update that ends it has not come: the walk would be lost if it were given before the control.
TEST_F(HeldOrdersTest, AClickJustAfterThePauseComesAfterWhatIsHeld) {
	setSpeed(ecs::GameSpeed::Paused);
	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	setSpeed(ecs::GameSpeed::Normal);
	const auto place = held.walk(world(), busy, beside(busy, {4.0F, 0.0F}));
	EXPECT_TRUE(held.holdsWalk(busy));
	EXPECT_TRUE(held.give(world()).empty());
	EXPECT_TRUE(isControlled(busy));
	expectWalksTo(busy, place);
}

TEST_F(HeldOrdersTest, AnEpisodeRefusesControlWhenAskedAndWhenGiven) {
	setSpeed(ecs::GameSpeed::Paused);
	world().addComponent<ecs::LowMoodEpisode>(other, ecs::LowMoodEpisode{});
	EXPECT_EQ(held.control(world(), other), OrderRefusal::InEpisode);
	EXPECT_FALSE(isShownControlled(other));

	ASSERT_EQ(held.control(world(), busy), OrderRefusal::None);
	ASSERT_TRUE(held.walk(world(), busy, beside(busy, {4.0F, 0.0F})).has_value());
	world().addComponent<ecs::LowMoodEpisode>(busy, ecs::LowMoodEpisode{}); // as the dev tools begin one
	const ecs::SimulationChecksum sum = game->checksum();
	EXPECT_EQ(held.give(world()), std::vector{busy});
	expectAsAt(sum);
	EXPECT_FALSE(isShownControlled(busy));
	EXPECT_FALSE(held.holdsWalk(busy));
}
