#include "Wearing.h"

#include "InventoryMass.h"
#include "ItemCounts.test.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/UniqueItem.h"

#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace ecs::test {

	class WearingTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / "garments").string(), assets::AssetChecks::Authoring);
			ASSERT_NE(registry.getDefinition("Shirt"), nullptr);
			followDestroyedHoldersAndOwners(world);
			ada = colonistNamed("Ada");
		}

		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		EntityID colonistNamed(const std::string& name) {
			const EntityID colonist = world.createEntity();
			world.addComponent<Colonist>(colonist, Colonist{name});
			world.addComponent<Inventory>(colonist, Inventory::createForColonist());
			return colonist;
		}

		Inventory& of(EntityID holder) { return *world.getComponent<Inventory>(holder); }

		/// A new garment put on `colonist`, which clashes with nothing they wear: its id.
		EntityID puttingOn(EntityID colonist, const std::string& defName) {
			Goods		   garment = makeGoods(world, defName, 1);
			const EntityID item = garment.uniqueItems().front();
			EXPECT_TRUE(putOn(world, colonist, std::move(garment)).empty()) << defName;
			return item;
		}

		void expectNoFaults() { EXPECT_TRUE(uniqueItemFaults(world).empty()) << ::testing::PrintToString(uniqueItemFaults(world)); }

		World	 world;
		EntityID ada = kInvalidEntity;
	};

	// The rules are the assets library's (FigureGarments.test.cpp); this is that each garment is itself on the way.
	TEST_F(WearingTest, WhatClashesComesOffAndIsTheSameGarment) {
		const EntityID shirt = puttingOn(ada, "Shirt");
		const EntityID coat = puttingOn(ada, "LongCoat");
		const EntityID trousers = puttingOn(ada, "Trousers");
		EXPECT_EQ(wornItems(of(ada)), (std::vector<EntityID>{shirt, trousers, coat})) << "innermost first";
		EXPECT_EQ(ownerOf(world, coat), ada) << "theirs once it is on";

		Goods			   jacket = makeGoods(world, "PaddedJacket", 1);
		const EntityID	   jacketItem = jacket.uniqueItems().front();
		std::vector<Goods> off = putOn(world, ada, std::move(jacket));
		ASSERT_EQ(off.size(), 1U);
		ASSERT_EQ(off[0].uniqueItems().size(), 1U);
		EXPECT_EQ(off[0].uniqueItems()[0], coat);
		EXPECT_EQ(ownerOf(world, coat), ada) << "still theirs";
		EXPECT_EQ(wornItems(of(ada)), (std::vector<EntityID>{shirt, trousers, jacketItem}));
		EXPECT_TRUE(of(ada).addItem(std::move(off[0])).empty());
		expectNoFaults();
	}

	// The same shirt, by its id and its colours, on, in the pack, in a storage container, and on somebody else.
	TEST_F(WearingTest, AGarmentKeepsItsIdAndColoursWhereverItGoes) {
		const cedar::Color main = *assets::parseRgbHexColor("#224466");
		const cedar::Color trim = *assets::parseRgbHexColor("#112233");
		const Worn		   looks{{{.defName = "Shirt", .colors = {main, trim}}, {.defName = "Boots", .colors = {main}}}};
		dressIn(world, ada, looks);
		EXPECT_EQ(wornLooks(world, of(ada)), looks);
		const EntityID shirt = wornItems(of(ada)).front();
		const EntityID boots = wornItems(of(ada)).back();
		const auto	   sameShirt = [&](const std::vector<ItemStack>& stacks) {
			ASSERT_EQ(stacks.size(), 1U);
			EXPECT_EQ(stacks[0].uniqueItem, shirt);
			EXPECT_EQ((Worn{{{.defName = stacks[0].defName, .colors = garmentColors(world, stacks[0].uniqueItem)}}}), (Worn{{looks.garments[0]}}));
			expectNoFaults();
		};

		EXPECT_TRUE(of(ada).addItem(takeOff(world, ada, shirt)).empty());
		EXPECT_EQ(wornItems(of(ada)), std::vector<EntityID>{boots});
		sameShirt(of(ada).items);

		const EntityID box = world.createEntity();
		world.addComponent<Inventory>(box, Inventory::createForStorage());
		EXPECT_TRUE(of(box).addItem(of(ada).takeFromSlot(0, 1)).empty());
		sameShirt(of(box).items);

		const EntityID bob = colonistNamed("Bob");
		EXPECT_TRUE(putOn(world, bob, of(box).takeFromSlot(0, 1)).empty());
		sameShirt(of(bob).worn);
		EXPECT_EQ(ownerOf(world, shirt), bob);
	}

	TEST_F(WearingTest, WhatIsWornIsNotCarried) {
		const float capacity = of(ada).carryCapacityKg;
		for (const char* garment : {"Shirt", "Trousers", "Boots", "Breastplate", "Helmet", "Backpack"}) {
			puttingOn(ada, garment);
		}
		const Inventory& inventory = of(ada);
		EXPECT_FLOAT_EQ(carriedCargoMassKg(inventory, assets::AssetRegistry::Get()), 0.0F);
		EXPECT_FLOAT_EQ(inventory.carryCapacityKg, capacity);
		EXPECT_EQ(inventory.freeSlots(), inventory.maxCapacity);
		EXPECT_EQ(inventory.freeHandCount(), 2);
		EXPECT_FALSE(inventory.hasItem("Shirt"));
		EXPECT_TRUE(inventory.isCompletelyEmpty());
	}

	TEST_F(WearingTest, WhatIsWornEndsWithItsWearerAndHasFaultsLikeAnyOtherItem) {
		const EntityID shirt = puttingOn(ada, "Shirt");
		of(ada).items.push_back(of(ada).worn.front());
		ASSERT_EQ(uniqueItemFaults(world).size(), 1U) << "worn and in the pack";
		of(ada).items.clear();
		expectNoFaults();
		world.destroyEntity(ada);
		EXPECT_FALSE(world.isAlive(shirt));
		expectNoFaults();
	}

	TEST_F(WearingTest, WhatCannotBeWornComesBackAndNothingComesOffTwice) {
		assets::AssetDefinition axe;
		axe.defName = "Axe";
		axe.itemProperties = assets::ItemProperties{.stackSize = 1};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
		Goods			   tool = makeGoods(world, "Axe", 1);
		const EntityID	   item = tool.uniqueItems().front();
		std::vector<Goods> back = putOn(world, ada, std::move(tool));
		ASSERT_EQ(back.size(), 1U);
		EXPECT_EQ(back[0].uniqueItems().front(), item);
		EXPECT_EQ(ownerOf(world, item), kInvalidEntity);
		spend(world, std::move(back[0]));

		const EntityID shirt = puttingOn(ada, "Shirt");
		spend(world, takeOff(world, ada, shirt));
		EXPECT_TRUE(takeOff(world, ada, shirt).empty());
		EXPECT_TRUE(of(ada).worn.empty());
	}

	// What a figure and the Gear tab keep is remade only when this is false.
	TEST_F(WearingTest, WearsOnlyTellsEveryChange) {
		std::vector<EntityID> kept = wornItems(of(ada));
		EXPECT_TRUE(wearsOnly(of(ada), kept));
		const EntityID shirt = puttingOn(ada, "Shirt");
		EXPECT_FALSE(wearsOnly(of(ada), kept));
		kept = wornItems(of(ada));
		EXPECT_TRUE(wearsOnly(of(ada), kept));
		std::vector<Goods> off = putOn(world, ada, makeGoods(world, "Shirt", 1));
		EXPECT_FALSE(wearsOnly(of(ada), kept)) << "another shirt";
		EXPECT_EQ(off[0].uniqueItems().front(), shirt);
		spend(world, std::move(off[0]));
	}

} // namespace ecs::test
