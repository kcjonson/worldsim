#include "SelectionAdapter.h"
#include <construction/ConstructionPoints.test.h>

#include "ColonistAdapter.h"
#include "CraftingAdapter.h"
#include "StorageAdapter.h"

#include "scenes/game/ui/models/EntityInfoModel.h"
#include "scenes/game/world/construction/DrawingStatusHint.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/MoodConfig.h>
#include <assets/PartsAsset.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/TakeApart.h>
#include <ecs/ThoughtTesting.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Room.h>
#include <ecs/components/StorageConfiguration.h>
#include <outfits/ClothingConditions.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/StructureHealth.h>
#include <ecs/components/Task.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/StripSystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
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

		ecs::World					  world;
		adapters::StorageSummaryModel storageSummary;
		double						  nowMs = 0.0;
	};

	TEST_F(SelectionAdapterTest, ColonistMoodLabelIsTheBandHeHolds) {
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
		world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 56.0F, .band = 1});

		PanelContent content = adaptColonistStatus(world, colonist);
		ASSERT_TRUE(content.colonist.has_value());
		EXPECT_FLOAT_EQ(content.colonist->moodValue, 56.0F);
		EXPECT_EQ(content.colonist->moodLabel, "Low") << "not the number's own band, Content";

		world.getComponent<ecs::Mood>(colonist)->band = 3;
		content = adaptColonistStatus(world, colonist);
		EXPECT_EQ(content.colonist->moodLabel, "Collapsing");
	}

	// A bed's panel gives it to a colonist, shares it, and sets it communal, in its crate and out of it; a shelf's does all but
	// the last, and a table's none.
	TEST_F(SelectionAdapterTest, ABedsOrStorageContainersPanelChoosesItsOwner) {
		assets::AssetRegistry&	registry = assets::AssetRegistry::Get();
		assets::AssetDefinition definition;
		definition.defName = "Bed";
		definition.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
		registry.registerTestDefinition(definition);
		definition.defName = "Shelf";
		definition.capabilities.sleepable.reset();
		definition.capabilities.storage = assets::StorageCapability{};
		registry.registerTestDefinition(definition);
		definition.defName = "Table";
		definition.capabilities.storage.reset();
		registry.registerTestDefinition(definition);
		const ecs::EntityID ana = world.createEntity();
		world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
		ecs::joinColony(world, ana);
		const auto choiceOf = [&](const char* defName, ecs::EntityID entity, bool packaged) -> std::optional<ChoiceSlot> {
			const PanelContent panel = adaptFurniture(
				world, registry, storageSummary, nowMs,
				FurnitureSelection{.entityId = entity, .defName = defName, .point = {}, .isPackaged = packaged}, {}, {}, {},
				[this](ecs::EntityID item, ecs::EntityID owner) { ecs::setOwner(world, item, owner); },
				[this](ecs::EntityID bed) { ecs::setCommunal(world, bed); }
			);
			for (const InfoSlot& slot : panel.slots) {
				if (const auto* choice = std::get_if<ChoiceSlot>(&slot)) {
					return *choice;
				}
			}
			return std::nullopt;
		};
		const auto placed = [this](const char* defName) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{defName});
			return entity;
		};
		const ecs::EntityID bed = placed("Bed");
		for (const bool packaged : {false, true}) {
			std::optional<ChoiceSlot> owner = choiceOf("Bed", bed, packaged);
			ASSERT_TRUE(owner.has_value());
			ASSERT_EQ(owner->options.size(), 3U);
			EXPECT_EQ(owner->label, "Owner");
			EXPECT_EQ(owner->options[0].label, "Shared");
			EXPECT_EQ(owner->options[1].label, "Communal");
			EXPECT_EQ(owner->options[2].label, "Ana");
			EXPECT_EQ(owner->value, owner->options[0].value);

			owner->onChoose(owner->options[2].value);
			EXPECT_EQ(ecs::ownerOf(world, bed), ana);
			EXPECT_EQ(choiceOf("Bed", bed, packaged)->value, owner->options[2].value);
			owner->onChoose(owner->options[1].value);
			EXPECT_TRUE(ecs::isCommunal(world, bed));
			EXPECT_EQ(ecs::ownerOf(world, bed), ecs::kInvalidEntity);
			EXPECT_EQ(choiceOf("Bed", bed, packaged)->value, owner->options[1].value);
			owner->onChoose(owner->options[0].value);
			EXPECT_FALSE(ecs::isCommunal(world, bed));
		}
		const ecs::EntityID shelf = placed("Shelf");
		for (const bool packaged : {false, true}) {
			const std::optional<ChoiceSlot> owner = choiceOf("Shelf", shelf, packaged);
			ASSERT_TRUE(owner.has_value());
			ASSERT_EQ(owner->options.size(), 2U) << "no Communal";
			EXPECT_EQ(owner->options[0].label, "Shared");
			EXPECT_EQ(owner->options[1].label, "Ana");
			owner->onChoose(owner->options[1].value);
			EXPECT_EQ(ecs::ownerOf(world, shelf), ana);
			EXPECT_EQ(choiceOf("Shelf", shelf, packaged)->value, owner->options[1].value);
			owner->onChoose(owner->options[0].value);
			EXPECT_EQ(ecs::ownerOf(world, shelf), ecs::kInvalidEntity);
		}
		EXPECT_FALSE(choiceOf("Table", placed("Table"), false).has_value());
	}

	// A shirt says what it is made of, in the pack, on the belt, and lying on the ground, and whose it is when it isn't the
	// colonist's own; a shared one names nobody.
	TEST_F(SelectionAdapterTest, AUniqueItemNamesItsMaterialAndAnotherOwner) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / "garments" / "Shirt").string(), assets::AssetChecks::Authoring);
		ASSERT_NE(registry.getDefinition("Shirt"), nullptr);
		for (const char* name : {"MaterialOne", "Carcass", "Axe"}) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.label = name;
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = 1;
			if (definition.defName == "Axe") {
				definition.toolType = "Axe";
			}
			registry.registerTestDefinition(std::move(definition));
		}
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
		world.addComponent<ecs::Mood>(colonist, ecs::Mood{});
		auto& inventory = world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
		ASSERT_TRUE(inventory.addItem(ecs::makeGoods(world, "Shirt", 1, "MaterialOne")).empty());
		ASSERT_EQ(addItem(world, inventory, "Shirt", 1), 1U);
		ecs::setOwner(world, inventory.items[0].uniqueItem, colonist);
		EXPECT_EQ(adaptColonistStatus(world, colonist).colonist->backpack, (std::vector<std::string>{"Shirt, MaterialOne", "Shirt"}));
		const ecs::EntityID bob = world.createEntity();
		world.addComponent<ecs::Colonist>(bob, ecs::Colonist{"Bob"});
		ecs::setOwner(world, inventory.items[1].uniqueItem, bob);
		EXPECT_EQ(adaptColonistStatus(world, colonist).colonist->backpack, (std::vector<std::string>{"Shirt, MaterialOne", "Shirt (Bob's)"}));
		ecs::setOwner(world, inventory.items[1].uniqueItem, ecs::kInvalidEntity);
		ASSERT_TRUE(inventory.stowToBelt(inventory.takeFromSlot(0, 1)).empty());
		EXPECT_EQ(adaptColonistStatus(world, colonist).colonist->belt, (std::vector<std::string>{"Shirt, MaterialOne"}));
		EXPECT_FLOAT_EQ(adaptColonistStatus(world, colonist).colonist->carriedKg, 2.0F * registry.getItemMassKg("Shirt")) << "the belt's too";

		const ecs::EntityID pile = world.createEntity();
		ecs::layOnPile(world.addComponent<ecs::ResourceStack>(pile), ecs::liftFrom(inventory.belt[0], 1));
		const OwnerChosenCallback give = [this](ecs::EntityID item, ecs::EntityID owner) { ecs::setOwner(world, item, owner); };
		const auto				  panelOf = [&](ecs::EntityID entity, const char* defName) {
			   return adaptResourcePile(world, registry, ResourcePileSelection{.entityId = entity, .defName = defName, .point = {}}, give);
		};
		const auto choiceOf = [&](ecs::EntityID entity, const char* defName) -> std::optional<ChoiceSlot> {
			for (const InfoSlot& slot : panelOf(entity, defName).slots) {
				if (const auto* choice = std::get_if<ChoiceSlot>(&slot)) {
					return *choice;
				}
			}
			return std::nullopt;
		};
		EXPECT_EQ(panelOf(pile, "Shirt").title, "Shirt, MaterialOne") << "as in the pack; the Owner row says whose";

		// Its owner is a choice of the colony's colonists and Shared, which the player changes there.
		const auto colonistNamed = [this](const char* name) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Colonist>(entity, ecs::Colonist{name});
			return entity;
		};
		const ecs::EntityID bo = colonistNamed("Bo");
		ecs::joinColony(world, bo);
		colonistNamed("Cy"); // no member of the colony
		const auto labels = [](const ChoiceSlot& choice) {
			std::vector<std::string> names;
			for (const ChoiceSlot::Option& option : choice.options) {
				names.push_back(option.label);
			}
			return names;
		};
		std::optional<ChoiceSlot> owner = choiceOf(pile, "Shirt");
		ASSERT_TRUE(owner.has_value());
		EXPECT_EQ(owner->label, "Owner");
		EXPECT_EQ(labels(*owner), (std::vector<std::string>{"Shared", "Ada", "Bo"})) << "Ada left the colony and is still its owner";
		EXPECT_EQ(owner->value, owner->options[1].value);

		owner->onChoose(owner->options[2].value);
		EXPECT_EQ(ecs::ownerOf(world, pile), bo);
		owner = choiceOf(pile, "Shirt");
		EXPECT_EQ(labels(*owner), (std::vector<std::string>{"Shared", "Bo"}));
		owner->onChoose(owner->options[0].value);
		EXPECT_EQ(ecs::ownerOf(world, pile), ecs::kInvalidEntity);
		EXPECT_EQ(choiceOf(pile, "Shirt")->value, choiceOf(pile, "Shirt")->options[0].value);
		EXPECT_EQ(panelOf(pile, "Shirt").title, "Shirt, MaterialOne") << "it stays what it was through every owner";

		// One made of nothing is given and shared the same way.
		const ecs::EntityID plain = world.createEntity();
		ecs::layOnPile(world.addComponent<ecs::ResourceStack>(plain), inventory.takeFromSlot(0, 1));
		EXPECT_EQ(panelOf(plain, "Shirt").title, "Shirt");
		choiceOf(plain, "Shirt")->onChoose(std::to_string(static_cast<uint64_t>(bo)));
		EXPECT_EQ(ecs::ownerOf(world, plain), bo);
		choiceOf(plain, "Shirt")->onChoose("");
		EXPECT_EQ(ecs::ownerOf(world, plain), ecs::kInvalidEntity);

		const ecs::EntityID axe = world.createEntity();
		ecs::layOnPile(world.addComponent<ecs::ResourceStack>(axe), ecs::makeGoods(world, "Axe", 1));
		ASSERT_TRUE(choiceOf(axe, "Axe").has_value());
		choiceOf(axe, "Axe")->onChoose(std::to_string(static_cast<uint64_t>(bo)));
		EXPECT_EQ(ecs::ownerOf(world, axe), bo);

		const ecs::EntityID carcass = world.createEntity();
		ecs::layOnPile(world.addComponent<ecs::ResourceStack>(carcass), ecs::makeGoods(world, "Carcass", 1));
		EXPECT_FALSE(choiceOf(carcass, "Carcass").has_value()) << "only clothes and tools are anybody's";
		const outfits::ClothingConditions conditions;
		ecs::setUpColonyOutfits(world, conditions);
		const auto hasWornBy = [&](ecs::EntityID entity, const char* defName) {
			const PanelContent panel = adaptResourcePile(
				world, registry, ResourcePileSelection{.entityId = entity, .defName = defName, .point = {}}, give, [](ecs::EntityID, ecs::EntityID) {}
			);
			return std::ranges::any_of(panel.slots, [](const InfoSlot& slot) {
				const auto* choice = std::get_if<ChoiceSlot>(&slot);
				return choice != nullptr && choice->label == "Worn by";
			});
		};
		EXPECT_TRUE(hasWornBy(pile, "Shirt"));
		EXPECT_FALSE(hasWornBy(axe, "Axe"));

		// By itself, wherever it is, a thing has the panel it has on the ground, and its menus do the same.
		const auto rowsOf = [](const PanelContent& panel) {
			std::vector<std::string> rows{panel.title};
			for (const InfoSlot& slot : panel.slots) {
				if (const auto* text = std::get_if<TextSlot>(&slot)) {
					rows.push_back(text->label + " " + text->value);
				} else if (const auto* choice = std::get_if<ChoiceSlot>(&slot)) {
					rows.push_back(choice->label + " " + choice->value + " of " + std::to_string(choice->options.size()));
				}
			}
			return rows;
		};
		const WearerChosenCallback wear = [this, &registry](ecs::EntityID item, ecs::EntityID wearer) { chooseWearer(world, registry, item, wearer); };
		for (const auto& [entity, defName, menus] : {std::tuple{pile, "Shirt", 2}, std::tuple{axe, "Axe", 1}}) {
			const ecs::EntityID item = world.getComponent<ecs::ResourceStack>(entity)->uniqueItem;
			const auto			byItself = [&, thing = ItemSelection{.entityId = item}] { return adaptItem(world, registry, thing, give, wear); };
			const auto			onGround = [&, name = std::string(defName), laid = entity] {
				 return adaptResourcePile(world, registry, ResourcePileSelection{.entityId = laid, .defName = name, .point = {}}, give, wear);
			};
			EXPECT_EQ(rowsOf(byItself()), rowsOf(onGround()));
			int chosen = 0;
			for (const InfoSlot& slot : byItself().slots) {
				if (const auto* choice = std::get_if<ChoiceSlot>(&slot)) {
					choice->onChoose(std::to_string(static_cast<uint64_t>(bo)));
					++chosen;
				}
			}
			EXPECT_EQ(chosen, menus);
			EXPECT_EQ(ecs::ownerOf(world, item), bo);
			EXPECT_EQ(rowsOf(byItself()), rowsOf(onGround()));
		}
		EXPECT_EQ(ecs::colonyOutfits(world)->toldToWear(world.getComponent<ecs::ResourceStack>(pile)->uniqueItem), bo);
		registry.clearDefinitions();
	}

	// The header names the mood cause for a low state only: below Content it reads the need or thought, at Content none.
	TEST_F(SelectionAdapterTest, TheMoodCauseIsNamedOnlyBelowContent) {
		ecs::testing::TestThoughtTypes types(R"(<thought id="bottled_up" label="Bottled up" importance="normal" stacks="true"><feeling is="resigned" mood="-2" hours="24"/></thought>)");
		ASSERT_TRUE(types.errors.empty()) << ::testing::PrintToString(types.errors);
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		world.registerSystem<ecs::ThoughtSystem>(types.types);
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
		world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
		const std::size_t hunger = *ecs::testing::shippedNeeds().slotOf("hunger");
		world.addComponent<ecs::Mood>(
			colonist, ecs::Mood{.value = 40.0F, .cause = {.kind = ecs::MoodCauseKind::Need, .needSlot = static_cast<uint8_t>(hunger)}, .band = 1}
		);

		PanelContent content = adaptColonistStatus(world, colonist);
		ASSERT_TRUE(content.colonist.has_value());
		EXPECT_EQ(content.colonist->moodCause, "Hunger") << "Low names its cause";
		world.getComponent<ecs::Mood>(colonist)->value = 80.0F;
		world.getComponent<ecs::Mood>(colonist)->band = 0;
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
		world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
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
				return button != nullptr && button->role == "modify";
			});
		}

	} // namespace

	// Modify is on a blueprint and a built foundation, and left out while it is being demolished and on
	// a pending extension's own panel.
	TEST_F(SelectionAdapterTest, TheFoundationPanelOffersModifyButNotWhileDemolishingOrOnAnExtension) {
		construction::ConstructionWorld topology;
		const auto						foundation =
			construction::test::commitFoundation(topology, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}), "Wood");
		ASSERT_TRUE(foundation.ok());
		const ecs::EntityID entity = world.createEntity();
		world.addComponent<ecs::StructureBlueprint>(entity, ecs::StructureBlueprint{});
		topology.setEntity(foundation.id, entity);
		const FoundationActions actions{.onModify = [] {}};

		EXPECT_TRUE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions, {}))) << "a blueprint";
		world.getComponent<ecs::StructureBlueprint>(entity)->demolishing = true;
		EXPECT_FALSE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions, {}))) << "a blueprint being demolished";
		world.getComponent<ecs::StructureBlueprint>(entity)->demolishing = false;

		topology.setState(foundation.id, construction::FoundationState::Built);
		EXPECT_TRUE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions, {}))) << "built";
		const auto extension =
			construction::test::commitExtension(topology, foundation.id, construction::test::points(geometry::Ring{{8000, 2000}, {12000, 2000}, {12000, 6000}, {8000, 6000}}));
		ASSERT_TRUE(extension.ok());
		EXPECT_TRUE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions, {})))
			<< "built, an extension pending: the tool says so";
		EXPECT_FALSE(offersModify(adaptFoundation(world, topology, {extension.id}, actions, {}))) << "the extension's own panel";
		world.getComponent<ecs::StructureBlueprint>(entity)->demolishing = true;
		EXPECT_FALSE(offersModify(adaptFoundation(world, topology, {foundation.id}, actions, {}))) << "built, being demolished";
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
			construction::test::commitFoundation(topology, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}), "Wood");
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
		const auto inPart = topology.commitSegment(construction::test::landingFrame(), {5000, 1000}, {7000, 1000}, "Wood", "Standard", floor.id, topology.version());
		const auto across = topology.commitSegment(construction::test::landingFrame(), {5000, 3000}, {7000, 3000}, "Wood", "Standard", floor.id, topology.version());
		ASSERT_TRUE(inPart.ok() && across.ok());
		ASSERT_NE(topology.addOpening(across.id, 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
		const auto removal = construction::test::commitRemoval(
			topology, floor.id, construction::test::points(geometry::Ring{{4000, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}}),
			construction::test::points(geometry::Ring{{0, 0}, {4000, 0}, {4000, 4000}, {8000, 4000}, {8000, 8000}, {0, 8000}})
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
		PanelContent			floorPanel = adaptFoundation(world, topology, {floor.id}, actions, {});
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
		EXPECT_EQ(textOf(adaptFoundation(world, topology, {floor.id}, actions, {}), "Removal"), "16.0 m\xC2\xB2 (removing floor)");

		// A part that leaves a hole waits on the wall over the hole.
		const auto ringed = topology.commitFoundation(construction::test::landingFrame(), {{20000, 0}, {32000, 0}, {32000, 12000}, {20000, 12000}}, "Wood");
		ASSERT_TRUE(ringed.ok());
		ASSERT_TRUE(topology.setState(ringed.id, construction::FoundationState::Built));
		ASSERT_TRUE(
			topology.commitSegment(construction::test::landingFrame(), {24500, 6000}, {27500, 6000}, "Wood", "Standard", ringed.id, topology.version()).ok()
		);
		ASSERT_TRUE(topology
						.commitRemoval(
							ringed.id, construction::test::landingFrame(),
							geometry::RegionPolygon{{{24000, 4000}, {28000, 4000}, {28000, 8000}, {24000, 8000}}, {}},
							geometry::RegionPolygon{{{20000, 0}, {32000, 0}, {32000, 12000}, {20000, 12000}}, {{{24000, 4000}, {24000, 8000}, {28000, 8000}, {28000, 4000}}}}
						)
						.ok());
		EXPECT_EQ(textOf(adaptFoundation(world, topology, {ringed.id}, actions, {}), "Removal"), "16.0 m\xC2\xB2 (waiting on walls)");

		world.getComponent<ecs::StructureBlueprint>(orderEntity)->teardownBegun = true;
		world.getComponent<ecs::StructureBlueprint>(orderEntity)->workDone = 5.0F;
		panel = adaptFloorRemoval(world, topology, selection, cancel);
		EXPECT_FALSE(hasSlot(panel, "Cancel")) << "the floor is being taken up: it finishes";
		EXPECT_EQ(textOf(panel, "State"), "Removing floor");
	}

	namespace {

		// Each button as "role: label".
		std::vector<std::string> buttonsOf(const PanelContent& content) {
			std::vector<std::string> buttons;
			for (const InfoSlot& slot : content.slots) {
				if (const auto* button = std::get_if<ActionButtonSlot>(&slot); button != nullptr) {
					buttons.push_back(button->role + ": " + button->label);
				}
			}
			return buttons;
		}

	} // namespace

	// The structure panels read the shipped construction config (materials.xml) for their material fields. It has one
	// material, Wood, so no test here can tell a floor's material from its walls'.
	class StructurePanelTest : public SelectionAdapterTest {
	  protected:
		void SetUp() override {
			SelectionAdapterTest::SetUp();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			foundation = commitFoundation({{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}});
			foundationEntity = structureEntity(ecs::StructureBlueprint{}, kFoundationHitPoints);
			topology.setEntity(foundation, foundationEntity);
		}
		void TearDown() override {
			assets::ConstructionRegistry::Get().clear();
			SelectionAdapterTest::TearDown();
		}

		construction::FoundationId commitFoundation(const std::vector<cedar::Vec2>& meters) {
			const auto made = construction::test::commitFoundation(topology, construction::test::pointsAtMeters(meters), "Wood");
			EXPECT_TRUE(made.ok());
			return made.id;
		}

		ecs::EntityID structureEntity(const ecs::StructureBlueprint& blueprint, float hitPoints) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::StructureBlueprint>(entity, blueprint);
			world.addComponent<ecs::StructureHealth>(entity, ecs::StructureHealth{.hp = hitPoints, .maxHp = hitPoints});
			return entity;
		}

		void build(ecs::EntityID entity) {
			auto* blueprint = world.getComponent<ecs::StructureBlueprint>(entity);
			blueprint->phase = ecs::StructureBlueprint::BuildPhase::Complete;
			blueprint->workTotal = kWork;
			blueprint->workDone = kWork;
		}

		void startWork(ecs::EntityID entity) {
			auto* blueprint = world.getComponent<ecs::StructureBlueprint>(entity);
			blueprint->phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
			blueprint->workDone = 1.0F;
		}

		static std::vector<std::string> toolsNeeded(const PanelContent& panel) {
			for (const InfoSlot& slot : panel.slots) {
				if (const auto* list = std::get_if<TextListSlot>(&slot); list != nullptr && list->header == kMissingToolHeading) {
					return list->items;
				}
			}
			return {};
		}

		// A closed loop of walls round `corners` (mm) on `host`, built.
		std::vector<construction::SegmentId> wallLoop(const geometry::Ring& corners, construction::FoundationId host) {
			std::vector<construction::SegmentId> walls;
			for (std::size_t index = 0; index < corners.size(); ++index) {
				const auto wall = topology.commitSegment(construction::test::landingFrame(), corners[index], corners[(index + 1) % corners.size()], "Wood", "Standard", host, topology.version());
				EXPECT_TRUE(wall.ok());
				EXPECT_TRUE(topology.setSegmentState(wall.id, construction::FoundationState::Built));
				walls.push_back(wall.id);
			}
			return walls;
		}

		// The record RoomDetectionSystem would hold for the room inside `ring` (mm), with its Room component.
		ecs::RoomDetectionSystem::RoomRecord roomRecord(
			std::uint64_t						 roomId,
			const geometry::Ring&				 ring,
			std::vector<construction::SegmentId> walls,
			std::vector<geometry::Ring>			 holes = {}
		) {
			const std::string	name = "Room " + std::to_string(roomId);
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Room>(entity, ecs::Room{.roomId = roomId, .boundingSegmentIds = std::move(walls), .name = name});
			const world::Frame frame = construction::test::landingFrame();
			return {.roomId = roomId, .name = name, .frame = frame, .ring = ring, .holes = std::move(holes), .entity = entity};
		}

		static constexpr float kFoundationHitPoints = 640.0F;
		static constexpr float kWallHitPoints = 320.0F;
		static constexpr float kOpeningHitPoints = 160.0F;
		static constexpr float kWork = 40.0F;

		construction::ConstructionWorld topology;
		construction::FoundationId		foundation = construction::kInvalidFoundation;
		ecs::EntityID					foundationEntity = ecs::kInvalidEntity;
	};

	// A wall blueprint no work has gone into reads Cancel, its materials delivered or not; one with build work done, or
	// built, reads Demolish segment. A built wall reads its own hit points, its preset's insulation, and its material's
	// flammability.
	TEST_F(StructurePanelTest, TheWallPanelReadsCancelOnABlueprintAndItsMaterialOnceBuilt) {
		const auto wall = topology.commitSegment(construction::test::landingFrame(), {1000, 1000}, {5000, 1000}, "Wood", "Standard", foundation, topology.version());
		ASSERT_TRUE(wall.ok());
		const ecs::EntityID entity = structureEntity(ecs::StructureBlueprint{.workTotal = kWork}, kWallHitPoints);
		ASSERT_TRUE(topology.setSegmentEntity(wall.id, entity));

		PanelContent panel = adaptWallSegment(world, topology, {wall.id});
		EXPECT_EQ(buttonsOf(panel), std::vector<std::string>{"demolish_segment: Cancel"});
		EXPECT_EQ(textOf(panel, "Hit points"), "(none)") << "a blueprint has no hit points to read";

		auto* blueprint = world.getComponent<ecs::StructureBlueprint>(entity);
		blueprint->phase = ecs::StructureBlueprint::BuildPhase::UnderConstruction;
		blueprint->required = {{"Wood", 4}};
		blueprint->delivered = {{"Wood", 4}};
		EXPECT_EQ(buttonsOf(adaptWallSegment(world, topology, {wall.id})), std::vector<std::string>{"demolish_segment: Cancel"})
			<< "delivered materials with no work done still cancel";

		startWork(entity);
		EXPECT_EQ(buttonsOf(adaptWallSegment(world, topology, {wall.id})), std::vector<std::string>{"demolish_segment: Demolish segment"})
			<< "work done is torn down, not cancelled";

		build(entity);
		ASSERT_TRUE(topology.setSegmentState(wall.id, construction::FoundationState::Built));
		panel = adaptWallSegment(world, topology, {wall.id});
		EXPECT_EQ(buttonsOf(panel), std::vector<std::string>{"demolish_segment: Demolish segment"});
		EXPECT_EQ(textOf(panel, "Hit points"), "320/320");
		EXPECT_EQ(textOf(panel, "Insulation"), "0.4");
		EXPECT_EQ(textOf(panel, "Flammability"), "80%");
	}

	// A structure waiting for its materials names those no source is known for, and only while that is so.
	TEST_F(StructurePanelTest, ABlueprintNamesTheMaterialsNoSourceIsKnownFor) {
		auto&					goals = ecs::GoalTaskRegistry::Get();
		const std::string		wood = "Test_PanelWood";
		assets::AssetDefinition item;
		item.defName = wood;
		item.label = "Wood";
		assets::AssetRegistry::Get().registerTestDefinition(std::move(item));
		auto* blueprint = world.getComponent<ecs::StructureBlueprint>(foundationEntity);
		blueprint->phase = ecs::StructureBlueprint::BuildPhase::AwaitingMaterials;
		blueprint->required = {{wood, 4}};
		ecs::GoalTask site;
		site.destinationPosition = world::test::origin();
		site.type = ecs::GoalType::Build;
		site.owner = ecs::GoalOwner::ConstructionGoalSystem;
		site.destinationEntity = foundationEntity;
		site.destinationPosition = ecs::test::fromLanding(0.0F, 0.0F);
		ecs::GoalTask haul;
		haul.destinationPosition = world::test::origin();
		haul.type = ecs::GoalType::Haul;
		haul.owner = site.owner;
		haul.destinationEntity = foundationEntity;
		haul.destinationPosition = site.destinationPosition;
		haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId(wood)};
		haul.status = ecs::GoalStatus::NoSource;
		haul.parentGoalId = goals.createGoal(std::move(site));
		const uint64_t haulId = goals.createGoal(std::move(haul));

		const auto unknown = [&] {
			const PanelContent panel = adaptFoundation(world, topology, {foundation}, FoundationActions{}, {});
			for (const InfoSlot& slot : panel.slots) {
				if (const auto* list = std::get_if<TextListSlot>(&slot); list != nullptr && list->header == kUnknownSourceHeading) {
					return list->items;
				}
			}
			return std::vector<std::string>{};
		};
		EXPECT_EQ(unknown(), std::vector<std::string>{"Wood"});

		// A tree to clear from the site that no colonist has seen.
		ecs::GoalTask clearing;
		clearing.type = ecs::GoalType::Marked;
		clearing.owner = ecs::GoalOwner::MarkRegistry;
		clearing.destinationPosition = ecs::test::fromLanding(1.0F, 0.0F);
		clearing.status = ecs::GoalStatus::NoSource;
		clearing.parentGoalId = goals.getGoalByDestination(foundationEntity)->id;
		goals.createGoal(std::move(clearing));
		EXPECT_EQ(unknown(), std::vector<std::string>{"Wood"});

		goals.updateGoal(haulId, [](ecs::GoalTask& goal) { goal.status = ecs::GoalStatus::Available; });
		EXPECT_TRUE(unknown().empty());
		goals.clear();
		assets::AssetRegistry::Get().clearDefinitions();
	}

	// An opening names the wall it is in by material and thickness; a blueprint reads Cancel, a worked blueprint and a
	// built one Demolish, and a built one its own hit points and its material's flammability.
	TEST_F(StructurePanelTest, TheOpeningPanelNamesItsWallAndReadsCancelOnABlueprint) {
		const auto wall = topology.commitSegment(construction::test::landingFrame(), {1000, 1000}, {5000, 1000}, "Wood", "Standard", foundation, topology.version());
		ASSERT_TRUE(wall.ok());
		ASSERT_TRUE(topology.setSegmentEntity(wall.id, structureEntity(ecs::StructureBlueprint{}, kWallHitPoints)));
		const construction::OpeningId door = topology.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		const ecs::EntityID entity = structureEntity(ecs::StructureBlueprint{.workTotal = kWork}, kOpeningHitPoints);
		ASSERT_TRUE(topology.setOpeningEntity(door, entity));

		PanelContent panel = adaptOpening(world, topology, {door});
		EXPECT_EQ(textOf(panel, "Wall"), "Wood, Standard (0.20 m)");
		EXPECT_EQ(buttonsOf(panel), std::vector<std::string>{"demolish_opening: Cancel"});
		EXPECT_EQ(textOf(panel, "Flammability"), "(none)");

		startWork(entity);
		EXPECT_EQ(buttonsOf(adaptOpening(world, topology, {door})), std::vector<std::string>{"demolish_opening: Demolish"}) << "a worked blueprint";

		build(entity);
		ASSERT_TRUE(topology.setOpeningState(door, construction::FoundationState::Built));
		panel = adaptOpening(world, topology, {door});
		EXPECT_EQ(buttonsOf(panel), std::vector<std::string>{"demolish_opening: Demolish"});
		EXPECT_EQ(textOf(panel, "Hit points"), "160/160");
		EXPECT_EQ(textOf(panel, "Flammability"), "80%");
	}

	// A door's panel has the choice of its setting, blueprint or built, and once built whether it is open, as the caller
	// says it is shown. A window's has neither.
	TEST_F(StructurePanelTest, ADoorsPanelHasTheChoiceOfItsSetting) {
		using construction::DoorSetting;
		const auto wall = topology.commitSegment(construction::test::landingFrame(), {1000, 1000}, {7000, 1000}, "Wood", "Standard", foundation, topology.version());
		ASSERT_TRUE(wall.ok());
		ASSERT_TRUE(topology.setSegmentState(wall.id, construction::FoundationState::Built));
		const construction::OpeningId door = topology.addOpening(wall.id, 0.25F, "Door", "Wood", "Regular");
		const construction::OpeningId window = topology.addOpening(wall.id, 0.75F, "Window", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_NE(window, construction::kInvalidOpening);
		const auto choiceOf = [](const PanelContent& panel) -> std::optional<RadioSlot> {
			for (const InfoSlot& slot : panel.slots) {
				if (const auto* choice = std::get_if<RadioSlot>(&slot)) {
					return *choice;
				}
			}
			return std::nullopt;
		};

		const PanelContent blueprint = adaptOpening(world, topology, {door}, {.showsOpen = true});
		EXPECT_TRUE(choiceOf(blueprint).has_value());
		EXPECT_EQ(textOf(blueprint, "Door"), "(none)") << "a blueprint is neither open nor closed";
		ASSERT_TRUE(topology.setOpeningState(door, construction::FoundationState::Built));
		ASSERT_TRUE(topology.setOpeningState(window, construction::FoundationState::Built));

		std::vector<std::pair<construction::OpeningId, DoorSetting>> chosen;
		const OpeningPanelArgs args{.onDoorSetting = [&chosen](construction::OpeningId id, DoorSetting setting) { chosen.emplace_back(id, setting); }};
		const std::array settings{DoorSetting::Ordinary, DoorSetting::AlwaysOpen, DoorSetting::LockedClosed};
		for (std::size_t option = 0; option < settings.size(); ++option) {
			topology.setDoorSetting(door, settings[option]);
			const PanelContent			   panel = adaptOpening(world, topology, {door}, args);
			const std::optional<RadioSlot> choice = choiceOf(panel);
			ASSERT_TRUE(choice.has_value());
			EXPECT_EQ(choice->options, (std::vector<std::string>{"Open and close", "Keep open", "Lock closed"}));
			EXPECT_EQ(choice->selected, static_cast<int>(option));
			EXPECT_EQ(textOf(panel, "Door"), "Closed") << "as it is shown, whatever its setting";
			EXPECT_EQ(textOf(panel, "Pathable"), "(none)");
			choice->onChoose(static_cast<int>(option));
			ASSERT_EQ(chosen.size(), option + 1);
			EXPECT_EQ(chosen.back(), (std::pair{door, settings[option]}));
		}
		EXPECT_EQ(textOf(adaptOpening(world, topology, {door}, {.showsOpen = true}), "Door"), "Open");

		const PanelContent glass = adaptOpening(world, topology, {window}, {.showsOpen = true});
		EXPECT_FALSE(choiceOf(glass).has_value());
		EXPECT_EQ(textOf(glass, "Door"), "(none)");
	}

	// A foundation blueprint reads Cancel whichever order its button gives until work goes into it; a built one reads
	// Demolish foundation while clear and Demolish building while walls stand, with its own hit points, beauty, and walls.
	TEST_F(StructurePanelTest, TheFoundationPanelReadsCancelOnABlueprintAndItsBuildingOnceBuilt) {
		const FoundationActions actions{.onDemolish = [] {}, .onDemolishBuilding = [] {}};
		EXPECT_EQ(buttonsOf(adaptFoundation(world, topology, {foundation}, actions, {})), std::vector<std::string>{"demolish_foundation: Cancel"});
		startWork(foundationEntity);
		EXPECT_EQ(buttonsOf(adaptFoundation(world, topology, {foundation}, actions, {})), std::vector<std::string>{"demolish_foundation: Demolish foundation"})
			<< "a worked blueprint";
		world.getComponent<ecs::StructureBlueprint>(foundationEntity)->workDone = 0.0F;

		const std::vector<construction::SegmentId> walls = wallLoop({{1000, 1000}, {5000, 1000}, {5000, 5000}, {1000, 5000}}, foundation);
		ASSERT_TRUE(topology.setSegmentEntity(walls.front(), structureEntity(ecs::StructureBlueprint{}, kWallHitPoints)));
		EXPECT_EQ(buttonsOf(adaptFoundation(world, topology, {foundation}, actions, {})), std::vector<std::string>{"demolish_building: Cancel"})
			<< "the cascade on a blueprint cancels it and its wall blueprints";

		build(foundationEntity);
		ASSERT_TRUE(topology.setState(foundation, construction::FoundationState::Built));
		ASSERT_NE(topology.addOpening(walls.front(), 0.5F, "Door", "Wood", "Regular"), construction::kInvalidOpening);
		PanelContent panel = adaptFoundation(world, topology, {foundation}, actions, {});
		EXPECT_EQ(buttonsOf(panel), std::vector<std::string>{"demolish_building: Demolish building"});
		EXPECT_EQ(textOf(panel, "Hit points"), "640/640");
		EXPECT_EQ(textOf(panel, "Beauty"), "1 per m\xC2\xB2");
		EXPECT_EQ(textOf(panel, "Walls"), "4 walls, 1 door");
		EXPECT_EQ(textOf(panel, "Speed modifier"), "(none)") << "the design's speed modifier is not shown";

		for (const construction::SegmentId wall : walls) {
			ASSERT_TRUE(topology.removeSegment(wall));
		}
		panel = adaptFoundation(world, topology, {foundation}, actions, {});
		EXPECT_EQ(buttonsOf(panel), std::vector<std::string>{"demolish_foundation: Demolish foundation"});
		EXPECT_EQ(textOf(panel, "Walls"), "none");
	}

	// With its materials all in and something on it still to be carried off, a site reads as one being cleared, and names a
	// thing nobody has the tool for.
	TEST_F(StructurePanelTest, ASuppliedSiteWithAThingToCarryOffReadsClearingSite) {
		auto&		marks = world.registerSystem<ecs::MarkSystem>().registry();
		auto*		blueprint = world.getComponent<ecs::StructureBlueprint>(foundationEntity);
		const auto	state = [&] { return textOf(adaptFoundation(world, topology, {foundation}, {}, {}), "State"); };
		blueprint->phase = ecs::StructureBlueprint::BuildPhase::AwaitingMaterials;
		blueprint->required = {{"Wood", 4}};
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition tree;
		tree.defName = "Test_SiteTree";
		tree.label = "Oak Tree";
		tree.capabilities.harvestable = assets::HarvestableCapability{};
		tree.capabilities.harvestable->requiredToolType = "Axe";
		registry.registerTestDefinition(std::move(tree));
		const auto needingTool = [&] { return toolsNeeded(adaptFoundation(world, topology, {foundation}, {}, {})); };
		const ecs::RegionThing thing{
			.kind = {.index = 0}, .defNameId = registry.getDefNameId("Test_SiteTree"), .position = ecs::test::fromLanding(2.0F, 2.0F)
		};
		marks.keepRegion(
			{.owner = foundationEntity, .rootGoalId = 0, .footprint = ecs::FootprintBounds{topology.get(foundation)->ring}},
			std::span(&thing, 1), 0.0
		);
		EXPECT_EQ(state(), "Awaiting materials");
		blueprint->delivered = blueprint->required;
		EXPECT_EQ(state(), "Clearing site");
		EXPECT_TRUE(needingTool().empty());
		marks.setWait(ecs::placeKey(thing.position, thing.defNameId), ecs::MarkWait::NeedsTool);
		EXPECT_EQ(needingTool(), std::vector<std::string>{"Oak Tree: Axe"});

		// With the only axe known somebody's, the panel says whose.
		assets::AssetDefinition axe;
		axe.defName = "Test_SiteAxe";
		axe.toolType = "Axe";
		axe.category = assets::ItemCategory::Tool;
		axe.itemProperties = assets::ItemProperties{};
		registry.registerTestDefinition(std::move(axe));
		const ecs::EntityID ana = world.createEntity();
		world.addComponent<ecs::Colonist>(ana, ecs::Colonist{"Ana"});
		ecs::Inventory& hers = world.addComponent<ecs::Inventory>(ana, ecs::Inventory::createForColonist());
		ecs::joinColony(world, ana);
		ASSERT_EQ(addItem(world, hers, "Test_SiteAxe", 1), 1U);
		std::vector<ecs::EntityID> axes;
		ecs::forEachPlacedStack(world, [&](const ecs::PlacedStack& stack) { axes.push_back(stack.uniqueItem); });
		ASSERT_EQ(axes.size(), 1U);
		ecs::setOwner(world, axes.front(), ana);
		EXPECT_EQ(needingTool(), std::vector<std::string>{"Oak Tree: the only Axe is Ana's"});
		marks.dropRegion(foundationEntity);
		EXPECT_EQ(state(), "Awaiting materials") << "until the pass that starts the work";
		registry.clearDefinitions();
	}

	// Without it a field reads Clear before anybody looked, or with goods still lying on it, and nothing says why its last
	// trees stand.
	TEST_F(StructurePanelTest, AFieldsStateNamesWhatIsLeftOnItAndTheToolItWaitsFor) {
		auto&		registry = assets::AssetRegistry::Get();
		const auto	define = [&](const char* defName, assets::Noun noun) {
			 assets::AssetDefinition plant;
			 plant.defName = defName;
			 plant.label = "Oak Tree";
			 plant.noun = std::move(noun);
			 plant.capabilities.harvestable = assets::HarvestableCapability{};
			 plant.capabilities.harvestable->requiredToolType = "Axe";
			 registry.registerTestDefinition(std::move(plant));
			 return registry.getDefNameId(defName);
		};
		const uint32_t	   tree = define("Test_FieldTree", {.one = "tree", .other = "trees"});
		const uint32_t	   bush = define("Test_FieldBush", {.one = "berry bush", .other = "berry bushes"});
		fields::FieldStore store{fields::test::kRules};
		const auto		   added = store.add(construction::test::landingFrame(), {{20'000, 0}, {30'000, 0}, {30'000, 8'000}, {20'000, 8'000}}, 0);
		ASSERT_EQ(added.refusal, "");
		store.setEntity(added.id, world.createEntity());
		const fields::Field& field = *store.get(added.id);
		const auto			 state = [&](const ecs::FieldLeft& left) {
			  return textOf(adaptField(world, field, left, std::nullopt, 0, {}), "State");
		};

		EXPECT_EQ(state({}), "(none)") << "not looked over yet";
		EXPECT_EQ(state({.standing = {{tree, 2}, {bush, 12}}, .loose = 4, .isKnown = true}), "Clearing: 12 berry bushes, 2 trees, 4 loose items");
		EXPECT_EQ(state({.standing = {}, .loose = 1, .isKnown = true}), "Clearing: 1 loose item");
		EXPECT_EQ(state({.standing = {}, .loose = 0, .isKnown = true}), "Clear");
		EXPECT_EQ(textOf(adaptField(world, field, {}, std::nullopt, 0, {}), "Tilled"), "(none)");
		EXPECT_EQ(textOf(adaptField(world, field, {}, 45, 0, {}), "Tilled"), "45%");
		EXPECT_EQ(textOf(adaptField(world, field, {}, std::nullopt, 0, {}), "Seed"), "(none)") << "it has no crop";
		FieldActions actions;
		actions.onCropChosen = [](fields::FieldId, std::uint32_t) {};
		const PanelContent content = adaptField(world, field, {}, std::nullopt, 0, actions);
		EXPECT_TRUE(std::ranges::any_of(content.slots, [](const InfoSlot& slot) {
			const auto* choice = std::get_if<ChoiceSlot>(&slot);
			return choice != nullptr && choice->label == "Crop";
		}));

		auto&				   marks = world.registerSystem<ecs::MarkSystem>().registry();
		const ecs::RegionThing thing{.kind = {.index = 0}, .defNameId = tree, .position = ecs::test::fromLanding(22.0F, 2.0F)};
		marks.keepRegion(
			{.owner = field.entity, .rootGoalId = 0, .footprint = ecs::FootprintBounds{field.outline}}, std::span(&thing, 1), 0.0
		);
		marks.setWait(ecs::placeKey(thing.position, thing.defNameId), ecs::MarkWait::NeedsTool);
		EXPECT_EQ(toolsNeeded(adaptField(world, field, {}, std::nullopt, 0, {})), std::vector<std::string>{"Oak Tree: Axe"});
		registry.clearDefinitions();
	}

	// Without it a tiller's card reads the clock of an action that has none, and its meter never moves.
	TEST_F(StructurePanelTest, ATillersProgressIsHowFarAlongHisStripHeIs) {
		fields::FieldStore	 store{fields::test::kRules};
		fields::WorkedGround worked;
		world.registerSystem<ecs::StripSystem>().setFields(&store, &worked);
		const ecs::EntityID	   tiller = world.createEntity();
		const fields::StripKey strip{.field = 7};
		worked.begin({.strip = strip, .worker = tiller, .from = 10'000, .to = 2000, .workedMm = 2000.0});
		ecs::Action till;
		till.rowTarget = ecs::WorkedStrip{.strip = strip};
		EXPECT_FLOAT_EQ(adapters::actionProgress(world, tiller, till), 0.25F);
		worked.end(strip);
		EXPECT_LT(adapters::actionProgress(world, tiller, till), 0.0F) << "his work there is over";
	}

	// The rooms on a foundation, and a room's floor, are the built floor under the room's area, whichever foundation its
	// walls stand on: a room across a seam is on both foundations though its walls are on one, a foundation wholly
	// inside a room bounds none of its walls, and a room inside another is on the floor under it, not the outer one.
	TEST_F(StructurePanelTest, RoomsAndTheirFloorAreTheBuiltFoundationsUnderThem) {
		const FoundationActions actions{.onDemolish = [] {}};
		const construction::FoundationId seamNeighbour = commitFoundation({{8.0F, 0.0F}, {16.0F, 0.0F}, {16.0F, 8.0F}, {8.0F, 8.0F}});
		const construction::FoundationId centre = commitFoundation({{20.0F, 2.0F}, {22.0F, 2.0F}, {22.0F, 4.0F}, {20.0F, 4.0F}});
		for (const construction::FoundationId each : {foundation, seamNeighbour, centre}) {
			ASSERT_TRUE(topology.setState(each, construction::FoundationState::Built));
		}

		const geometry::Ring acrossSeam{{1000, 1000}, {12000, 1000}, {12000, 5000}, {1000, 5000}};
		const geometry::Ring aroundCentre{{18000, 0}, {24000, 0}, {24000, 6000}, {18000, 6000}};
		const geometry::Ring overCentre{{20000, 2000}, {22000, 2000}, {22000, 4000}, {20000, 4000}};
		const geometry::Ring onBareGround{{40000, 0}, {44000, 0}, {44000, 4000}, {40000, 4000}};
		const std::vector<ecs::RoomDetectionSystem::RoomRecord> rooms{
			roomRecord(1, acrossSeam, wallLoop(acrossSeam, foundation)),
			roomRecord(2, aroundCentre, wallLoop(aroundCentre, construction::kInvalidFoundation)),
			roomRecord(3, onBareGround, wallLoop(onBareGround, construction::kInvalidFoundation)),
		};
		const auto roomsOn = [&](construction::FoundationId each) {
			return textOf(adaptFoundation(world, topology, {each}, actions, rooms), "Rooms");
		};
		EXPECT_EQ(roomsOn(foundation), "1");
		EXPECT_EQ(roomsOn(seamNeighbour), "1") << "no wall of the room stands on it";
		EXPECT_EQ(roomsOn(centre), "1") << "wholly inside the room, under none of its walls";

		EXPECT_EQ(textOf(adaptRoom(world, topology, rooms[0]), "Floor material"), "Wood");
		EXPECT_EQ(textOf(adaptRoom(world, topology, rooms[1]), "Floor material"), "Wood") << "its walls stand on no foundation";
		EXPECT_EQ(textOf(adaptRoom(world, topology, rooms[2]), "Floor material"), "(none)") << "no floor under it, no blank row";

		const std::vector<ecs::RoomDetectionSystem::RoomRecord> nested{
			roomRecord(4, aroundCentre, {}, {overCentre}),
			roomRecord(5, overCentre, wallLoop(overCentre, construction::kInvalidFoundation)),
		};
		EXPECT_EQ(textOf(adaptFoundation(world, topology, {centre}, actions, nested), "Rooms"), "1") << "the inner room only";
		EXPECT_EQ(textOf(adaptRoom(world, topology, nested[0]), "Floor material"), "(none)") << "its only floor is under the inner room";
		EXPECT_EQ(textOf(adaptRoom(world, topology, nested[1]), "Floor material"), "Wood");

		ASSERT_TRUE(topology.setState(centre, construction::FoundationState::Blueprint));
		EXPECT_EQ(textOf(adaptRoom(world, topology, rooms[1]), "Floor material"), "(none)") << "a blueprint is no floor";

		// A wall that runs into a room and stops is walked out and back, so the room's ring touches itself.
		const construction::FoundationId spurFloor = commitFoundation({{28.0F, -2.0F}, {38.0F, -2.0F}, {38.0F, 8.0F}, {28.0F, 8.0F}});
		ASSERT_TRUE(topology.setState(spurFloor, construction::FoundationState::Built));
		const geometry::Ring withSpur{{30000, 0}, {33000, 0}, {33000, 3000}, {33000, 0}, {36000, 0}, {36000, 6000}, {30000, 6000}};
		const geometry::Ring besideTheFloor{{38000, 0}, {40000, 0}, {40000, 4000}, {38000, 4000}};
		const std::vector<ecs::RoomDetectionSystem::RoomRecord> spurRooms{roomRecord(6, withSpur, {}), roomRecord(7, besideTheFloor, {})};
		EXPECT_EQ(textOf(adaptRoom(world, topology, spurRooms[0]), "Floor material"), "Wood") << "a spur wall into the room";
		EXPECT_EQ(textOf(adaptRoom(world, topology, spurRooms[1]), "Floor material"), "(none)") << "it only shares an edge with the floor";
		EXPECT_EQ(textOf(adaptFoundation(world, topology, {spurFloor}, actions, spurRooms), "Rooms"), "1")
			<< "the spur room counts, the room beside it does not";

		// The open ground in a courtyard is no floor of a room there.
		const construction::FoundationId courtyard = commitFoundation({{50.0F, 0.0F}, {62.0F, 0.0F}, {62.0F, 12.0F}, {50.0F, 12.0F}});
		ASSERT_EQ(
			topology.reshapeFoundation(
				courtyard, construction::test::landingFrame(),
				geometry::RegionPolygon{{{50000, 0}, {62000, 0}, {62000, 12000}, {50000, 12000}}, {{{54000, 4000}, {54000, 8000}, {58000, 8000}, {58000, 4000}}}}
			),
			construction::CommitStatus::Ok
		);
		ASSERT_TRUE(topology.setState(courtyard, construction::FoundationState::Built));
		const geometry::Ring inCourtyard{{54000, 4000}, {58000, 4000}, {58000, 8000}, {54000, 8000}};
		const std::vector<ecs::RoomDetectionSystem::RoomRecord> open{roomRecord(8, inCourtyard, {})};
		EXPECT_EQ(textOf(adaptFoundation(world, topology, {courtyard}, actions, open), "Rooms"), "0");
		EXPECT_EQ(textOf(adaptRoom(world, topology, open[0]), "Floor material"), "(none)");
	}

	// A room reads its walls' material and the built openings in them, counted by type.
	TEST_F(StructurePanelTest, TheRoomPanelReadsItsWallsAndOpenings) {
		build(foundationEntity);
		ASSERT_TRUE(topology.setState(foundation, construction::FoundationState::Built));
		const geometry::Ring corners{{1000, 1000}, {5000, 1000}, {5000, 5000}, {1000, 5000}};
		const std::vector<construction::SegmentId> walls = wallLoop(corners, foundation);
		EXPECT_EQ(builtOpeningsText(walls, topology), "") << "no openings";
		const construction::OpeningId door = topology.addOpening(walls[0], 0.5F, "Door", "Wood", "Regular");
		const construction::OpeningId window = topology.addOpening(walls[1], 0.5F, "Window", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_NE(window, construction::kInvalidOpening);
		ASSERT_TRUE(topology.setOpeningState(door, construction::FoundationState::Built));
		EXPECT_EQ(builtOpeningsText(walls, topology), "1 door") << "a window blueprint is not counted";
		EXPECT_EQ(builtOpeningsText({walls[1]}, topology), "") << "only the walls asked about";

		ecs::RoomDetectionSystem::RoomRecord record = roomRecord(1, corners, walls);
		record.area = 16.0F;
		const PanelContent panel = adaptRoom(world, topology, record);
		EXPECT_EQ(textOf(panel, "Area"), "16.0 m\xC2\xB2");
		EXPECT_EQ(textOf(panel, "Enclosing walls"), "4");
		EXPECT_EQ(textOf(panel, "Wall material"), "Wood");
		EXPECT_EQ(textOf(panel, "Openings"), "1 door");
		EXPECT_TRUE(buttonsOf(panel).empty());
	}

	TEST_F(SelectionAdapterTest, TheModelShowsARemoval) {
		construction::ConstructionWorld topology;
		const auto						floor =
			construction::test::commitFoundation(topology, construction::test::pointsAtMeters(std::vector<cedar::Vec2>{{0.0F, 0.0F}, {8.0F, 0.0F}, {8.0F, 8.0F}, {0.0F, 8.0F}}), "Wood");
		ASSERT_TRUE(floor.ok());
		ASSERT_TRUE(topology.setState(floor.id, construction::FoundationState::Built));
		const auto removal = construction::test::commitRemoval(
			topology, floor.id, construction::test::points(geometry::Ring{{4000, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}}),
			construction::test::points(geometry::Ring{{0, 0}, {4000, 0}, {4000, 4000}, {8000, 4000}, {8000, 8000}, {0, 8000}})
		);
		ASSERT_TRUE(removal.ok());
		EntityInfoModel model;
		EXPECT_EQ(
			model.refresh(
				FloorRemovalSelection{removal.id}, world, worldview::DrawnMovers{}, assets::AssetRegistry::Get(),
				assets::RecipeRegistry::Get(), {.onCancelRemoval = [] {}}, nowMs, &topology
			),
			EntityInfoModel::UpdateType::Show
		);
		EXPECT_EQ(model.content().title, "Wood Floor Removal");
		EXPECT_EQ(buttonsOf(model.content()), std::vector<std::string>{"cancel_removal: Cancel"});
	}

	// A crate's panel offers Cancel, and says it is waiting, only while a spot is chosen for it.
	TEST_F(SelectionAdapterTest, ACrateWaitingToBeInstalledCanBeCancelled) {
		const ecs::EntityID crate = world.createEntity();
		world.addComponent<ecs::Packaged>(crate, ecs::Packaged{});
		EntityInfoModel model;
		const auto		show = [&](std::function<void()> onCancelInstall) -> const PanelContent& {
			 (void)model.refresh(
				 FurnitureSelection{.entityId = crate, .defName = "Box", .point = {}, .isPackaged = true}, world, worldview::DrawnMovers{},
				 assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(),
				 {.onPlace = [] {}, .onCancelInstall = std::move(onCancelInstall)}, nowMs
			 );
			 return model.content();
		};
		int cancelled = 0;
		const auto cancel = [&cancelled] { ++cancelled; };
		EXPECT_EQ(textOf(show(cancel), "Status"), "Packaged (ready to place)");
		EXPECT_EQ(buttonsOf(model.content()), std::vector<std::string>{"place: Place"});

		world.getComponent<ecs::Packaged>(crate)->targetPosition = ecs::test::pointFromLanding({3.0F, 0.0F});
		EXPECT_EQ(textOf(show(cancel), "Status"), "Packaged (waiting to be installed)");
		EXPECT_EQ(buttonsOf(model.content()), (std::vector<std::string>{"place: Place", "cancel_install: Cancel"}));
		std::get<ActionButtonSlot>(model.content().slots.back()).onClick();
		EXPECT_EQ(cancelled, 1);
	}

	// A storage container with things of three kinds of raw material and a tool, and Bo to own it.
	class StoragePanelTest : public SelectionAdapterTest {
	  protected:
		void SetUp() override {
			SelectionAdapterTest::SetUp();
			ecs::GoalTaskRegistry::Get().clear();
			for (const auto& [defName, label, category] :
				 {std::tuple{"Test_PanelWood", "Wood", assets::ItemCategory::RawMaterial},
				  std::tuple{"Test_PanelStick", "Stick", assets::ItemCategory::RawMaterial},
				  std::tuple{"Test_PanelReed", "Reed", assets::ItemCategory::RawMaterial},
				  std::tuple{"Test_PanelAxe", "Axe", assets::ItemCategory::Tool}}) {
				assets::AssetDefinition definition;
				definition.defName = defName;
				definition.label = label;
				definition.category = category;
				definition.itemProperties = assets::ItemProperties{};
				definition.itemProperties->stackSize = category == assets::ItemCategory::Tool ? 1 : 10;
				registry.registerTestDefinition(definition);
			}
			assets::AssetDefinition definition;
			definition.defName = "Test_PanelBox";
			definition.label = "Storage Box";
			definition.capabilities.storage = assets::StorageCapability{.maxCapacity = 5};
			registry.registerTestDefinition(definition);

			box = world.createEntity();
			world.addComponent<ecs::Appearance>(box, ecs::Appearance{"Test_PanelBox"});
			world.addComponent<ecs::Inventory>(box, ecs::Inventory{}).maxCapacity = 5;
			world.addComponent<ecs::StorageConfiguration>(
				box, ecs::StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial, assets::ItemCategory::Tool})
			);
			bo = world.createEntity();
			world.addComponent<ecs::Colonist>(bo, ecs::Colonist{"Bo"});
			ecs::joinColony(world, bo);
		}
		void TearDown() override {
			ecs::GoalTaskRegistry::Get().clear();
			SelectionAdapterTest::TearDown();
		}

		[[nodiscard]] PanelContent panel(bool packaged = false) {
			return adaptFurniture(
				world, registry, storageSummary, nowMs,
				FurnitureSelection{.entityId = box, .defName = "Test_PanelBox", .point = {}, .isPackaged = packaged}, [] {}, [] {}, [] {},
				[](ecs::EntityID, ecs::EntityID) {}, [](ecs::EntityID) {}, [] {}
			);
		}
		// The bar and the lists; null without them.
		[[nodiscard]] static const StorageSlot* storageIn(const PanelContent& content) {
			const auto found = std::ranges::find_if(content.slots, [](const InfoSlot& slot) { return std::holds_alternative<StorageSlot>(slot); });
			return found != content.slots.end() ? &std::get<StorageSlot>(*found) : nullptr;
		}
		[[nodiscard]] std::vector<std::string> current() {
			std::vector<std::string> lines;
			const PanelContent		 content = panel();
			for (const StorageSlot::Held& item : storageIn(content)->current) {
				lines.push_back(item.label + " " + std::to_string(item.count));
			}
			return lines;
		}
		[[nodiscard]] std::vector<std::string> callingFor() {
			std::vector<std::string> lines;
			const PanelContent		 content = panel();
			for (const StorageSlot::Wanted& item : storageIn(content)->callingFor) {
				lines.push_back(
					item.label + " " + std::to_string(item.held) + " / " + std::to_string(item.minimum) + ", " + std::to_string(item.onTheWay)
				);
			}
			return lines;
		}
		void put(const char* defName, std::uint32_t quantity) {
			ecs::Inventory& store = *world.getComponent<ecs::Inventory>(box);
			if (std::string_view(defName) == "Test_PanelAxe") {
				ASSERT_EQ(ecs::addItem(world, store, defName, quantity), quantity);
			} else {
				ASSERT_EQ(ecs::addItem(store, defName, quantity), quantity);
			}
		}
		void keep(const char* defName, std::uint32_t minimum, assets::ItemCategory category = assets::ItemCategory::RawMaterial) {
			world.getComponent<ecs::StorageConfiguration>(box)->setRule({.defName = defName, .category = category, .minAmount = minimum});
		}

		using Lines = std::vector<std::string>;
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		ecs::EntityID		   box = ecs::kInvalidEntity;
		ecs::EntityID		   bo = ecs::kInvalidEntity;
	};

	TEST_F(StoragePanelTest, CurrentCountsEachKindTheLargestFirstAndThenByName) {
		PanelContent content = panel();
		EXPECT_EQ(content.title, "Storage Box");
		ASSERT_EQ(content.slots.size(), 4U);
		EXPECT_TRUE(std::holds_alternative<ChoiceSlot>(content.slots[0]));
		ASSERT_TRUE(std::holds_alternative<StorageSlot>(content.slots[1]));
		EXPECT_EQ(buttonsOf(content), (Lines{"configure: Configure", "move: Move"}));
		EXPECT_EQ(storageIn(content)->fullness.usedSlots, 0U);
		EXPECT_EQ(storageIn(content)->fullness.slots, 5U);
		EXPECT_TRUE(storageIn(content)->current.empty());
		EXPECT_TRUE(storageIn(content)->callingFor.empty());

		put("Test_PanelWood", 2);
		put("Test_PanelAxe", 2);
		put("Test_PanelStick", 14);
		EXPECT_EQ(current(), (Lines{"Stick 14", "Axe 2", "Wood 2"}));
		content = panel();
		EXPECT_EQ(storageIn(content)->fullness.usedSlots, 5U) << "two stacks of Stick, one of Wood, and a slot for each Axe";

		ecs::setOwner(world, world.getComponent<ecs::Inventory>(box)->items[1].uniqueItem, bo);
		EXPECT_EQ(current(), (Lines{"Stick 14", "Axe 2", "Wood 2"})) << "somebody's own is one of its kind";
	}

	TEST_F(StoragePanelTest, CallingForListsWhatIsShortOfItsMinimumWithWhatIsOnItsWay) {
		keep("Test_PanelWood", 10);
		keep("Test_PanelStick", 20);
		keep("Test_PanelReed", 3);
		put("Test_PanelStick", 14);
		put("Test_PanelReed", 3);
		EXPECT_EQ(callingFor(), (Lines{"Stick 14 / 20, 0", "Wood 0 / 10, 0"}));

		ecs::GoalTask goal;
		goal.type = ecs::GoalType::Haul;
		goal.owner = ecs::GoalOwner::StorageGoalSystem;
		goal.destinationEntity = box;
		goal.destinationPosition = ecs::test::pointFromLanding({3.0F, 0.0F});
		const std::uint64_t root = ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
		ecs::Task			carrying;
		ASSERT_TRUE(carrying.claims.push(ecs::Claim::inFlight(root, registry.getDefNameId("Test_PanelStick"), 4)));
		world.addComponent<ecs::Task>(bo, std::move(carrying));
		nowMs += 190.0;
		EXPECT_EQ(callingFor(), (Lines{"Stick 14 / 20, 0", "Wood 0 / 10, 0"})) << "counted 5 times a second";
		nowMs += 10.0;
		EXPECT_EQ(callingFor(), (Lines{"Stick 14 / 20, 4", "Wood 0 / 10, 0"}));

		// Within the interval from here on: each change to what is in the container is counted at once.
		auto& claims = world.getComponent<ecs::Task>(bo)->claims;
		put("Test_PanelStick", 4);
		claims.clear();
		EXPECT_EQ(callingFor(), (Lines{"Stick 18 / 20, 0", "Wood 0 / 10, 0"})) << "what arrived is not on its way too";
		ASSERT_TRUE(claims.push(ecs::Claim::inFlight(root, registry.getDefNameId("Test_PanelStick"), 2)));
		static_cast<void>(storageSummary.refresh(world, registry, world.createEntity(), nowMs));
		EXPECT_EQ(callingFor(), (Lines{"Stick 18 / 20, 2", "Wood 0 / 10, 0"})) << "another container was selected";
		put("Test_PanelStick", 2);
		EXPECT_EQ(callingFor(), Lines{"Wood 0 / 10, 0"});

		keep("Test_PanelAxe", 1, assets::ItemCategory::Tool);
		EXPECT_EQ(callingFor(), (Lines{"Axe 0 / 1, 0", "Wood 0 / 10, 0"}));
		put("Test_PanelAxe", 1);
		ecs::setOwner(world, world.getComponent<ecs::Inventory>(box)->items.back().uniqueItem, bo);
		EXPECT_EQ(callingFor(), Lines{"Wood 0 / 10, 0"}) << "somebody's own counts toward the minimum";

		ecs::setOwner(world, box, bo);
		EXPECT_EQ(panel().title, "Storage Box (Bo's)");
		EXPECT_EQ(callingFor(), Lines{}) << "somebody's own is brought nothing shared";
	}

	// A category's minimum is a total and no item's own, and an item is called for only while some could be brought.
	TEST_F(StoragePanelTest, AnItemIsCalledForByItsOwnMinimumAlone) {
		keep("*", 10);
		put("Test_PanelStick", 4);
		EXPECT_EQ(callingFor(), Lines{"Raw Materials 4 / 10, 0"});
		keep("Test_PanelStick", 6);
		EXPECT_EQ(callingFor(), (Lines{"Raw Materials 4 / 10, 0", "Stick 4 / 6, 0"}));
		world.getComponent<ecs::StorageConfiguration>(box)->setRule(
			{.defName = "*", .category = assets::ItemCategory::RawMaterial, .maxAmount = 4}
		);
		EXPECT_EQ(callingFor(), Lines{}) << "its category is at its maximum";
	}

	TEST_F(StoragePanelTest, ACategoryIsCalledForAsOneLineWithAllThatIsOnItsWay) {
		keep("*", 10);
		put("Test_PanelStick", 3);
		put("Test_PanelWood", 1);
		put("Test_PanelAxe", 1);
		ecs::GoalTask goal;
		goal.type = ecs::GoalType::Haul;
		goal.owner = ecs::GoalOwner::StorageGoalSystem;
		goal.destinationEntity = box;
		goal.destinationPosition = ecs::test::pointFromLanding({3.0F, 0.0F});
		const std::uint64_t root = ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
		ecs::Task			carrying;
		ASSERT_TRUE(carrying.claims.push(ecs::Claim::inFlight(root, registry.getDefNameId("Test_PanelReed"), 2)));
		ASSERT_TRUE(carrying.claims.push(ecs::Claim::inFlight(root, registry.getDefNameId("Test_PanelWood"), 1)));
		ASSERT_TRUE(carrying.claims.push(ecs::Claim::inFlight(root, registry.getDefNameId("Test_PanelAxe"), 1)));
		world.addComponent<ecs::Task>(bo, std::move(carrying));
		EXPECT_EQ(callingFor(), Lines{"Raw Materials 4 / 10, 3"}) << "the axe is no raw material";

		put("Test_PanelReed", 6);
		EXPECT_EQ(callingFor(), Lines{}) << "any 10 things under it are its minimum";
		keep("*", 11);
		EXPECT_EQ(callingFor(), Lines{"Raw Materials 10 / 11, 3"});
		world.getComponent<ecs::StorageConfiguration>(box)->refuseCategory(assets::ItemCategory::RawMaterial);
		EXPECT_EQ(callingFor(), Lines{}) << "it takes none";
	}

	TEST_F(StoragePanelTest, ACratesPanelSaysItIsPackedInPlaceOfWhatItHolds) {
		keep("Test_PanelWood", 10);
		put("Test_PanelStick", 4);
		world.addComponent<ecs::Packaged>(box, ecs::Packaged{});
		ecs::setOwner(world, box, bo);
		PanelContent content = panel(true);
		EXPECT_EQ(content.title, "Storage Box (Bo's)");
		EXPECT_EQ(storageIn(content), nullptr);
		EXPECT_EQ(textOf(content, "Status"), "Packaged (ready to place)");
		EXPECT_EQ(buttonsOf(content), Lines{"place: Place"});

		world.getComponent<ecs::Packaged>(box)->targetPosition = ecs::test::pointFromLanding({3.0F, 0.0F});
		content = panel(true);
		EXPECT_EQ(textOf(content, "Status"), "Packaged (waiting to be installed)");
		EXPECT_EQ(buttonsOf(content), (Lines{"place: Place", "cancel_install: Cancel"}));
	}

	// What a box and a mat of nothing offer, through the order and back.
	TEST_F(StoragePanelTest, APlacedItemIsTakenApartFromItsPanel) {
		for (const auto& [defName, label] : {std::pair{"Test_PanelChest", "Chest"}, std::pair{"Test_PanelMat", "Mat"}}) {
			assets::AssetDefinition definition;
			definition.defName = defName;
			definition.label = label;
			definition.parts = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
			if (definition.defName == "Test_PanelChest") {
				definition.capabilities.storage = assets::StorageCapability{.maxCapacity = 5};
			}
			registry.registerTestDefinition(definition);
			assets::RecipeDef recipe;
			recipe.defName = std::string("Recipe_") + defName;
			recipe.workAmount = 600.0F;
			if (definition.capabilities.storage) {
				recipe.inputs = {{.defName = "Test_PanelStick", .count = 9}, {.defName = "Test_PanelReed", .count = 1}};
			}
			recipe.outputs.push_back({.defName = defName});
			assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		}
		world.registerSystem<ecs::ConstructionSystem>();
		ecs::setPosition(world, box, ecs::test::pointFromLanding({0.0F, 0.0F}));
		int		   pressed = 0;
		const auto show = [&](const char* defName) {
			world.getComponent<ecs::Appearance>(box)->defName = defName;
			return adaptFurniture(
				world, registry, storageSummary, nowMs,
				FurnitureSelection{.entityId = box, .defName = defName, .point = {}, .isPackaged = world.hasComponent<ecs::Packaged>(box)}, [] {},
				[] {}, [] {}, [](ecs::EntityID, ecs::EntityID) {}, [](ecs::EntityID) {}, [] {}, {},
				{.onTakeApart = [&pressed] { ++pressed; }, .onCancel = [&pressed] { pressed += 10; }}
			);
		};
		EXPECT_EQ(buttonsOf(show("Test_PanelMat")), (Lines{"move: Move", "take_apart: Remove"}));
		EXPECT_EQ(buttonsOf(show("Test_PanelBox")), (Lines{"configure: Configure", "move: Move"})) << "no recipe makes it";
		PanelContent content = show("Test_PanelChest");
		EXPECT_EQ(buttonsOf(content), (Lines{"configure: Configure", "move: Move", "take_apart: Deconstruct"}));
		std::get<ActionButtonSlot>(content.slots.back()).onClick();
		EXPECT_EQ(pressed, 1);

		ASSERT_TRUE(ecs::orderApart(world, box));
		content = show("Test_PanelChest");
		EXPECT_EQ(textOf(content, "Status"), "Waiting to be taken apart");
		const float			  refundPercent = assets::ConstructionRegistry::Get().constraints().refundPercent;
		const auto			  sticks = static_cast<std::uint32_t>(9.0F * refundPercent / 100.0F);
		ASSERT_GT(sticks, 0U);
		EXPECT_EQ(textOf(content, "Returns"), std::to_string(sticks) + " Stick") << "half of one reed is none";
		EXPECT_EQ(buttonsOf(content), Lines{"cancel_take_apart: Cancel"});
		std::get<ActionButtonSlot>(content.slots.back()).onClick();
		EXPECT_EQ(pressed, 11);
		world.getComponent<ecs::StructureBlueprint>(box)->teardownBegun = true;
		content = show("Test_PanelChest");
		EXPECT_EQ(textOf(content, "Status"), "Being taken apart");
		EXPECT_TRUE(buttonsOf(content).empty());

		world.removeComponent<ecs::StructureBlueprint>(box);
		world.addComponent<ecs::Packaged>(box, ecs::Packaged{});
		EXPECT_EQ(buttonsOf(show("Test_PanelChest")), (Lines{"place: Place", "take_apart: Deconstruct"}));
		ASSERT_TRUE(ecs::orderApart(world, box));
		content = show("Test_PanelChest");
		EXPECT_EQ(textOf(content, "Status"), "Waiting to be taken apart");
		EXPECT_EQ(buttonsOf(content), Lines{"cancel_take_apart: Cancel"});
		world.removeComponent<ecs::StructureBlueprint>(box);
		world.getComponent<ecs::Packaged>(box)->beingCarried = true;
		EXPECT_EQ(buttonsOf(show("Test_PanelChest")), Lines{"place: Place"});
		assets::RecipeRegistry::Get().clear();
	}

	// A world thing's panel carries its order button only when the game offers one, and the button is its press.
	TEST(SelectionAdapterWorldEntity, TheOrderButtonIsASlotOnlyWhenOffered) {
		const WorldEntitySelection thing{.defName = "No_Such_Thing", .point = {}};
		const auto				   buttons = [](const PanelContent& content) {
			  return std::ranges::count_if(content.slots, [](const InfoSlot& slot) { return std::holds_alternative<ActionButtonSlot>(slot); });
		};
		EXPECT_EQ(buttons(adaptWorldEntity(assets::AssetRegistry::Get(), thing, {})), 0);

		bool					 pressed = false;
		const PanelContent content = adaptWorldEntity(
			assets::AssetRegistry::Get(), thing, {.markButton = MarkButton{.label = "Chop"}, .onMarkButton = [&pressed]() { pressed = true; }}
		);
		ASSERT_EQ(buttons(content), 1);
		const auto& button = std::get<ActionButtonSlot>(content.slots.back());
		EXPECT_EQ(button.role, "mark");
		EXPECT_EQ(button.label, "Chop");
		button.onClick();
		EXPECT_TRUE(pressed);
	}

	TEST(SelectionAdapterWorldEntity, ANoteIsReadUnderTheName) {
		assets::AssetDefinition definition;
		definition.defName = "Test_Noted";
		definition.label = "A Noted Thing";
		definition.note = "Hello.";
		assets::AssetRegistry::Get().registerTestDefinition(definition);
		const PanelContent content =
			adaptWorldEntity(assets::AssetRegistry::Get(), WorldEntitySelection{.defName = "Test_Noted", .point = {}}, {});
		EXPECT_EQ(content.title, "A Noted Thing");
		EXPECT_TRUE(std::ranges::any_of(content.slots, [](const InfoSlot& slot) {
			const auto* text = std::get_if<TextSlot>(&slot);
			return text != nullptr && text->label.empty() && text->value == "Hello.";
		}));
	}

	TEST(SelectionAdapterAnimal, TheOrderButtonIsASlotOnlyWhenOffered) {
		ecs::World			  world;
		const AnimalSelection deer{world.createEntity()};
		EXPECT_TRUE(buttonsOf(adaptAnimal(world, assets::AssetRegistry::Get(), deer, true, {}, {})).empty());
		EXPECT_EQ(
			buttonsOf(adaptAnimal(world, assets::AssetRegistry::Get(), deer, true, MarkButton{.label = "Hunt"}, [] {})),
			std::vector<std::string>{"mark: Hunt"}
		);
	}

	// A wild animal out of sight (selected by its held hunt badge) reads "Out of sight" for its activity, never what it is
	// doing where it has gone; in sight it reads its task.
	TEST(SelectionAdapterAnimal, OutOfSightItsActivityTellsNothing) {
		ecs::World			world;
		const ecs::EntityID deer = world.createEntity();
		world.addComponent<ecs::Task>(deer, ecs::Task{});
		world.getComponent<ecs::Task>(deer)->reason = "Grazing";
		const auto activity = [](const PanelContent& content) {
			std::vector<std::string> values;
			for (const InfoSlot& slot : content.slots) {
				if (const auto* text = std::get_if<TextSlot>(&slot)) {
					values.push_back(text->label + ": " + text->value);
				}
			}
			return values;
		};
		const std::vector<std::string> seen = activity(adaptAnimal(world, assets::AssetRegistry::Get(), AnimalSelection{deer}, true, {}, {}));
		EXPECT_NE(std::ranges::find(seen, "Activity: Grazing"), seen.end());

		const std::vector<std::string> unseen =
			activity(adaptAnimal(world, assets::AssetRegistry::Get(), AnimalSelection{deer}, false, {}, {}));
		EXPECT_NE(std::ranges::find(unseen, "Activity: Out of sight"), unseen.end());
		EXPECT_TRUE(std::ranges::none_of(unseen, [](const std::string& line) { return line.find("Grazing") != std::string::npos; }))
			<< "the task's reason is hidden";
	}

} // namespace world_sim
