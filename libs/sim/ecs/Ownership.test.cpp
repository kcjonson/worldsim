#include "Ownership.h"

#include "ClaimIndex.h"
#include "ColonyMembership.h"
#include "EntityPosition.h"
#include "FoodServices.h"
#include "GoalTaskRegistry.h"
#include "ItemCounts.test.h"
#include "LandingPoints.test.h"
#include "LoosePileIndex.h"
#include "StoreOrDrop.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/Owner.h"
#include "components/ResourceStack.h"
#include "components/StorageConfiguration.h"
#include "components/Task.h"
#include "systems/ActionSystem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>

#include <gtest/gtest.h>

#include <string>
#include <utility>

namespace ecs::test {

	/// Ana, Bo, and coats: some Ana's, some shared.
	class OwnershipTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetRegistry::Get().clearDefinitions();
			registerItem("Coat", 1, 1);
			registerItem("Carcass", 1, 2);
			registerItem("Stick", 40, 1);
			registerItem("Berry", 20, 1);
			followDestroyedHoldersAndOwners(world);
			ana = colonist("Ana");
			bo = colonist("Bo");
		}

		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		static void registerItem(const char* name, uint32_t stackSize, uint8_t hands) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.handsRequired = hands;
			definition.category = assets::ItemCategory::RawMaterial;
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = stackSize;
			definition.itemProperties->massKg = 1.0F;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
		}

		EntityID colonist(const char* name) {
			const EntityID entity = world.createEntity();
			world.addComponent<Colonist>(entity, Colonist{name});
			world.addComponent<Inventory>(entity, Inventory::createForColonist());
			joinColony(world, entity);
			return entity;
		}

		Inventory& carried(EntityID colonist) { return *world.getComponent<Inventory>(colonist); }

		/// A coat of `owner`'s, a shared one for kInvalidEntity.
		Goods coatOf(EntityID owner) {
			Goods coat = makeGoods(world, "Coat", 1);
			setOwner(world, coat.uniqueItems().front(), owner);
			return coat;
		}

		/// A coat of `owner`'s in `inventory`'s pack; its id.
		EntityID packCoat(Inventory& inventory, EntityID owner) {
			Goods		   coat = coatOf(owner);
			const EntityID item = coat.uniqueItems().front();
			EXPECT_TRUE(inventory.addItem(std::move(coat)).empty());
			return item;
		}

		EntityID pileOf(Goods goods) {
			const EntityID pile = world.createEntity();
			world.addComponent<Appearance>(pile, Appearance{goods.defName()});
			makeLoosePile(world, pile, kLanding, std::move(goods));
			return pile;
		}

		World	 world;
		EntityID ana = kInvalidEntity;
		EntityID bo = kInvalidEntity;
	};

	TEST_F(OwnershipTest, OnlyItsOwnerMayTakeAThingAndAnyoneASharedOne) {
		Goods		   coat = coatOf(ana);
		const EntityID item = coat.uniqueItems().front();
		EXPECT_TRUE(mayTake(world, ana, item));
		EXPECT_FALSE(mayTake(world, bo, item));
		EXPECT_FALSE(mayTake(world, kInvalidEntity, item)) << "the colony's work takes only what is shared";
		EXPECT_TRUE(anyOwned(world, coat));

		setOwner(world, item, kInvalidEntity);
		EXPECT_TRUE(mayTake(world, bo, item));
		EXPECT_TRUE(mayTake(world, kInvalidEntity, item));
		EXPECT_FALSE(anyOwned(world, coat));
		EXPECT_TRUE(mayTake(world, kInvalidEntity, kInvalidEntity)) << "a counted good is nobody's";
		spend(world, std::move(coat));
	}

	// By name is shared goods, even for the owner: what is his stays where it is until he takes that very one.
	TEST_F(OwnershipTest, ByNameCountsAndTakesOnlyWhatIsShared) {
		Inventory&	   pack = carried(ana);
		const EntityID shared = packCoat(pack, kInvalidEntity);
		const EntityID hers = packCoat(pack, ana);
		pack.rightHand = stackOf(world, "Coat");
		const EntityID inHand = pack.rightHand->uniqueItem;
		ASSERT_TRUE(stowToBelt(world, pack, "Coat"));
		EXPECT_EQ(availableQuantity(pack, "Coat"), 3U) << "in her pack and hands, whoever's";
		EXPECT_EQ(sharedQuantity(world, pack, "Coat"), 2U);

		Goods first = removeShared(world, pack, "Coat", 1);
		ASSERT_EQ(first.quantity(), 1U);
		EXPECT_EQ(first.uniqueItems().front(), shared) << "her own is passed over though it is in the last slot";
		Goods rest = removeShared(world, pack, "Coat", 5);
		ASSERT_EQ(rest.quantity(), 1U);
		EXPECT_EQ(rest.uniqueItems().front(), inHand);
		EXPECT_TRUE(holdsItem(pack, hers));

		Goods own = takeItem(pack, hers);
		ASSERT_EQ(own.quantity(), 1U);
		EXPECT_EQ(own.uniqueItems().front(), hers);
		EXPECT_FALSE(holdsItem(pack, hers));
		EXPECT_TRUE(takeItem(pack, hers).empty()) << "it is there no longer";
		first.join(std::move(rest));
		first.join(std::move(own));
		EXPECT_TRUE(uniqueItemFaults(world, first.uniqueItems()).empty());
		spend(world, std::move(first));
	}

	TEST_F(OwnershipTest, ATwoHandItemIsTakenOutOfBothHandsAsOne) {
		ASSERT_TRUE(pickUp(world, carried(bo), "Carcass", 2));
		const EntityID carcass = carried(bo).leftHand->uniqueItem;
		EXPECT_EQ(sharedQuantity(world, carried(bo), "Carcass"), 1U);
		setOwner(world, carcass, bo);
		EXPECT_EQ(sharedQuantity(world, carried(bo), "Carcass"), 0U);
		Goods taken = takeItem(carried(bo), carcass);
		EXPECT_EQ(taken.quantity(), 1U);
		EXPECT_FALSE(carried(bo).leftHand.has_value());
		EXPECT_FALSE(carried(bo).rightHand.has_value());
		spend(world, std::move(taken));
		EXPECT_TRUE(uniqueItemFaults(world).empty());
	}

	// Somebody is on his way for one coat of the two: a take by name leaves him that one.
	TEST_F(OwnershipTest, ByNameLeavesAnItemClaimedByItsId) {
		Inventory	   store = Inventory::createForStorage();
		const EntityID other = packCoat(store, kInvalidEntity);
		const EntityID claimed = packCoat(store, kInvalidEntity);
		Task&		   task = world.addComponent<Task>(bo, Task{});
		task.chain.depth = 1;
		task.instanceId = task.claimSeq = 1;
		ASSERT_TRUE(task.claims.push(Claim::use(claimed)));
		ClaimIndex claims;
		claims.rebuild(world);

		Goods taken = removeShared(world, store, "Coat", 2, {.index = &claims, .self = {}});
		ASSERT_EQ(taken.quantity(), 1U);
		EXPECT_EQ(taken.uniqueItems().front(), other);
		EXPECT_TRUE(holdsItem(store, claimed));
		spend(world, std::move(taken));
		spend(world, takeItem(store, claimed));
	}

	// Two coats lie at one spot, Ana's and a shared one.
	TEST_F(OwnershipTest, APileIsFoundForWhoMayTakeIt) {
		const uint32_t coatId = assets::AssetRegistry::Get().getDefNameId("Coat");
		const EntityID hers = pileOf(coatOf(ana));
		const EntityID herCoat = world.getComponent<ResourceStack>(hers)->uniqueItem;
		LoosePileIndex piles;
		piles.add(hers, coatId, kLanding);
		EXPECT_EQ(piles.find(world, coatId, kLanding), kInvalidEntity);
		EXPECT_EQ(piles.find(world, coatId, kLanding, bo), kInvalidEntity);
		EXPECT_EQ(piles.any(world, coatId, kLanding), hers) << "something lies there all the same";

		const EntityID shared = pileOf(coatOf(kInvalidEntity));
		piles.add(shared, coatId, kLanding);
		EXPECT_EQ(piles.find(world, coatId, kLanding), shared);
		EXPECT_EQ(piles.find(world, coatId, kLanding, bo), shared);
		EXPECT_EQ(piles.find(world, coatId, kLanding, ana), hers) << "her own first";
		EXPECT_EQ(piles.holding(world, coatId, kLanding, herCoat), hers);
	}

	TEST_F(OwnershipTest, StorageCountsAndTakesInOnlySharedThings) {
		const EntityID container = world.createEntity();
		setPosition(world, container, kLanding);
		world.addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Coat", .category = assets::ItemCategory::RawMaterial, .maxAmount = 2});
		world.addComponent<StorageConfiguration>(container, config);
		Inventory& store = carried(container);
		packCoat(store, ana);
		EXPECT_EQ(storageRoomFor(world, config, store, "Coat", assets::ItemCategory::RawMaterial), 2U) << "her coat is no part of the most it holds";

		Goods	   dropped;
		const auto drop = [&dropped](Goods goods, world::WorldPoint, world::WorldPoint) { dropped = std::move(goods); };
		EXPECT_EQ(storeOrDrop(world, coatOf(kInvalidEntity), kLanding, drop), 1U);
		EXPECT_EQ(storeOrDrop(world, coatOf(ana), kLanding, drop), 0U) << "hers goes into no shared storage";
		ASSERT_EQ(dropped.quantity(), 1U);
		EXPECT_EQ(ownerOf(world, dropped.uniqueItems().front()), ana);
		spend(world, std::move(dropped));
	}

	TEST_F(OwnershipTest, ACraftsInputsAreSharedOnes) {
		assets::RecipeDef recipe;
		recipe.inputs.push_back({"Coat", 0, 1});
		Inventory	   store = Inventory::createForStorage();
		const EntityID coat = packCoat(store, ana);
		EXPECT_FALSE(ActionSystem::craftInputsHeld(world, &store, recipe));
		setOwner(world, coat, kInvalidEntity);
		EXPECT_TRUE(ActionSystem::craftInputsHeld(world, &store, recipe));
		spend(world, takeItem(store, coat));
	}

	TEST_F(OwnershipTest, MakingRoomToEatLeavesWhatIsHisInThePack) {
		Inventory& pack = carried(ana);
		pack.maxCapacity = 2;
		const EntityID hers = packCoat(pack, ana);
		const EntityID shared = packCoat(pack, kInvalidEntity);
		Goods		   putDown;
		makeRoomToEat(world, pack, Task{}, "Berry", 1, kLanding, [&](Goods goods, world::WorldPoint, world::WorldPoint) { putDown = std::move(goods); });
		ASSERT_EQ(putDown.quantity(), 1U);
		EXPECT_EQ(putDown.uniqueItems().front(), shared);
		EXPECT_TRUE(holdsItem(pack, hers));
		spend(world, std::move(putDown));
	}

	// She goes, and what she has on her goes with her, the crate in her arms included; what she left behind is the colony's.
	TEST_F(OwnershipTest, WhatAColonistLeavesBehindIsShared) {
		const EntityID crate = world.createEntity();
		setOwner(world, crate, ana);
		carried(ana).carryingPackagedEntity = static_cast<uint64_t>(crate);
		const EntityID worn = packCoat(carried(ana), ana);
		const EntityID left = pileOf(coatOf(ana));
		const EntityID boCoat = packCoat(carried(bo), bo);
		leaveColony(world, ana);
		EXPECT_EQ(ownerOf(world, worn), ana);
		EXPECT_EQ(ownerOf(world, crate), ana);
		EXPECT_EQ(ownerOf(world, left), kInvalidEntity);
		EXPECT_EQ(ownerOf(world, boCoat), bo);
	}

} // namespace ecs::test
