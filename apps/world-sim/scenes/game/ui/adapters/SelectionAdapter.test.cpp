#include "SelectionAdapter.h"

#include "ColonistAdapter.h"

#include "scenes/game/ui/models/EntityInfoModel.h"

#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/ThoughtTesting.test.h>
#include <ecs/World.h>
#include <ecs/components/Needs.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Task.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <filesystem>
#include <variant>
#include <vector>
#include <ecs/TestPlanetClock.test.h>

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
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		world.registerSystem<ecs::ThoughtSystem>(types.types, 1U);
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
		world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
		const std::size_t hunger = *ecs::testing::shippedNeeds().slotOf("hunger");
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

	// An episode in bursts reads its label alone before the first lands, then the bursts landed of its count beside it; an
	// episode not in bursts reads its label alone.
	TEST_F(SelectionAdapterTest, TheTaskLineCountsTheBurstsLanded) {
		// The card's text is asked of the decision, which has no library here and so names none.
		world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), 1U);
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Bob"});
		world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 20.0F});
		const assets::EntryHandle<assets::BehaviorEntry> vent{.index = 3};
		ecs::Task										 task;
		task.chain.depth = 1;
		task.chain.entryKind = ecs::ChainEntryKind::LowMood;
		task.chain.lowMood = vent;
		task.reason = "Venting to Rin";
		world.addComponent<ecs::Task>(colonist, task);
		world.addComponent<ecs::LowMoodEpisode>(colonist, ecs::LowMoodEpisode{.behavior = vent, .bursts = 6});

		EXPECT_EQ(adaptColonistStatus(world, colonist).colonist->currentTask, "Venting to Rin") << "none landed";
		world.getComponent<ecs::LowMoodEpisode>(colonist)->landed = 2;
		EXPECT_EQ(adaptColonistStatus(world, colonist).colonist->currentTask, "Venting to Rin, 2 of 6");
		world.getComponent<ecs::Task>(colonist)->chain.lowMood = assets::EntryHandle<assets::BehaviorEntry>{.index = 4};
		EXPECT_EQ(adaptColonistStatus(world, colonist).colonist->currentTask, "Venting to Rin") << "his task runs another behavior's chain";
		world.getComponent<ecs::Task>(colonist)->chain.lowMood = vent;
		world.getComponent<ecs::LowMoodEpisode>(colonist)->bursts = 0;
		EXPECT_EQ(adaptColonistStatus(world, colonist).colonist->currentTask, "Venting to Rin") << "not in bursts";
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
			topology.commitFoundation(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}, "Wood");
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

	namespace {

		std::string textOf(const PanelContent& content, const std::string& label) {
			for (const InfoSlot& slot : content.slots) {
				if (const auto* text = std::get_if<TextSlot>(&slot); text != nullptr && text->label == label) {
					return text->value;
				}
			}
			return "(none)";
		}

		bool hasSlot(const PanelContent& content, const std::string& label) {
			return std::any_of(content.slots.begin(), content.slots.end(), [&label](const InfoSlot& slot) {
				const auto* bar = std::get_if<ProgressBarSlot>(&slot);
				const auto* button = std::get_if<ActionButtonSlot>(&slot);
				return (bar != nullptr && bar->label == label) || (button != nullptr && button->label == label);
			});
		}

	} // namespace

	// A floor removal's panel: the area, the foundation, what it waits on while walls and openings stand over the part, then
	// "Removing floor" with its work bar; what comes back, the part's share of the floor's salvage; and Cancel until the
	// floor's teardown begins. The foundation's own panel reads the removal the way it reads an extension, with no Modify.
	TEST_F(SelectionAdapterTest, TheRemovalPanelReadsItsStateWhatComesBackAndCancelUntilTheFloorIsBeingTakenUp) {
		construction::ConstructionWorld topology;
		const auto						floor =
			topology.commitFoundation(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}, "Wood");
		ASSERT_TRUE(floor.ok());
		ASSERT_TRUE(topology.setState(floor.id, construction::FoundationState::Built));
		const ecs::EntityID floorEntity = world.createEntity();
		world.addComponent<ecs::StructureBlueprint>(
			floorEntity,
			ecs::StructureBlueprint{
				.phase = ecs::StructureBlueprint::BuildPhase::Complete, .required = {{"Wood", 40}}, .delivered = {{"Wood", 40}}
			}
		);
		topology.setEntity(floor.id, floorEntity);
		const auto inPart = topology.commitSegment({5000, 1000}, {7000, 1000}, "Wood", "Standard", floor.id, topology.version());
		const auto across = topology.commitSegment({5000, 3000}, {7000, 3000}, "Wood", "Standard", floor.id, topology.version());
		ASSERT_TRUE(inPart.ok() && across.ok());
		ASSERT_NE(topology.addOpening(across.id, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
		const auto removal = topology.commitRemoval(
			floor.id, geometry::Ring{{4000, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}},
			geometry::Ring{{0, 0}, {4000, 0}, {4000, 4000}, {8000, 4000}, {8000, 8000}, {0, 8000}}
		);
		ASSERT_TRUE(removal.ok());
		const ecs::EntityID orderEntity = world.createEntity();
		world.addComponent<ecs::StructureBlueprint>(
			orderEntity, ecs::StructureBlueprint{
							 .phase = ecs::StructureBlueprint::BuildPhase::Complete,
							 .demolishing = true,
							 .required = {{"Wood", 10}},
							 .delivered = {{"Wood", 10}},
							 .workTotal = 20.0F,
							 .workDone = 20.0F
						 }
		);
		ASSERT_TRUE(topology.setRemovalEntity(removal.id, orderEntity));
		const FloorRemovalSelection selection{removal.id};
		const auto					cancel = [] {};

		PanelContent panel = adaptFloorRemoval(world, topology, selection, cancel);
		EXPECT_EQ(panel.title, "Wood Floor Removal");
		EXPECT_EQ(textOf(panel, "Area"), "16.0 m\xC2\xB2");
		EXPECT_EQ(textOf(panel, "From"), "Foundation #" + std::to_string(floor.id));
		EXPECT_EQ(textOf(panel, "State"), "Waiting on walls (2 walls, 1 door left)");
		EXPECT_FALSE(hasSlot(panel, "Work")) << "no work bar while it waits";
		EXPECT_EQ(textOf(panel, "Returns"), "5 Wood") << "half the 40 is 20, half the 30 left is 15";
		EXPECT_TRUE(hasSlot(panel, "Cancel"));
		EXPECT_FALSE(hasSlot(adaptFloorRemoval(world, topology, selection), "Cancel")) << "no callback, no button";

		const FoundationActions actions{.onModify = [] {}};
		PanelContent			floorPanel = adaptFoundation(world, topology, {floor.id}, actions);
		EXPECT_EQ(textOf(floorPanel, "Removal"), "16.0 m\xC2\xB2 (waiting on walls)");
		EXPECT_FALSE(offersModify(floorPanel));

		ASSERT_TRUE(topology.removeSegment(across.id));
		panel = adaptFloorRemoval(world, topology, selection, cancel);
		EXPECT_EQ(textOf(panel, "State"), "Waiting on walls (1 wall left)");
		ASSERT_TRUE(topology.removeSegment(inPart.id));
		panel = adaptFloorRemoval(world, topology, selection, cancel);
		EXPECT_EQ(textOf(panel, "State"), "Removing floor");
		EXPECT_TRUE(hasSlot(panel, "Work"));
		EXPECT_TRUE(hasSlot(panel, "Cancel")) << "until the floor's teardown begins";
		EXPECT_EQ(textOf(adaptFoundation(world, topology, {floor.id}, actions), "Removal"), "16.0 m\xC2\xB2 (removing floor)");

		world.getComponent<ecs::StructureBlueprint>(orderEntity)->teardownBegun = true;
		world.getComponent<ecs::StructureBlueprint>(orderEntity)->workDone = 5.0F;
		panel = adaptFloorRemoval(world, topology, selection, cancel);
		EXPECT_FALSE(hasSlot(panel, "Cancel")) << "the floor is being taken up: it finishes";
		EXPECT_EQ(textOf(panel, "State"), "Removing floor");
	}

	// The model shows the removal's panel for its selection and hides it once the removal is gone.
	TEST_F(SelectionAdapterTest, TheModelShowsARemovalAndHidesItOnceItIsGone) {
		construction::ConstructionWorld topology;
		const auto						floor =
			topology.commitFoundation(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}, "Wood");
		ASSERT_TRUE(floor.ok());
		ASSERT_TRUE(topology.setState(floor.id, construction::FoundationState::Built));
		const auto removal = topology.commitRemoval(
			floor.id, geometry::Ring{{4000, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}},
			geometry::Ring{{0, 0}, {4000, 0}, {4000, 4000}, {8000, 4000}, {8000, 8000}, {0, 8000}}
		);
		ASSERT_TRUE(removal.ok());
		EntityInfoModel model;
		bool			cancelled = false;
		const EntityInfoModel::Callbacks callbacks{.onCancelRemoval = [&cancelled] { cancelled = true; }};
		const Selection					 selection = FloorRemovalSelection{removal.id};
		EXPECT_EQ(
			model.refresh(selection, world, assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), callbacks, &topology),
			EntityInfoModel::UpdateType::Show
		);
		EXPECT_EQ(model.content().title, "Wood Floor Removal");
		ASSERT_TRUE(topology.removeRemoval(removal.id));
		EXPECT_EQ(
			model.refresh(selection, world, assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), callbacks, &topology),
			EntityInfoModel::UpdateType::Hide
		);
		EXPECT_FALSE(cancelled);
	}

} // namespace world_sim
