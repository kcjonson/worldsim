#include "Goods.h"

#include "World.h"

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

	// Goods of another item are refused, and both keep what they had.
	TEST(GoodsDeathTest, JoiningAnotherItemIsRefused) {
		World world;
		Goods wood = makeGoods(world, "Wood", 3);
		Goods stone = makeGoods(world, "Stone", 2);
#ifndef NDEBUG
		EXPECT_DEATH(wood.join(std::move(stone)), "");
#else
		wood.join(std::move(stone));
#endif
		EXPECT_EQ(wood.defName(), "Wood");
		EXPECT_EQ(spend(world, std::move(wood)), 3U);
		EXPECT_EQ(stone.defName(), "Stone");
		EXPECT_EQ(spend(world, std::move(stone)), 2U);
	}

#ifndef NDEBUG
	TEST(GoodsDeathTest, LosingUnitsAsserts) {
		World world;
		EXPECT_DEATH({ const Goods lost = makeGoods(world, "Wood", 1); }, "");
	}
#endif

} // namespace ecs::test
