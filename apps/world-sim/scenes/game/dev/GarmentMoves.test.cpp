#include "scenes/game/dev/GarmentMoves.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/UniqueItem.h>
#include <ecs/systems/AIDecisionSystem.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <cstdint>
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
			ecs::dressIn(world, colonist, ecs::WornLooks{{{.defName = "Shirt", .colors = {{0.2F, 0.4F, 0.6F, 1.0F}, {0.1F, 0.2F, 0.3F, 1.0F}}}}});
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

	TEST_F(GarmentMovesTest, AShirtTakenOffSomebodyElseIsTheirsNoMore) {
		const ecs::EntityID other = world.createEntity();
		world.addComponent<ecs::Colonist>(other, ecs::Colonist{"Bo"});
		world.addComponent<ecs::Inventory>(other, ecs::Inventory::createForColonist());
		EXPECT_EQ(wearGarmentItem(world, other, shirt), "");
		EXPECT_TRUE(carried().worn.empty());
		EXPECT_EQ(ecs::wornItems(*world.getComponent<ecs::Inventory>(other)), std::vector<ecs::EntityID>{shirt});
		EXPECT_EQ(ecs::ownerOf(world, shirt), other);
		EXPECT_TRUE(ecs::uniqueItemFaults(world).empty());
	}

	// Colonists' storage work reads the storage container list, which is told of a garment put in or taken out.
	TEST_F(GarmentMovesTest, TheStorageContainerListFollowsAGarmentInAndOut) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		world.registerSystem<ecs::AIDecisionSystem>(registry, assets::RecipeRegistry::Get(), 7U);
		const ecs::EntityID box = container("StorageBox");
		const auto			point = ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F});
		ecs::setPosition(world, box, point);
		const std::uint32_t boxDef = registry.getDefNameId("StorageBox");
		world.addComponent<ecs::Memory>(colonist).rememberWorldEntity(point, boxDef, registry.getCapabilityMask(boxDef));
		ecs::joinColony(world, colonist);
		const auto listedShirts = [&] {
			std::uint64_t stamp = 0;
			std::uint32_t shirts = 0;
			for (const queries::KnownStorageContainer& known : world.getSystem<ecs::AIDecisionSystem>().storageContainers(stamp)) {
				shirts += known.storageContainer == box && known.item == registry.getDefNameId("Shirt") ? known.quantity : 0U;
			}
			return shirts;
		};
		EXPECT_EQ(listedShirts(), 0U);
		EXPECT_EQ(stowGarmentItem(world, shirt, box), "");
		EXPECT_EQ(listedShirts(), 1U);
		EXPECT_EQ(wearGarmentItem(world, colonist, shirt), "");
		EXPECT_EQ(listedShirts(), 0U);
	}

	TEST_F(GarmentMovesTest, AMoveThatCannotBeSaysWhy) {
		EXPECT_EQ(wearGarmentItem(world, colonist, shirt), "they have #" + std::to_string(shirt) + " on");
		EXPECT_EQ(stowGarmentItem(world, colonist, colonist), "#" + std::to_string(colonist) + " is no garment");
		EXPECT_EQ(stowGarmentItem(world, shirt, shirt), "#" + std::to_string(shirt) + " is no colonist or storage container");
		EXPECT_EQ(stowGarmentItem(world, shirt, container("Shelf")), "item 'Shirt' is not something a Shelf holds");
		ecs::Goods		  onItsWay = ecs::makeGoods(world, "Boots", 1);
		const std::string boots = "#" + std::to_string(onItsWay.uniqueItems().front());
		EXPECT_EQ(wearGarmentItem(world, colonist, onItsWay.uniqueItems().front()), boots + " is not worn, in a pack, or in a storage container");
		carried().rightHand = ecs::stackFrom(onItsWay, 1);
		EXPECT_EQ(stowGarmentItem(world, carried().rightHand->uniqueItem, colonist), boots + " is not worn, in a pack, or in a storage container");
		EXPECT_EQ(ecs::wornItems(carried()), std::vector<ecs::EntityID>{shirt});
	}

} // namespace world_sim::test
