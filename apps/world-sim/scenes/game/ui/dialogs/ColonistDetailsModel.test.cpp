// The dossier's Bio tendency rows: which readings are named, their order, and how each says how often he picked it lately.
// And who the Gear tab's figure is, and when a change in him refreshes it.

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

	class ColonistDetailsGearTest : public ::testing::Test {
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
	TEST_F(ColonistDetailsGearTest, ASearchForANeedsSourceIsNotATripToTheNeed) {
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

	TEST_F(ColonistDetailsGearTest, ThePersonIsHisOwnBodyAndClothesAndTheDefsWithNone) {
		EXPECT_EQ(refresh(), UpdateType::Structure);
		EXPECT_EQ(model.gear().person, (GearPerson{.defName = "Human", .body = std::nullopt, .worn = std::nullopt}));

		const ecs::Body body{.height = 1.6F, .girth = 0.8F, .skin = 2, .hairColor = 1, .hairStyle = "Bob"};
		const ecs::WornLooks worn{{{.defName = "Shirt", .material = "BlueDenim"}, {.defName = "LongCoat", .material = "BrownWool"}}};
		world.addComponent<ecs::Body>(colonist, body);
		givenAnInventory();
		ecs::dressIn(world, colonist, worn);
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.gear().person, (GearPerson{.defName = "Human", .body = body, .worn = worn}));
		EXPECT_EQ(model.gear().worn, (std::vector<ItemName>{{"Long Coat, Brown Wool", "(Ada's)"}, {"Shirt, Blue Denim", "(Ada's)"}})) << "outermost first";
		EXPECT_TRUE(model.gear().items.empty()) << "and not in the pack";
		EXPECT_FLOAT_EQ(model.gear().totalKg, 0.0F) << "nor in what is carried";
	}

	// What covers the back is in its slot and nowhere else, a pack or not, and goes when his clothes do.
	TEST_F(ColonistDetailsGearTest, WhatIsWornOnTheBackIsInItsSlotAndNotInTheList) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		givenAnInventory();
		dressAgainIn({"Shirt"});
		refresh();
		EXPECT_FALSE(model.gear().back.has_value());

		dressAgainIn({"Backpack", "Shirt", "Boots"});
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.gear().back, (ItemName{"Backpack", "(Ada's)"}));
		EXPECT_EQ(model.gear().worn, (std::vector<ItemName>{{"Boots", "(Ada's)"}, {"Shirt", "(Ada's)"}}));
		EXPECT_EQ(refresh(), UpdateType::None);
		EXPECT_EQ(model.gear().back, (ItemName{"Backpack", "(Ada's)"})) << "still there";

		dressAgainIn({"Shirt", "Boots"});
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_FALSE(model.gear().back.has_value());

		const test_support::TempFolder folder("gear-cape");
		std::filesystem::create_directories(folder.path() / "Cape");
		std::ofstream(folder.path() / "Cape" / "Cape.xml") <<
			R"(<AssetDefinitions><AssetDef><defName>Cape</defName><label>Cape</label><assetType>garment</assetType>
			<category>Clothing</category><item><stackSize>1</stackSize><mass>1</mass></item>
			<garment fits="Human" kind="cape" places="neck back" layer="Over" materialGroup="cloth"><color name="main"/>
			<piece bone="torso" from="0" to="1" standOff="0.01"/></garment></AssetDef></AssetDefinitions>)";
		registry.loadDefinitionsFromFolder(folder.path().string(), assets::AssetChecks::Authoring);
		ASSERT_NE(registry.getDefinition("Cape"), nullptr);
		ASSERT_NE(registry.getDefinition("Cape")->garment, nullptr);
		dressAgainIn({"Shirt", "Cape"});
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.gear().back, (ItemName{"Cape", "(Ada's)"}));
		EXPECT_EQ(model.gear().worn, (std::vector<ItemName>{{"Shirt", "(Ada's)"}}));
	}

	// Two coats are two rows, each with its cloth and whose it is, beside one row for all the berries.
	TEST_F(ColonistDetailsGearTest, EachUniqueItemIsARowOfItsOwn) {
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
		coats.join(ecs::makeGoods(world, "LongCoat", 1));
		ecs::Inventory& inventory = givenAnInventory();
		ASSERT_TRUE(inventory.addItem(std::move(coats)).empty());
		ASSERT_EQ(addItem(inventory, "Berry", 3), 3U);

		refresh();
		std::vector<std::string> rows;
		for (const GearItem& item : model.gear().items) {
			rows.push_back(item.name.kind + item.name.owner + " x" + std::to_string(item.quantity));
		}
		EXPECT_EQ(rows, (std::vector<std::string>{"Long Coat, Leather(Ada's) x1", "Long Coat x1", "Berry x3"}));
	}

	TEST_F(ColonistDetailsGearTest, AChangeOfClothOrOwnerAloneRefreshesTheTab) {
		givenAnInventory();
		dressAgainIn({"Shirt"});
		EXPECT_EQ(refresh(), UpdateType::Structure);
		EXPECT_EQ(refresh(), UpdateType::None);

		dressAgainIn({});
		ecs::dressIn(world, colonist, ecs::WornLooks{{{.defName = "Shirt", .material = "RustLinen"}}});
		EXPECT_EQ(refresh(), UpdateType::Values);
		ASSERT_TRUE(model.gear().person.worn.has_value());
		EXPECT_EQ(model.gear().person.worn->garments[0].material, "RustLinen");
		EXPECT_EQ(refresh(), UpdateType::None);

		EXPECT_EQ(model.gear().worn.front(), (ItemName{"Shirt, Rust Linen", "(Ada's)"}));
		ecs::setOwner(world, ecs::wornItems(*world.getComponent<ecs::Inventory>(colonist)).front(), ecs::kInvalidEntity);
		EXPECT_EQ(refresh(), UpdateType::Values);
		EXPECT_EQ(model.gear().worn.front(), (ItemName{"Shirt, Rust Linen", ""}));
	}

} // namespace world_sim::test
