#include "SelectionAdapter.h"

#include "ColonistAdapter.h"

#include <assets/MoodConfig.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Task.h>

#include <gtest/gtest.h>

#include <filesystem>

namespace world_sim {

	namespace {
		std::filesystem::path shippedMoodConfig() {
			// <root>/apps/world-sim/scenes/game/ui/adapters/SelectionAdapter.test.cpp -> <root>/assets/world/creatures/Human/mood.xml
			std::filesystem::path root = std::filesystem::path(__FILE__);
			for (int level = 0; level < 7; ++level) {
				root = root.parent_path();
			}
			return root / "assets" / "world" / "creatures" / "Human" / "mood.xml";
		}
	} // namespace

	class SelectionAdapterTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(shippedMoodConfig().parent_path(), shippedMoodConfig().filename()));
		}
		void TearDown() override { assets::MoodConfig::Get().clear(); }

		ecs::World world;
	};

	TEST_F(SelectionAdapterTest, ColonistMoodLabelIsTheConfiguredBand) {
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
		world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 40.0F});

		PanelContent content = adaptColonistStatus(world, colonist);
		ASSERT_TRUE(content.colonist.has_value());
		EXPECT_FLOAT_EQ(content.colonist->moodValue, 40.0F);
		EXPECT_EQ(content.colonist->moodLabel, "Low");

		world.getComponent<ecs::Mood>(colonist)->value = 11.9F;
		content = adaptColonistStatus(world, colonist);
		EXPECT_EQ(content.colonist->moodLabel, "Collapsing");
	}

	// The hold with no option is no task, but says why he stands: the info panel reads its reason and the colonist card
	// "Waiting". With no task and no reason the panel reads "No task" and the card is left to read "Idle".
	TEST_F(SelectionAdapterTest, TheHoldWithNoOptionReadsItsReason) {
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
		world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 80.0F});
		ecs::Task& task = world.addComponent<ecs::Task>(colonist, ecs::Task{});
		task.reason = "Waiting for the area to settle";

		PanelContent content = adaptColonistStatus(world, colonist);
		ASSERT_TRUE(content.colonist.has_value());
		EXPECT_EQ(content.colonist->currentTask, "Waiting for the area to settle");
		EXPECT_EQ(adapters::getColonistActivity(world, colonist).label, "Waiting");

		task.clear();
		content = adaptColonistStatus(world, colonist);
		EXPECT_EQ(content.colonist->currentTask, "No task");
		EXPECT_EQ(adapters::getColonistActivity(world, colonist).label, "");
	}

} // namespace world_sim
