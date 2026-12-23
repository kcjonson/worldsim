#include "Goods.h"

#include "InventoryMass.h"
#include "World.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"

#include <gtest/gtest.h>

#include <utility>

namespace ecs::test {

	TEST(GoodsTest, SplitAndJoinKeepEveryUnit) {
		World world;
		Goods wood = makeGoods(world, "Wood", 10);
		Goods some = wood.split(4);
		EXPECT_EQ(wood.quantity(), 6U);
		EXPECT_EQ(some.quantity(), 4U);
		EXPECT_EQ(some.defName(), "Wood");
		Goods rest = wood.split(99);
		EXPECT_TRUE(wood.empty());
		EXPECT_EQ(rest.quantity(), 6U) << "no more than there were";
		rest.join(std::move(some));
		EXPECT_EQ(rest.quantity(), 10U);
		EXPECT_EQ(spend(world, std::move(rest)), 10U);
	}

	TEST(GoodsTest, MovingLeavesTheSourceEmpty) {
		World world;
		Goods wood = makeGoods(world, "Wood", 3);
		Goods moved = std::move(wood);
		EXPECT_EQ(moved.quantity(), 3U);
		wood = std::move(moved);
		EXPECT_EQ(wood.quantity(), 3U);
		EXPECT_TRUE(moved.empty());
		EXPECT_EQ(spend(world, std::move(wood)), 3U);
	}

#ifndef NDEBUG
	TEST(GoodsDeathTest, LosingUnitsAsserts) {
		World world;
		EXPECT_DEATH({ const Goods lost = makeGoods(world, "Wood", 1); }, "");
	}
#endif

	// Every place a colonist has, one after another: the units come out as they went in.
	TEST(GoodsTest, UnitsGoFromPlaceToPlaceWithoutLoss) {
		auto& registry = assets::AssetRegistry::Get();
		registry.clearDefinitions();
		assets::AssetDefinition coat;
		coat.defName = "Coat";
		coat.handsRequired = 1;
		coat.itemProperties = assets::ItemProperties{};
		coat.itemProperties->stackSize = 1;
		registry.registerTestDefinition(std::move(coat));

		World	  world;
		Inventory inventory;
		inventory.maxCapacity = 2;
		Goods coats = inventory.pickUp(makeGoods(world, "Coat", 7));
		EXPECT_EQ(coats.quantity(), 5U) << "one in each hand";
		coats = inventory.stowToBelt(std::move(coats));
		EXPECT_EQ(coats.quantity(), 3U) << "one in each belt slot";
		coats = inventory.addItem(std::move(coats));
		EXPECT_EQ(coats.quantity(), 1U) << "one in each pack slot, and one with nowhere to go";
		EXPECT_FALSE(inventory.stowToBackpack("Coat")) << "a full pack leaves it in the hand";
		EXPECT_EQ(availableQuantity(inventory, "Coat"), 4U);

		coats.join(removeAvailable(inventory, "Coat", 3));
		EXPECT_EQ(coats.quantity(), 4U);
		EXPECT_EQ(handHeldQuantity(inventory, "Coat"), 1U) << "the pack goes before the hands";
		coats.join(inventory.putDown());
		EXPECT_EQ(spend(world, std::move(coats)), 5U);
		registry.clearDefinitions();
	}

} // namespace ecs::test
