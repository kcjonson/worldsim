#include "Ownership.h"

#include "ChunkHolding.h"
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
#include "Wearing.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Owner.h"
#include "components/Packaged.h"
#include "components/ResourceStack.h"
#include "components/StorageConfiguration.h"
#include "components/Task.h"
#include "systems/ActionSystem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ecs::test {

	/// Ana, Bo, and shirts: some Ana's, some shared.
	class OwnershipTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetRegistry::Get().clearDefinitions();
			assets::AssetRegistry::Get().loadDefinitionsFromFolder(
				(test_support::repoRoot() / "assets" / "world" / "garments" / "Shirt").string(), assets::AssetChecks::Authoring
			);
			ASSERT_NE(assets::AssetRegistry::Get().getDefinition("Shirt"), nullptr);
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

		/// A shirt of `owner`'s, a shared one for kInvalidEntity.
		Goods shirtOf(EntityID owner) {
			Goods shirt = makeGoods(world, "Shirt", 1);
			setOwner(world, shirt.uniqueItems().front(), owner);
			return shirt;
		}

		/// A shirt of `owner`'s in `inventory`'s pack; its id.
		EntityID packShirt(Inventory& inventory, EntityID owner) {
			Goods		   shirt = shirtOf(owner);
			const EntityID item = shirt.uniqueItems().front();
			EXPECT_TRUE(inventory.addItem(std::move(shirt)).empty());
			return item;
		}

		/// A new shirt on `colonist`; its id.
		EntityID putOnShirt(EntityID colonist) {
			Goods		   shirt = makeGoods(world, "Shirt", 1);
			const EntityID item = shirt.uniqueItems().front();
			EXPECT_TRUE(putOn(world, colonist, std::move(shirt)).empty());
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
		Goods		   shirt = shirtOf(ana);
		const EntityID item = shirt.uniqueItems().front();
		EXPECT_TRUE(mayTake(world, ana, item));
		EXPECT_FALSE(mayTake(world, bo, item));
		EXPECT_FALSE(mayTake(world, kInvalidEntity, item)) << "the colony's work takes only what is shared";
		EXPECT_TRUE(anyOwned(world, shirt));

		setOwner(world, item, kInvalidEntity);
		EXPECT_TRUE(mayTake(world, bo, item));
		EXPECT_TRUE(mayTake(world, kInvalidEntity, item));
		EXPECT_FALSE(anyOwned(world, shirt));
		EXPECT_TRUE(mayTake(world, kInvalidEntity, kInvalidEntity)) << "a counted good is nobody's";
		spend(world, std::move(shirt));
	}

	// By name is shared goods, even for the owner: what is his stays where it is until he takes that very one.
	TEST_F(OwnershipTest, ByNameCountsAndTakesOnlyWhatIsShared) {
		Inventory&	   pack = carried(ana);
		const EntityID shared = packShirt(pack, kInvalidEntity);
		const EntityID hers = packShirt(pack, ana);
		pack.rightHand = stackOf(world, "Shirt");
		const EntityID inHand = pack.rightHand->uniqueItem;
		ASSERT_TRUE(stowToBelt(world, pack, "Shirt"));
		const EntityID worn = putOnShirt(ana);
		setOwner(world, worn, kInvalidEntity);
		EXPECT_EQ(availableQuantity(pack, "Shirt"), 3U) << "in her pack and hands, whoever's";
		EXPECT_EQ(sharedQuantity(world, pack, "Shirt"), 2U);

		Goods first = removeShared(world, pack, "Shirt", 1);
		ASSERT_EQ(first.quantity(), 1U);
		EXPECT_EQ(first.uniqueItems().front(), shared) << "her own is passed over though it is in the last slot";
		Goods rest = removeShared(world, pack, "Shirt", 5);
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
		EXPECT_EQ(wornItems(pack), std::vector<EntityID>{worn}) << "nothing by name comes off her back, shared or not";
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

	// Somebody is on his way for one shirt of the two: a take by name leaves him that one.
	TEST_F(OwnershipTest, ByNameLeavesAnItemClaimedByItsId) {
		Inventory	   store = Inventory::createForStorage();
		const EntityID other = packShirt(store, kInvalidEntity);
		const EntityID claimed = packShirt(store, kInvalidEntity);
		Task&		   task = world.addComponent<Task>(bo, Task{});
		task.chain.depth = 1;
		task.instanceId = task.claimSeq = 1;
		ASSERT_TRUE(task.claims.push(Claim::use(claimed)));
		ClaimIndex claims;
		claims.rebuild(world);

		Goods taken = removeShared(world, store, "Shirt", 2, {.index = &claims, .self = {}});
		ASSERT_EQ(taken.quantity(), 1U);
		EXPECT_EQ(taken.uniqueItems().front(), other);
		EXPECT_TRUE(holdsItem(store, claimed));
		spend(world, std::move(taken));
		spend(world, takeItem(store, claimed));
	}

	// Two shirts lie at one spot, Ana's and a shared one.
	TEST_F(OwnershipTest, APileIsFoundForWhoMayTakeIt) {
		const uint32_t shirtId = assets::AssetRegistry::Get().getDefNameId("Shirt");
		const EntityID hers = pileOf(shirtOf(ana));
		const EntityID herShirt = world.getComponent<ResourceStack>(hers)->uniqueItem;
		LoosePileIndex piles;
		piles.add(hers, shirtId, kLanding);
		EXPECT_EQ(piles.find(world, shirtId, kLanding), kInvalidEntity);
		EXPECT_EQ(piles.find(world, shirtId, kLanding, bo), kInvalidEntity);
		EXPECT_EQ(piles.any(world, shirtId, kLanding), hers) << "something lies there all the same";

		const EntityID shared = pileOf(shirtOf(kInvalidEntity));
		piles.add(shared, shirtId, kLanding);
		EXPECT_EQ(piles.find(world, shirtId, kLanding), shared);
		EXPECT_EQ(piles.find(world, shirtId, kLanding, bo), shared);
		EXPECT_EQ(piles.find(world, shirtId, kLanding, ana), hers) << "her own first";
		EXPECT_EQ(piles.holding(world, shirtId, kLanding, herShirt), hers);
	}

	TEST_F(OwnershipTest, StorageCountsAndTakesInOnlySharedThings) {
		const EntityID container = world.createEntity();
		setPosition(world, container, kLanding);
		world.addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Shirt", .category = assets::ItemCategory::Clothing, .maxAmount = 2});
		world.addComponent<StorageConfiguration>(container, config);
		Inventory& store = carried(container);
		packShirt(store, ana);
		EXPECT_EQ(storageRoomFor(world, config, store, "Shirt", assets::ItemCategory::Clothing), 2U) << "her shirt is no part of the most it holds";

		Goods	   dropped;
		const auto drop = [&dropped](Goods goods, world::WorldPoint, world::WorldPoint) { dropped = std::move(goods); };
		EXPECT_EQ(storeOrDrop(world, shirtOf(kInvalidEntity), kLanding, drop), 1U);
		EXPECT_EQ(storeOrDrop(world, shirtOf(ana), kLanding, drop), 0U) << "hers goes into no shared storage";
		ASSERT_EQ(dropped.quantity(), 1U);
		EXPECT_EQ(ownerOf(world, dropped.uniqueItems().front()), ana);
		spend(world, std::move(dropped));
	}

	TEST_F(OwnershipTest, ACraftsInputsAreSharedOnes) {
		assets::RecipeDef recipe;
		recipe.inputs = {{.defName = "Shirt", .items = {assets::AssetRegistry::Get().getDefNameId("Shirt")}}};
		Inventory	   store = Inventory::createForStorage();
		const EntityID shirt = packShirt(store, ana);
		EXPECT_FALSE(ActionSystem::craftInputsHeld(world, &store, recipe, 0));
		setOwner(world, shirt, kInvalidEntity);
		EXPECT_TRUE(ActionSystem::craftInputsHeld(world, &store, recipe, 0));
		spend(world, takeItem(store, shirt));
	}

	TEST_F(OwnershipTest, MakingRoomToEatLeavesWhatIsHisInThePack) {
		Inventory& pack = carried(ana);
		pack.maxCapacity = 2;
		const EntityID hers = packShirt(pack, ana);
		const EntityID shared = packShirt(pack, kInvalidEntity);
		Goods		   putDown;
		makeRoomToEat(world, pack, Task{}, "Berry", 1, kLanding, [&](Goods goods, world::WorldPoint, world::WorldPoint) { putDown = std::move(goods); });
		ASSERT_EQ(putDown.quantity(), 1U);
		EXPECT_EQ(putDown.uniqueItems().front(), shared);
		EXPECT_TRUE(holdsItem(pack, hers));
		spend(world, std::move(putDown));
	}

	// Nothing in his pack but his own shirts: one goes on the belt, as a tool would, and none is put down.
	TEST_F(OwnershipTest, APackOfHisOwnClothesMovesOneToTheBeltToEat) {
		Inventory& pack = carried(ana);
		pack.maxCapacity = 2;
		packShirt(pack, ana);
		const EntityID last = packShirt(pack, ana);
		bool		   putDown = false;
		makeRoomToEat(world, pack, Task{}, "Berry", 1, kLanding, [&](Goods goods, world::WorldPoint, world::WorldPoint) {
			putDown = true;
			spend(world, std::move(goods));
		});
		EXPECT_FALSE(putDown);
		EXPECT_EQ(pack.items.size(), 1U);
		ASSERT_TRUE(pack.belt[0].has_value());
		EXPECT_EQ(pack.belt[0]->uniqueItem, last);
	}

	// Room in the pack, but his own shirts leave too little weight for a berry: one goes on the belt, and none is put down.
	TEST_F(OwnershipTest, HisOwnHeavyClothesMoveToTheBeltToEat) {
		Inventory& pack = carried(ana);
		packShirt(pack, ana);
		packShirt(pack, ana);
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const float carriedKg = carriedCargoMassKg(pack, registry);
		pack.carryCapacityKg = carriedKg + registry.getItemMassKg("Berry") - (0.5F * registry.getItemMassKg("Shirt"));
		ASSERT_EQ(pickupUnitsThatFit(pack, registry, "Berry", carriedKg), 0U);
		makeRoomToEat(world, pack, Task{}, "Berry", 1, kLanding, [&](Goods goods, world::WorldPoint, world::WorldPoint) {
			ADD_FAILURE() << "put down";
			spend(world, std::move(goods));
		});
		EXPECT_EQ(pack.items.size(), 1U);
		EXPECT_TRUE(pack.belt[0].has_value());
		EXPECT_EQ(pickupUnitsThatFit(pack, registry, "Berry", carriedCargoMassKg(pack, registry)), 1U);
	}

	TEST_F(OwnershipTest, AHeavyGarmentInAHandMovesToTheBeltToEat) {
		for (std::optional<ItemStack> Inventory::* const hand : {&Inventory::leftHand, &Inventory::rightHand}) {
			Inventory pack;
			packShirt(pack, ana);
			const EntityID hers = pack.items.back().uniqueItem;
			pack.*hand = std::move(pack.items.back());
			pack.items.clear();
			pack.carryCapacityKg = carriedCargoMassKg(pack, assets::AssetRegistry::Get());
			makeRoomToEat(world, pack, Task{}, "Berry", 1, kLanding, [&](Goods goods, world::WorldPoint, world::WorldPoint) {
				ADD_FAILURE() << "put down";
				spend(world, std::move(goods));
			});
			EXPECT_FALSE((pack.*hand).has_value());
			ASSERT_TRUE(pack.belt[0].has_value());
			EXPECT_EQ(pack.belt[0]->uniqueItem, hers);
		}
	}

	// She goes, and what she has on her goes with her, her clothes included; what she left behind is the colony's, and so is
	// the crate she sets down as she goes.
	TEST_F(OwnershipTest, WhatAColonistLeavesBehindIsShared) {
		const EntityID crate = world.createEntity();
		setOwner(world, crate, ana);
		carried(ana).carryingPackagedEntity = static_cast<uint64_t>(crate);
		const EntityID worn = putOnShirt(ana);
		const EntityID packed = packShirt(carried(ana), ana);
		const EntityID left = pileOf(shirtOf(ana));
		const EntityID boShirt = packShirt(carried(bo), bo);
		leaveColony(world, ana);
		EXPECT_EQ(ownerOf(world, worn), ana);
		EXPECT_EQ(ownerOf(world, packed), ana);
		EXPECT_EQ(ownerOf(world, crate), kInvalidEntity);
		EXPECT_EQ(ownerOf(world, left), kInvalidEntity);
		EXPECT_EQ(ownerOf(world, boShirt), bo);
	}

	/// Beds stand in a row, and Ana and Bo remember what they have seen: none of them.
	class BedOwnershipTest : public OwnershipTest {
	  protected:
		void SetUp() override {
			OwnershipTest::SetUp();
			assets::AssetDefinition definition;
			definition.defName = "Bed";
			definition.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
			for (const EntityID colonist : {ana, bo}) {
				world.addComponent<Memory>(colonist);
			}
			first = bedAt(4.0F);
			second = bedAt(8.0F);
		}

		EntityID bedAt(float x) {
			const EntityID bed = world.createEntity();
			setPosition(world, bed, fromLanding(x, 0.0F));
			world.addComponent<Appearance>(bed, Appearance{"Bed"});
			return bed;
		}

		[[nodiscard]] bool knows(EntityID colonist, EntityID bed) {
			const uint32_t bedId = assets::AssetRegistry::Get().getDefNameId("Bed");
			return world.getComponent<Memory>(colonist)->getWorldEntity(placeKey(world.getComponent<Location>(bed)->point, bedId)) != nullptr;
		}

		EntityID first = kInvalidEntity;
		EntityID second = kInvalidEntity;
	};

	TEST_F(BedOwnershipTest, AColonistHasOneBedAndKnowsWhereItIs) {
		const EntityID shirt = putOnShirt(ana);
		setOwner(world, first, ana);
		EXPECT_TRUE(knows(ana, first));
		EXPECT_FALSE(knows(bo, first));
		setOwner(world, second, ana);
		EXPECT_EQ(ownerOf(world, first), kInvalidEntity) << "given a second, she lets go of the first";
		EXPECT_EQ(ownerOf(world, second), ana);
		EXPECT_EQ(ownerOf(world, shirt), ana) << "and of nothing else";

		setOwner(world, second, bo);
		EXPECT_EQ(ownerOf(world, second), bo);
		setOwner(world, second, kInvalidEntity);
		EXPECT_EQ(ownerOf(world, second), kInvalidEntity);
	}

	TEST_F(BedOwnershipTest, SleepingInASharedBedMakesItHisWhenHeHasNone) {
		ownBedSleptIn(world, ana, first);
		EXPECT_EQ(ownerOf(world, first), ana);
		ownBedSleptIn(world, bo, first);
		EXPECT_EQ(ownerOf(world, first), ana) << "somebody else's is never taken";
		ownBedSleptIn(world, ana, second);
		EXPECT_EQ(ownerOf(world, second), kInvalidEntity) << "she has a bed";
		EXPECT_EQ(ownerOf(world, first), ana);
		ownBedSleptIn(world, bo, kInvalidEntity);
		leaveColony(world, bo);
		ownBedSleptIn(world, bo, second);
		EXPECT_EQ(ownerOf(world, second), kInvalidEntity) << "nobody outside the colony comes to own one";
	}

	TEST_F(BedOwnershipTest, ACommunalBedHasNoOwnerUntilThePlayerGivesIt) {
		setOwner(world, first, ana);
		setCommunal(world, first);
		EXPECT_TRUE(isCommunal(world, first));
		EXPECT_EQ(ownerOf(world, first), kInvalidEntity) << "taken from its owner";
		ownBedSleptIn(world, ana, first);
		EXPECT_EQ(ownerOf(world, first), kInvalidEntity);

		setOwner(world, first, kInvalidEntity);
		EXPECT_FALSE(isCommunal(world, first)) << "shared again";
		setCommunal(world, first);
		setOwner(world, first, bo);
		EXPECT_FALSE(isCommunal(world, first));
		EXPECT_EQ(ownerOf(world, first), bo);

		setCommunal(world, ana);
		EXPECT_FALSE(isCommunal(world, ana)) << "no bed";
	}

	TEST_F(BedOwnershipTest, ADeadOrDepartedOwnersBedIsShared) {
		setOwner(world, first, ana);
		setOwner(world, second, bo);
		world.destroyEntity(ana);
		EXPECT_EQ(ownerOf(world, first), kInvalidEntity);
		EXPECT_EQ(ownerOf(world, second), bo);
		leaveColony(world, bo);
		EXPECT_EQ(ownerOf(world, second), kInvalidEntity);
	}

	// Moved in its crate it stays hers: she sleeps elsewhere for a night and comes to own nothing, and set up again she
	// knows where. Taken down for good it is gone, and she may come to own another.
	TEST_F(BedOwnershipTest, ACratedBedKeepsItsOwnerAndADestroyedOneLetsGo) {
		setOwner(world, first, ana);
		package(world, first, Packaged{});
		EXPECT_EQ(ownerOf(world, first), ana);
		ownBedSleptIn(world, ana, second);
		EXPECT_EQ(ownerOf(world, second), kInvalidEntity);
		install(world, first, fromLanding(30.0F, 0.0F), std::nullopt);
		EXPECT_EQ(ownerOf(world, first), ana);
		EXPECT_TRUE(knows(ana, first));

		world.destroyEntity(first);
		ownBedSleptIn(world, ana, second);
		EXPECT_EQ(ownerOf(world, second), ana);
	}

} // namespace ecs::test
