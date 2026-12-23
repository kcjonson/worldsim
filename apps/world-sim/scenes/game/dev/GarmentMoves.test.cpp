#include "scenes/game/dev/GarmentMoves.h"

#include <assets/AssetRegistry.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/UniqueItem.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <string>
#include <utility>
#include <vector>

namespace world_sim::test {

	class GarmentMovesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			for (const char* folder : {"garments", "storage"}) {
				registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / folder).string(), assets::AssetChecks::Authoring);
			}
			colonist = world.createEntity();
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{"Ada"});
			world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
			ecs::dressIn(world, colonist, ecs::Worn{{{.defName = "Shirt", .colors = {{0.2F, 0.4F, 0.6F, 1.0F}, {0.1F, 0.2F, 0.3F, 1.0F}}}}});
			shirt = carried().worn.front().uniqueItem;
		}

		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		ecs::EntityID container(const std::string& defName) {
			const ecs::EntityID made = world.createEntity();
			world.addComponent<ecs::Appearance>(made, ecs::Appearance{defName});
			world.addComponent<ecs::Inventory>(made, ecs::Inventory::createForStorage());
			world.addComponent<ecs::StorageConfiguration>(made);
			return made;
		}

		ecs::Inventory& carried() { return *world.getComponent<ecs::Inventory>(colonist); }

		ecs::World	  world;
		ecs::EntityID colonist = ecs::kInvalidEntity;
		ecs::EntityID shirt = ecs::kInvalidEntity;
	};

	TEST_F(GarmentMovesTest, OneShirtGoesToThePackTheBoxAndBackOn) {
		const ecs::EntityID box = container("StorageBox");
		EXPECT_EQ(stowGarmentItem(world, shirt, colonist), "");
		EXPECT_TRUE(carried().worn.empty());
		ASSERT_EQ(carried().items.size(), 1U);
		EXPECT_EQ(carried().items[0].uniqueItem, shirt);

		EXPECT_EQ(stowGarmentItem(world, shirt, box), "");
		EXPECT_TRUE(carried().items.empty());
		ASSERT_EQ(world.getComponent<ecs::Inventory>(box)->items.size(), 1U);
		EXPECT_EQ(world.getComponent<ecs::Inventory>(box)->items[0].uniqueItem, shirt);

		EXPECT_EQ(wearGarmentItem(world, colonist, shirt), "");
		EXPECT_EQ(ecs::wornItems(carried()), std::vector<ecs::EntityID>{shirt});
		EXPECT_FLOAT_EQ(ecs::garmentColors(world, shirt).at(0).b, 0.6F);
		EXPECT_TRUE(ecs::uniqueItemFaults(world).empty());
	}

	TEST_F(GarmentMovesTest, WhatComesOffGoesInThePackOrNothingMoves) {
		ASSERT_EQ(addItem(world, carried(), "Shirt", 1), 1U);
		const ecs::EntityID other = carried().items[0].uniqueItem;
		ASSERT_EQ(addItem(world, carried(), "Boots", carried().freeSlots()), carried().maxCapacity - 1U);
		EXPECT_EQ(wearGarmentItem(world, colonist, other), "") << "the one put on leaves its slot to the one that comes off";
		EXPECT_EQ(ecs::wornItems(carried()), std::vector<ecs::EntityID>{other});

		const ecs::EntityID box = container("StorageBox");
		ASSERT_EQ(addItem(world, *world.getComponent<ecs::Inventory>(box), "Shirt", 1), 1U);
		const ecs::EntityID stored = world.getComponent<ecs::Inventory>(box)->items[0].uniqueItem;
		EXPECT_EQ(wearGarmentItem(world, colonist, stored), "their pack has no room for what comes off");
		EXPECT_EQ(stowGarmentItem(world, stored, colonist), "no room for more Shirt");
		EXPECT_EQ(world.getComponent<ecs::Inventory>(box)->items[0].uniqueItem, stored);
		EXPECT_EQ(ecs::wornItems(carried()), std::vector<ecs::EntityID>{other});
		EXPECT_TRUE(ecs::uniqueItemFaults(world).empty());
	}

	TEST_F(GarmentMovesTest, AMoveThatCannotBeSaysWhy) {
		EXPECT_EQ(wearGarmentItem(world, colonist, shirt), "they have #" + std::to_string(shirt) + " on");
		EXPECT_EQ(stowGarmentItem(world, colonist, colonist), "#" + std::to_string(colonist) + " is no garment");
		EXPECT_EQ(stowGarmentItem(world, shirt, shirt), "#" + std::to_string(shirt) + " is no colonist or storage container");
		EXPECT_EQ(stowGarmentItem(world, shirt, container("Shelf")), "item 'Shirt' is not something a Shelf holds");
		EXPECT_EQ(ecs::wornItems(carried()), std::vector<ecs::EntityID>{shirt});
	}

} // namespace world_sim::test
