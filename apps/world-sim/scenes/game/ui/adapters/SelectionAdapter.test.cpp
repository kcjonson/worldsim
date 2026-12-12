#include "SelectionAdapter.h"

#include "ColonistAdapter.h"

#include <assets/MoodConfig.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/ThoughtTesting.test.h>
#include <ecs/World.h>
#include <ecs/components/Needs.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Mood.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Task.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <filesystem>
#include <variant>
#include <vector>

namespace world_sim {

	namespace {
		std::filesystem::path shippedMoodConfig() {
			return test_support::repoRoot() / "assets" / "world" / "creatures" / "Human" / "mood.xml";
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

	// The header names the mood cause for a low state only: below Content it reads the need or thought, at Content none.
	TEST_F(SelectionAdapterTest, TheMoodCauseIsNamedOnlyBelowContent) {
		ecs::testing::TestThoughtTypes types(R"(<thought id="bottled_up" label="Bottled up" importance="normal" stacks="true"><feeling is="resigned" mood="-2" hours="24"/></thought>)");
		ASSERT_TRUE(types.errors.empty()) << ::testing::PrintToString(types.errors);
		world.registerSystem<ecs::TimeSystem>();
		world.registerSystem<ecs::ThoughtSystem>(types.types, 1U);
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
		world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
		const std::size_t hunger = *ecs::testing::shippedNeeds().slotOf(ecs::NeedType::Hunger);
		world.addComponent<ecs::Mood>(
			colonist, ecs::Mood{.value = 40.0F, .cause = {.kind = ecs::MoodCauseKind::Need, .needSlot = static_cast<uint8_t>(hunger)}}
		);

		PanelContent content = adaptColonistStatus(world, colonist);
		ASSERT_TRUE(content.colonist.has_value());
		EXPECT_EQ(content.colonist->moodCause, "Hunger") << "Low names its cause";
		world.getComponent<ecs::Mood>(colonist)->value = 80.0F;
		content = adaptColonistStatus(world, colonist);
		EXPECT_EQ(content.colonist->moodCause, "") << "a content colonist's small worry is no cause";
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

	namespace {

		bool offersModify(const PanelContent& content) {
			return std::any_of(content.slots.begin(), content.slots.end(), [](const InfoSlot& slot) {
				const auto* button = std::get_if<ActionButtonSlot>(&slot);
				return button != nullptr && button->label == "Modify";
			});
		}

	} // namespace

	// Modify is on a blueprint and a built foundation, and left out while it is being demolished and on
	// a pending extension's own panel.
	TEST_F(SelectionAdapterTest, TheFoundationPanelOffersModifyButNotWhileDemolishingOrOnAnExtension) {
		construction::ConstructionWorld topology;
		const auto						foundation =
			topology.commitFoundation(std::vector<Foundation::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}, "Wood");
		ASSERT_TRUE(foundation.ok());
		const ecs::EntityID entity = world.createEntity();
		world.addComponent<ecs::StructureBlueprint>(entity, ecs::StructureBlueprint{});
		topology.setEntity(foundation.id, entity);
		const FoundationActions actions{.onModify = [] {}};

		EXPECT_TRUE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions))) << "a blueprint";
		world.getComponent<ecs::StructureBlueprint>(entity)->demolishing = true;
		EXPECT_FALSE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions))) << "a blueprint being demolished";
		world.getComponent<ecs::StructureBlueprint>(entity)->demolishing = false;

		topology.setState(foundation.id, construction::FoundationState::Built);
		EXPECT_TRUE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions))) << "built";
		const auto extension =
			topology.commitExtension(foundation.id, geometry::Ring{{8000, 2000}, {12000, 2000}, {12000, 6000}, {8000, 6000}});
		ASSERT_TRUE(extension.ok());
		EXPECT_TRUE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions)))
			<< "built, an extension pending: the tool says so";
		EXPECT_FALSE(offersModify(adaptFoundation(world, topology, {extension.id}, actions))) << "the extension's own panel";
		world.getComponent<ecs::StructureBlueprint>(entity)->demolishing = true;
		EXPECT_FALSE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions))) << "built, being demolished";
	}

} // namespace world_sim
