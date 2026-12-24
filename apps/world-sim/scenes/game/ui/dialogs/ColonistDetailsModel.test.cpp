// The dossier's Bio tendency rows: which readings are named, their order, and how each says how often he picked it lately.
// And who the Equipped tab's figure is, what the Inventory tab has of what he carries, and when a change refreshes them.

#include "ColonistDetailsModel.h"

#include <assets/AssetRegistry.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/TraitRegistry.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/ThoughtTesting.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Body.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ChainWiring.test.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace world_sim::test {

	namespace {
		using Reading = ecs::AIDecisionSystem::AffinityReading;

		const std::string kBehavior = "human/test";
		const std::string kHoards = "Hoards";
		const std::string kMopes = "Mopes";
		const std::string kVents = "Vents";
		const std::string kSnipes = "Snipes";

		Reading named(const std::string& tendency, float affinity, uint32_t picks) {
			return {.behavior = &kBehavior, .affinity = affinity, .baseline = 1.0F, .tendency = &tendency, .recentPicks = picks};
		}
	} // namespace

	// No picks in the last 15 days says nothing, one says "once", more say how many.
	TEST(ColonistDetailsModelTest, ATendencySaysHowOftenHePickedItInTheLastFifteenDays) {
		const std::vector<TendencyLine> lines =
			ColonistDetailsModel::tendencyLinesOf({named(kHoards, 2.4F, 0), named(kMopes, 2.3F, 1), named(kVents, 2.2F, 2)});
		EXPECT_EQ(
			lines,
			(std::vector<TendencyLine>{
				{.name = "Hoards", .earned = ""},
				{.name = "Mopes", .earned = "once in the last 15 days"},
				{.name = "Vents", .earned = "2 times in the last 15 days"},
			})
		);
	}

	// A reading with no tendency name is no row; the rest go higher affinity first, equal ones in the readings' order.
	TEST(ColonistDetailsModelTest, OnlyNamedReadingsAreRowsStrongestFirstAndEqualOnesInOrder) {
		Reading unnamed = named(kHoards, 2.9F, 3);
		unnamed.tendency = nullptr;
		const std::vector<TendencyLine> lines =
			ColonistDetailsModel::tendencyLinesOf({named(kMopes, 2.05F, 7), unnamed, named(kVents, 2.6F, 4), named(kSnipes, 2.05F, 7)});
		ASSERT_EQ(lines.size(), 3U) << "the unnamed reading is dropped";
		EXPECT_EQ(lines[0].name, "Vents");
		EXPECT_EQ(lines[1].name, "Mopes") << "equal to Snipes, and before it in the readings";
		EXPECT_EQ(lines[2].name, "Snipes");
	}

	class ColonistDetailsBelongingsTest : public ::testing::Test {
	  protected:
		using UpdateType = ColonistDetailsModel::UpdateType;

		void SetUp() override {
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(ecs::testing::repoHuman(), "mood.xml"));
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			world.registerSystem<ecs::ThoughtSystem>(rules.types, 7U);
			world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), 7U);
			colonist = world.createEntity();
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
			world.addComponent<ecs::Mood>(colonist);
			world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
			world.addComponent<ecs::Appearance>(colonist, ecs::Appearance{"Human"});
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			for (const char* folder : {"garments", "materials"}) {
				registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / folder).string(), assets::AssetChecks::Authoring);
			}
			ASSERT_NE(registry.getDefinition("Backpack"), nullptr);
		}

		ecs::Inventory& givenAnInventory() { return world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist()); }

		/// Takes off all the colonist has on and puts on one new garment of each name.
		void dressAgainIn(const std::vector<std::string>& garments) {
			for (const ecs::EntityID garment : ecs::wornItems(*world.getComponent<ecs::Inventory>(colonist))) {
				ecs::spend(world, ecs::takeOff(world, colonist, garment));
			}
			for (const std::string& garment : garments) {
				ASSERT_TRUE(ecs::putOn(world, colonist, ecs::makeGoods(world, garment, 1)).empty()) << garment;
			}
		}

		void TearDown() override {
			assets::MoodConfig::Get().clear();
			assets::AssetRegistry::Get().clear();
		}

		UpdateType refresh() { return model.refresh(world, colonist, 0.0F); }

		ecs::testing::TestThoughtTypes rules{""};
		assets::TraitRegistry	   traits;
		ColonistDetailsModel	   model{traits};
		ecs::World				   world;
		ecs::EntityID			   colonist{};
	};

	// The task line of a colonist on a need's chain names the need; one searching for its source reads the search's own text.
	TEST_F(ColonistDetailsBelongingsTest, ASearchForANeedsSourceIsNotATripToTheNeed) {
		ecs::Task task;
		ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "common/wander"));
		task.chain.entryKind = ecs::ChainEntryKind::Need;
		task.chain.needs = ecs::testing::shippedNeeds().bitOf("thirst");
		task.state = ecs::TaskState::Moving;
		task.reason = "Looking for food or water";
		world.addComponent<ecs::Task>(colonist, std::move(task));
		refresh();
		EXPECT_EQ(model.bio().currentTask, "Going to Thirst");
		const assets::IdleRow row;
		world.getComponent<ecs::Task>(colonist)->chain.idleRow = &row;
		refresh();
		EXPECT_EQ(model.bio().currentTask, "Looking for food or water");
	}

	TEST_F(ColonistDetailsBelongingsTest, ThePersonIsHisOwnBodyAndClothesAndTheDefsWithNone) {
		EXPECT_EQ(refresh(), UpdateType::Structure);
		EXPECT_EQ(model.equipped().person, (EquippedPerson{.defName = "Human", .body = std::nullopt, .worn = std::nullopt}));

		const ecs::Body body{.height = 1.6F, .girth = 0.8F, .skin = 2, .hairColor = 1, .hairStyle = "Bob"};
		const ecs::WornLooks worn{{{.defName = "Shirt", .material = "BlueDenim"}, {.defName = "LongCoat", .material = "BrownWool"}}};
		world.addComponent<ecs::Body>(colonist, body);
		givenAnInventory();
		ecs::dressIn(world, colonist, worn);
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.equipped().person, (EquippedPerson{.defName = "Human", .body = body, .worn = worn}));
		EXPECT_EQ(model.equipped().worn, (std::vector<ItemName>{{"Long Coat, Brown Wool", ""}, {"Shirt, Blue Denim", ""}})) << "outermost first";
		EXPECT_TRUE(model.inventory().packStacks.empty()) << "and not in the pack";
		EXPECT_FLOAT_EQ(model.inventory().carriedKg, 0.0F) << "nor in what is carried";
	}

	// What covers the back is over the pack and nowhere else, a pack or not, and goes when his clothes do.
	TEST_F(ColonistDetailsBelongingsTest, WhatIsWornOnTheBackHeadsThePackAndIsNotInTheWornList) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		givenAnInventory();
		dressAgainIn({"Shirt"});
		refresh();
		EXPECT_FALSE(model.inventory().back.has_value());

		dressAgainIn({"Backpack", "Shirt", "Boots"});
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.inventory().back, (ItemName{"Backpack", ""}));
		EXPECT_EQ(model.equipped().worn, (std::vector<ItemName>{{"Boots", ""}, {"Shirt", ""}}));
		EXPECT_EQ(refresh(), UpdateType::None);
		EXPECT_EQ(model.inventory().back, (ItemName{"Backpack", ""})) << "still there";

		dressAgainIn({"Shirt", "Boots"});
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_FALSE(model.inventory().back.has_value());

		const test_support::TempFolder folder("worn-cape");
		std::filesystem::create_directories(folder.path() / "Cape");
		std::ofstream(folder.path() / "Cape" / "Cape.xml") <<
			R"(<AssetDefinitions><AssetDef><defName>Cape</defName><label>Cape</label><assetType>garment</assetType>
			<category>Clothing</category><item><stackSize>1</stackSize><mass>1</mass></item>
			<garment fits="Human" wornIn="Neck" onBack="true" materialGroup="cloth"><color name="main"/>
			<piece bone="torso" from="0" to="1" standOff="0.01"/></garment></AssetDef></AssetDefinitions>)";
		registry.loadDefinitionsFromFolder(folder.path().string(), assets::AssetChecks::Authoring);
		ASSERT_NE(registry.getDefinition("Cape"), nullptr);
		ASSERT_NE(registry.getDefinition("Cape")->garment, nullptr);
		dressAgainIn({"Shirt", "Cape"});
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.inventory().back, (ItemName{"Cape", ""}));
		EXPECT_EQ(model.equipped().worn, (std::vector<ItemName>{{"Shirt", ""}}));
	}

	// Three coats are three rows, each with its cloth and, for somebody else's alone, whose it is, and so are berries that
	// fill a slot and start another.
	TEST_F(ColonistDetailsBelongingsTest, EachUniqueItemIsARowOfItsOwn) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		for (const auto& [name, label, stackSize] : {std::tuple{"Leather", "Leather", 40U}, std::tuple{"Berry", "Berry", 2U}}) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.label = label;
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = stackSize;
			registry.registerTestDefinition(std::move(definition));
		}
		ecs::Goods coats = ecs::makeGoods(world, "LongCoat", 1, "Leather");
		ecs::setOwner(world, coats.uniqueItems().front(), colonist);
		const ecs::EntityID bob = world.createEntity();
		world.addComponent<ecs::Colonist>(bob, ecs::Colonist{"Bob"});
		ecs::Goods bobs = ecs::makeGoods(world, "LongCoat", 1, "Leather");
		ecs::setOwner(world, bobs.uniqueItems().front(), bob);
		coats.join(std::move(bobs));
		coats.join(ecs::makeGoods(world, "LongCoat", 1));
		ecs::Inventory& inventory = givenAnInventory();
		ASSERT_TRUE(inventory.addItem(std::move(coats)).empty());
		ASSERT_EQ(addItem(inventory, "Berry", 3), 3U);

		refresh();
		std::vector<std::string> rows;
		for (const CarriedItem& item : model.inventory().packStacks) {
			rows.push_back(item.name.kind + item.name.owner + " x" + std::to_string(item.quantity));
		}
		EXPECT_EQ(rows, (std::vector<std::string>{"Long Coat, Leather x1", "Long Coat, Leather(Bob's) x1", "Long Coat x1", "Berry x2", "Berry x1"}));
	}

	// The slots are the inventory's own, the weight is everything in the hands, on the belt, and in the pack, and a thing
	// that takes both hands is there once.
	TEST_F(ColonistDetailsBelongingsTest, TheInventoryHasTheHandsTheBeltThePackAndTheWeightOfAll) {
		refresh();
		EXPECT_EQ(model.inventory(), InventoryData{}) << "no inventory";
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		for (const auto& [name, hands, stackSize, massKg] :
			 {std::tuple{"Log", 2, 40U, 3.0F}, std::tuple{"Axe", 1, 1U, 2.0F}, std::tuple{"Berry", 1, 20U, 0.1F}}) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.label = name;
			definition.handsRequired = static_cast<uint8_t>(hands);
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = stackSize;
			definition.itemProperties->massKg = massKg;
			registry.registerTestDefinition(std::move(definition));
		}
		ecs::Inventory& inventory = givenAnInventory();
		inventory.maxCapacity = 7;
		inventory.carryCapacityKg = 25.0F;
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.inventory(), (InventoryData{.beltSlots = inventory.belt.size(), .packSlots = 7, .capacityKg = 25.0F}));

		inventory.leftHand = ecs::stackOf(world, "Axe");
		inventory.rightHand = ecs::ItemStack{.defName = "Berry", .quantity = 5};
		ASSERT_TRUE(ecs::stowToBelt(world, inventory, "Axe"));
		ASSERT_EQ(addItem(inventory, "Berry", 10), 10U);
		EXPECT_EQ(refresh(), UpdateType::Values);
		const CarriedItem axe{.name = {.kind = "Axe"}, .quantity = 1, .totalKg = 2.0F};
		EXPECT_EQ(model.inventory().leftHand, axe);
		EXPECT_EQ(model.inventory().rightHand, (CarriedItem{.name = {.kind = "Berry"}, .quantity = 5, .totalKg = 0.5F}));
		EXPECT_FALSE(model.inventory().bothHands);
		EXPECT_EQ(model.inventory().beltTools, std::vector<CarriedItem>{axe});
		ASSERT_EQ(model.inventory().packStacks.size(), 1U);
		EXPECT_FLOAT_EQ(model.inventory().packStacks[0].totalKg, 1.0F);
		EXPECT_FLOAT_EQ(model.inventory().carriedKg, 5.5F);
		EXPECT_EQ(refresh(), UpdateType::None);

		ASSERT_EQ(addItem(inventory, "Berry", 1), 1U);
		EXPECT_EQ(refresh(), UpdateType::Values) << "a stack that only grew";

		ecs::spend(world, inventory.putDown());
		inventory.leftHand = ecs::ItemStack{.defName = "Log", .quantity = 4};
		inventory.rightHand = inventory.leftHand;
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_TRUE(model.inventory().bothHands);
		EXPECT_EQ(model.inventory().leftHand, (CarriedItem{.name = {.kind = "Log"}, .quantity = 4, .totalKg = 12.0F}));
		EXPECT_FALSE(model.inventory().rightHand.has_value());
		EXPECT_FLOAT_EQ(model.inventory().carriedKg, 15.1F);
	}

	// The hands' stack doesn't say which crate it is, so whose it is comes from the crate.
	TEST_F(ColonistDetailsBelongingsTest, ACrateInTheHandsNamesItsOwnerWhenThatIsSomebodyElse) {
		assets::AssetDefinition bed;
		bed.defName = "Bed";
		bed.label = "Bed";
		bed.handsRequired = 2;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bed));
		const ecs::EntityID crate = world.createEntity();
		const ecs::EntityID bob = world.createEntity();
		world.addComponent<ecs::Colonist>(bob, ecs::Colonist{"Bob"});
		ecs::setOwner(world, crate, bob);
		ecs::Inventory& inventory = givenAnInventory();
		inventory.leftHand = ecs::ItemStack{.defName = "Bed", .quantity = 1};
		inventory.rightHand = inventory.leftHand;
		inventory.carryingPackagedEntity = crate;
		refresh();
		ASSERT_TRUE(model.inventory().leftHand.has_value());
		EXPECT_EQ(model.inventory().leftHand->name, (ItemName{"Bed", "(Bob's)"}));

		ecs::setOwner(world, crate, colonist);
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.inventory().leftHand->name, (ItemName{"Bed", ""}));
	}

	TEST_F(ColonistDetailsBelongingsTest, AChangeOfClothOrOwnerAloneRefreshesTheTab) {
		givenAnInventory();
		dressAgainIn({"Shirt"});
		EXPECT_EQ(refresh(), UpdateType::Structure);
		EXPECT_EQ(refresh(), UpdateType::None);

		dressAgainIn({});
		ecs::dressIn(world, colonist, ecs::WornLooks{{{.defName = "Shirt", .material = "RustLinen"}}});
		EXPECT_EQ(refresh(), UpdateType::Values);
		ASSERT_TRUE(model.equipped().person.worn.has_value());
		EXPECT_EQ(model.equipped().person.worn->garments[0].material, "RustLinen");
		EXPECT_EQ(refresh(), UpdateType::None);

		EXPECT_EQ(model.equipped().worn.front(), (ItemName{"Shirt, Rust Linen", ""}));
		const ecs::EntityID bob = world.createEntity();
		world.addComponent<ecs::Colonist>(bob, ecs::Colonist{"Bob"});
		ecs::setOwner(world, ecs::wornItems(*world.getComponent<ecs::Inventory>(colonist)).front(), bob);
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.equipped().worn.front(), (ItemName{"Shirt, Rust Linen", "(Bob's)"}));
	}

} // namespace world_sim::test
