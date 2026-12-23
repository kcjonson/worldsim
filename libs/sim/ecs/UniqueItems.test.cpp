#include "UniqueItems.h"

#include "FoodServices.h"
#include "InventoryMass.h"
#include "ItemCounts.test.h"
#include "Ownership.h"
#include "World.h"
#include "WorldSource.h"
#include "components/Appearance.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/Owner.h"
#include "components/ResourceStack.h"
#include "components/Task.h"
#include "components/UniqueItem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>
#include <ecs/LandingPoints.test.h>

#include <string>
#include <utility>
#include <vector>

namespace ecs::test {

	class UniqueItemsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetRegistry::Get().clearDefinitions();
			registerItem("Coat", 1, 1);
			registerItem("Carcass", 1, 2);
			registerItem("Berry", 20, 1);
			registerItem("Wood", 40, 2);
			followDestroyedHoldersAndOwners(world);
			colonist = world.createEntity();
			world.addComponent<Colonist>(colonist, Colonist{"Ada"});
			world.addComponent<Inventory>(colonist, Inventory::createForColonist());
		}

		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		static void registerItem(const char* name, uint32_t stackSize, uint8_t hands) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.handsRequired = hands;
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = stackSize;
			definition.itemProperties->massKg = 1.0F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
		}

		Inventory& carried() { return *world.getComponent<Inventory>(colonist); }

		/// A pile entity of `goods`, as a drop lays one.
		EntityID pileOf(Goods goods) {
			const EntityID pile = world.createEntity();
			world.addComponent<Appearance>(pile, Appearance{goods.defName(), 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			makeLoosePile(world, pile, kLanding, std::move(goods));
			return pile;
		}

		[[nodiscard]] std::string materialOf(EntityID item) const {
			const auto* data = world.getComponent<UniqueItem>(item);
			return data != nullptr ? data->material : "gone";
		}

		World	 world;
		EntityID colonist = kInvalidEntity;
	};

	TEST_F(UniqueItemsTest, OnlyAnItemThatStacksToOneGetsAnEntity) {
		Goods coats = makeGoods(world, "Coat", 2, "WovenCloth");
		ASSERT_EQ(coats.uniqueItems().size(), 2U);
		EXPECT_NE(coats.uniqueItems()[0], coats.uniqueItems()[1]);
		EXPECT_EQ(materialOf(coats.uniqueItems()[0]), "WovenCloth");
		EXPECT_EQ(world.getComponent<UniqueItem>(coats.uniqueItems()[1])->defName, "Coat");
		Goods wood = makeGoods(world, "Wood", 5);
		EXPECT_TRUE(wood.uniqueItems().empty());
		spend(world, std::move(coats));
		spend(world, std::move(wood));
	}

	// Two coats of different cloth, through every place a colonist has: each keeps a slot, its id, and its cloth.
	TEST_F(UniqueItemsTest, TwoCoatsNeverMergeAndKeepWhatTheyAreMadeOf) {
		Goods coats = makeGoods(world, "Coat", 1, "WovenCloth");
		coats.join(makeGoods(world, "Coat", 1, "Leather"));
		const EntityID woven = coats.uniqueItems()[0];
		const EntityID leather = coats.uniqueItems()[1];
		EXPECT_TRUE(uniqueItemFaults(world, coats.uniqueItems()).empty()) << "on their way";
		EXPECT_EQ(uniqueItemFaults(world).size(), 2U) << "in no place";

		coats = carried().addItem(std::move(coats));
		ASSERT_TRUE(coats.empty());
		EXPECT_EQ(carried().getSlotCount(), 2U);
		const std::vector<ItemStack> rows = carried().getAllItems();
		ASSERT_EQ(rows.size(), 2U) << "a row each";
		EXPECT_EQ(rows[0].uniqueItem, woven);
		EXPECT_EQ(rows[1].uniqueItem, leather);
		EXPECT_EQ(carried().getQuantity("Coat"), 2U);

		coats = carried().removeItem("Coat", 1);
		EXPECT_EQ(coats.uniqueItems().front(), leather) << "the last slot goes first";
		coats = carried().pickUp(std::move(coats));
		EXPECT_EQ(carried().rightHand->uniqueItem, leather);
		stowHeldOneHandItemsToFreeHands(carried(), assets::AssetRegistry::Get(), [](Goods&&) { FAIL(); });
		ASSERT_TRUE(carried().belt[0].has_value());
		EXPECT_EQ(carried().belt[0]->uniqueItem, leather);
		EXPECT_TRUE(uniqueItemFaults(world).empty());

		// Side by side on the ground, and one never laid on the other.
		const EntityID first = pileOf(liftFrom(carried().belt[0], 1));
		const EntityID second = pileOf(carried().removeItem("Coat", 1));
		EXPECT_EQ(world.getComponent<ResourceStack>(first)->uniqueItem, leather);
		EXPECT_EQ(world.getComponent<ResourceStack>(second)->uniqueItem, woven);
		EXPECT_TRUE(uniqueItemFaults(world).empty());
		EXPECT_EQ(materialOf(leather), "Leather");
		EXPECT_EQ(materialOf(woven), "WovenCloth");

		// One to each hand, belt slot, and pack slot, and the pack gives before the hands.
		carried().maxCapacity = 2;
		coats = carried().pickUp(makeGoods(world, "Coat", 7));
		EXPECT_EQ(coats.quantity(), 5U);
		coats = carried().stowToBelt(std::move(coats));
		EXPECT_EQ(coats.quantity(), 3U);
		coats = carried().addItem(std::move(coats));
		EXPECT_EQ(coats.quantity(), 1U) << "nowhere to go";
		EXPECT_FALSE(carried().stowToBackpack(carried().rightHand)) << "a full pack leaves it in the hand";
		coats.join(removeShared(world, carried(), "Coat", 3));
		EXPECT_EQ(coats.quantity(), 4U);
		EXPECT_EQ(handHeldQuantity(carried(), "Coat"), 1U);
		EXPECT_EQ(spend(world, std::move(coats)), 4U);
		EXPECT_TRUE(uniqueItemFaults(world).empty());
	}

	TEST_F(UniqueItemsTest, ATwoHandItemIsOneItemInBothHands) {
		Goods carcasses = addArmful(carried(), assets::AssetRegistry::Get(), makeGoods(world, "Carcass", 2));
		EXPECT_EQ(carcasses.quantity(), 1U) << "a second doesn't fit";
		spend(world, std::move(carcasses));
		const EntityID carcass = carried().leftHand->uniqueItem;
		EXPECT_EQ(carried().rightHand->uniqueItem, carcass);
		EXPECT_TRUE(uniqueItemFaults(world).empty());
		carcasses = removeShared(world, carried(), "Carcass", 5);
		EXPECT_EQ(carcasses.uniqueItems().size(), 1U);
		EXPECT_FALSE(carried().rightHand.has_value());
		spend(world, std::move(carcasses));
		EXPECT_FALSE(world.isAlive(carcass));
	}

	// Pack full of a coat and he is about to eat: the coat goes to the drop as itself.
	TEST_F(UniqueItemsTest, MakingRoomToEatPutsTheItemItselfDown) {
		carried().maxCapacity = 1;
		ASSERT_EQ(addItem(world, carried(), "Coat", 1), 1U);
		const EntityID coat = carried().items[0].uniqueItem;
		EntityID	   pile = kInvalidEntity;
		makeRoomToEat(world, carried(), Task{}, "Berry", 1, kLanding, [&](Goods goods, world::WorldPoint, world::WorldPoint) {
			pile = pileOf(std::move(goods));
		});
		ASSERT_NE(pile, kInvalidEntity);
		EXPECT_EQ(world.getComponent<ResourceStack>(pile)->uniqueItem, coat);
		EXPECT_TRUE(uniqueItemFaults(world).empty());
	}

	// An id outlives its item only as a dead one, even once the entity slot is used again.
	TEST_F(UniqueItemsTest, AnOldIdReadsAsGone) {
		Goods		   coat = makeGoods(world, "Coat", 1);
		const EntityID old = coat.uniqueItems().front();
		setOwner(world, old, colonist);
		spend(world, std::move(coat));
		coat = makeGoods(world, "Coat", 1);
		EXPECT_NE(coat.uniqueItems().front(), old);
		EXPECT_FALSE(world.isAlive(old));
		EXPECT_EQ(world.getComponent<UniqueItem>(old), nullptr);
		EXPECT_EQ(ownerOf(world, old), kInvalidEntity);
		EXPECT_EQ(ownerOf(world, coat.uniqueItems().front()), kInvalidEntity) << "the new one is nobody's";
		spend(world, std::move(coat));
	}

	TEST_F(UniqueItemsTest, WhatAHolderHasEndsWithIt) {
		ASSERT_TRUE(pickUp(world, carried(), "Coat"));
		ASSERT_TRUE(stowToBelt(world, carried(), "Coat"));
		ASSERT_EQ(addItem(world, carried(), "Coat", 2), 2U);
		const EntityID pile = pileOf(makeGoods(world, "Coat", 1));
		const EntityID other = world.createEntity();
		world.addComponent<Inventory>(other, Inventory::createForColonist());
		ASSERT_TRUE(pickUp(world, *world.getComponent<Inventory>(other), "Carcass", 2));

		const auto items = [this] {
			int count = 0;
			world.visitEach<UniqueItem>([&count](EntityID, const UniqueItem&) { return ++count > 0; });
			return count;
		};
		ASSERT_EQ(items(), 6);
		world.destroyEntity(colonist);
		EXPECT_EQ(items(), 2);
		world.destroyEntity(pile);
		EXPECT_EQ(items(), 1);
		world.destroyEntity(other);
		EXPECT_EQ(items(), 0) << "in both hands, and ended once";
		EXPECT_TRUE(uniqueItemFaults(world).empty());
	}

	// An owner is on the item, so the pile it lies in answers for it, and a dead owner's things are shared.
	TEST_F(UniqueItemsTest, AnOwnerIsReadThroughAPileAndEndsWithTheColonist) {
		const EntityID pile = pileOf(makeGoods(world, "Coat", 1));
		const EntityID coat = world.getComponent<ResourceStack>(pile)->uniqueItem;
		const uint64_t unowned = world.revisionOf<Owner>();
		setOwner(world, pile, colonist);
		EXPECT_NE(world.revisionOf<Owner>(), unowned);
		EXPECT_FALSE(world.hasComponent<Owner>(pile));
		EXPECT_EQ(ownerOf(world, coat), colonist);
		EXPECT_EQ(ownerOf(world, pile), colonist);

		const uint64_t owned = world.revisionOf<Owner>();
		setOwner(world, coat, colonist);
		EXPECT_EQ(world.revisionOf<Owner>(), owned) << "no change, no news";

		const EntityID bed = world.createEntity();
		setOwner(world, bed, colonist);
		EXPECT_EQ(ownerOf(world, bed), colonist);
		setOwner(world, bed, kInvalidEntity);
		EXPECT_EQ(ownerOf(world, bed), kInvalidEntity);

		const EntityID other = world.createEntity();
		world.addComponent<Colonist>(other, Colonist{"Bob"});
		setOwner(world, bed, other);
		const uint64_t alive = world.revisionOf<Owner>();
		world.destroyEntity(colonist);
		EXPECT_EQ(ownerOf(world, coat), kInvalidEntity);
		EXPECT_FALSE(world.hasComponent<Owner>(coat));
		EXPECT_NE(world.revisionOf<Owner>(), alive) << "what was the dead colonist's is shared now";
		EXPECT_EQ(ownerOf(world, bed), other);
	}

	TEST_F(UniqueItemsTest, LayingNothingOnAPileLeavesItsItem) {
		const EntityID pile = pileOf(makeGoods(world, "Coat", 1));
		auto&		   stack = *world.getComponent<ResourceStack>(pile);
		const EntityID coat = stack.uniqueItem;
		layOnPile(stack, Goods{});
		EXPECT_EQ(stack.quantity, 1U);
		EXPECT_EQ(stack.uniqueItem, coat);
	}

	TEST_F(UniqueItemsTest, FaultsNameEachBrokenRule) {
		const auto only = [this](const std::string& part) {
			const std::vector<std::string> faults = uniqueItemFaults(world);
			EXPECT_EQ(faults.size(), 1U) << ::testing::PrintToString(faults);
			EXPECT_TRUE(!faults.empty() && faults[0].find(part) != std::string::npos) << part << ": " << ::testing::PrintToString(faults);
		};
		ASSERT_EQ(addItem(world, carried(), "Coat", 1), 1U);
		const ItemStack coat = carried().items[0];
		ASSERT_TRUE(uniqueItemFaults(world).empty());

		carried().rightHand = coat;
		only("is in 2 places");
		carried().rightHand.reset();

		carried().items.clear();
		only("is in 0 places");

		carried().items = {coat, ItemStack{"Coat", 1}};
		only("no id");

		carried().items = {coat, ItemStack{"Berry", 3, kInvalidEntity}};
		EXPECT_TRUE(uniqueItemFaults(world).empty());
		carried().items = {ItemStack{"Berry", 3, coat.uniqueItem}};
		only("counted and has item id");

		carried().items = {ItemStack{"Carcass", 1, coat.uniqueItem}};
		only("has the id of a Coat");

		carried().items = {ItemStack{"Coat", 2, coat.uniqueItem}};
		only("quantity 2");

		carried().items = {coat};
		world.destroyEntity(coat.uniqueItem);
		only("is gone");
	}

} // namespace ecs::test
