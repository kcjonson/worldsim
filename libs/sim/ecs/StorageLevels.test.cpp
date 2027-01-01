#include "StorageLevels.h"

#include "ItemCounts.test.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/StorageConfiguration.h"
#include "components/Task.h"
#include "systems/ColonyStock.h"

#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

namespace ecs::test {

	class StorageLevelsTest : public ::testing::Test {
	  protected:
		static constexpr assets::ItemCategory kRaw = assets::ItemCategory::RawMaterial;
		static constexpr assets::ItemCategory kTool = assets::ItemCategory::Tool;
		static constexpr uint64_t			  kRoot = 77;

		void SetUp() override {
			registry.clearDefinitions();
			for (const auto& [name, category] : std::initializer_list<std::pair<const char*, assets::ItemCategory>>{
					 {"Wood", kRaw}, {"Stick", kRaw}, {"Stone", kRaw}, {"Axe", kTool}, {"Hammer", kTool}
				 }) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.category = category;
				definition.itemProperties = assets::ItemProperties{};
				definition.itemProperties->stackSize = category == kTool ? 1 : 100;
				registry.registerTestDefinition(std::move(definition));
			}
			container = world.createEntity();
			world.addComponent<Inventory>(container, Inventory::createForStorage());
			world.addComponent<StorageConfiguration>(container, StorageConfiguration::createAcceptAll({kRaw, kTool}));
		}
		void TearDown() override { registry.clearDefinitions(); }

		[[nodiscard]] StorageConfiguration& rules() { return *world.getComponent<StorageConfiguration>(container); }
		void put(const char* item, uint32_t units) {
			world.getComponent<Inventory>(container)->items.push_back(ItemStack{.defName = item, .quantity = units});
		}
		EntityID putOwned(const char* item, EntityID owner) {
			ItemStack stack = stackOf(world, item);
			setOwner(world, stack.uniqueItem, owner);
			world.getComponent<Inventory>(container)->items.push_back(stack);
			return stack.uniqueItem;
		}
		[[nodiscard]] uint32_t	   id(const char* item) const { return registry.getDefNameId(item); }
		[[nodiscard]] StorageLevel level(const char* item) const { return storageLevelOf(world, registry, container, id(item)); }

		EntityID claiming(uint64_t instance, std::initializer_list<Claim> claims) {
			Task task;
			task.chain.depth = 1;
			task.instanceId = instance;
			task.claimSeq = instance;
			for (const Claim& claim : claims) {
				EXPECT_TRUE(task.claims.push(claim));
			}
			const EntityID holder = world.createEntity();
			world.addComponent<Task>(holder, std::move(task));
			return holder;
		}

		World				   world;
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		EntityID			   container = kInvalidEntity;
	};

	// Held: 6 Wood and 4 Stick, nothing of Stone.
	TEST_F(StorageLevelsTest, AnItemsNumbersAndItsCategorysHoldTogether) {
		struct Numbers {
			uint32_t minimum = 0;
			uint32_t maximum = 0;
		};
		struct Case {
			const char* what;
			Numbers		wood;
			Numbers		category;
			Moving		moving; // of Wood and of the category, in or out
			uint32_t	room;	// up to 1000, past any maximum here
			uint32_t	shortage;
			uint32_t	spare;
		};
		put("Wood", 6);
		put("Stick", 4);
		for (const Case& each : std::vector<Case>{
				 {"no numbers", {}, {}, {}, 1000, 0, 6},
				 {"its own alone", {8, 20}, {}, {}, 14, 2, 0},
				 {"a category met by any mix", {}, {10, 0}, {}, 1000, 0, 0},
				 {"a category short", {}, {15, 50}, {}, 40, 5, 0},
				 {"the greater shortage", {8, 0}, {15, 0}, {}, 1000, 5, 0},
				 {"spare above both", {5, 0}, {7, 0}, {}, 1000, 0, 1},
				 {"spare above the category's", {0, 0}, {8, 0}, {}, 1000, 0, 2},
				 {"a category at its maximum keeps no room for an item short of its own", {8, 0}, {0, 10}, {}, 0, 0, 0},
				 {"over the maximum", {8, 0}, {0, 7}, {}, 0, 0, 0},
				 {"its own maximum bounds what goes toward the category's", {0, 8}, {20, 0}, {}, 2, 2, 0},
				 {"a minimum above the maximum counts as it", {}, {90, 12}, {}, 2, 2, 0},
				 {"the category's other goods moving count toward it alone", {8, 0}, {15, 16}, {1, 4}, 2, 1, 0},
				 {"others' takes use up what is spare", {}, {7, 0}, {0, 2}, 1000, 0, 1},
				 {"more moving than there is", {}, {7, 12}, {9, 9}, 0, 0, 0},
			 }) {
			SCOPED_TRACE(each.what);
			rules() = StorageConfiguration::createAcceptAll({kRaw});
			rules().setRule({.defName = "*", .category = kRaw, .minAmount = each.category.minimum, .maxAmount = each.category.maximum});
			rules().setRule({.defName = "Wood", .category = kRaw, .minAmount = each.wood.minimum, .maxAmount = each.wood.maximum});
			const StorageLevel wood = level("Wood");
			EXPECT_EQ(std::min(wood.room(each.moving), 1000U), each.room);
			EXPECT_EQ(wood.shortage(each.moving), each.shortage);
			EXPECT_EQ(wood.spare(each.moving), each.spare);
		}
	}

	TEST_F(StorageLevelsTest, WhatItDoesNotTakeCountsTowardTheTotalAndIsHeldByNoMinimum) {
		put("Wood", 6);
		put("Stick", 4);
		rules().setRule({.defName = "*", .category = kRaw, .minAmount = 12, .maxAmount = 15});
		rules().refuseItem("Stick", kRaw);
		EXPECT_EQ(level("Stick").room(), 0U);
		EXPECT_EQ(level("Stick").shortage(), 0U);
		EXPECT_EQ(level("Stick").spare(), 4U);
		EXPECT_EQ(level("Wood").shortage(), 2U) << "the Stick there counts";
		EXPECT_EQ(level("Wood").spare(), 0U);

		// With the category unticked its numbers hold for the items taken by name.
		rules().refuseCategory(kRaw);
		rules().takeItem("Wood", kRaw);
		EXPECT_EQ(level("Wood").shortage(), 2U);
		EXPECT_EQ(level("Wood").room(), 5U);
		EXPECT_EQ(level("Stone").room(), 0U);
	}

	// The values kept for an item no longer taken ask for nothing and count toward nothing, its category taken or not.
	TEST_F(StorageLevelsTest, TheValuesOfAnItemRefusedDoNothing) {
		put("Stick", 4);
		const auto expectNothing = [&] {
			EXPECT_FALSE(level("Wood").takes);
			EXPECT_EQ(level("Wood").shortage(), 0U);
			EXPECT_EQ(level("Wood").room(), 0U);
			EXPECT_EQ(level("Stick").shortage(), 0U);
			EXPECT_GT(level("Stick").room(), 60U) << "Wood's maximum is not the category's";
			EXPECT_FALSE(CategoryTotals(rules(), *world.getComponent<Inventory>(container), registry).counted());
			EXPECT_TRUE(categoriesKept(world, registry, container).empty());
		};
		rules().setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::High, .minAmount = 50, .maxAmount = 60});
		rules().refuseItem("Wood", kRaw);
		expectNothing();

		rules().refuseCategory(kRaw);
		rules().takeItem("Stick", kRaw);
		expectNothing();

		rules().takeItem("Wood", kRaw);
		EXPECT_EQ(level("Wood").shortage(), 50U) << "taken again";
	}

	TEST_F(StorageLevelsTest, SomebodysOwnCountsAndWhatIsTakenByItsIdIsGone) {
		const EntityID ana = world.createEntity();
		const EntityID hers = putOwned("Axe", ana);
		putOwned("Hammer", kInvalidEntity);
		rules().setRule({.defName = "*", .category = kTool, .minAmount = 1});
		EXPECT_EQ(level("Axe").categoryShort(), 0U);
		EXPECT_EQ(level("Hammer").spare(), 1U);

		const EntityID taker = claiming(1, {Claim::use(hers, id("Axe"))});
		ClaimIndex claims;
		claims.rebuild(world);
		const LeavingStorage leaving = leavingFrom(world, registry, claims, level("Hammer"), container, id("Hammer"), {});
		EXPECT_EQ(leaving.units.ofItem, 0U);
		EXPECT_EQ(leaving.units.ofCategory, 1U);
		ASSERT_TRUE(leaving.holderOfOthers.has_value());
		EXPECT_EQ(leaving.holderOfOthers->instanceId, 1U);
		EXPECT_EQ(level("Hammer").spare(leaving.units), 0U);
		EXPECT_EQ(heldBackByOthers(world, registry, claims, container, id("Hammer"), 1, 0, {}).units, 1U);
		EXPECT_EQ(heldBackByOthers(world, registry, claims, container, id("Hammer"), 1, 0, {.colonist = taker}).units, 0U) << "his own take";
	}

	// Hers beside a shared one of the same kind: once she has taken it the shared one is all the minimum has, whichever of
	// the two sets it.
	TEST_F(StorageLevelsTest, SomebodysOwnOfTheSameItemLeavingHoldsTheSharedOneBack) {
		const EntityID hers = putOwned("Axe", world.createEntity());
		putOwned("Axe", kInvalidEntity);
		claiming(1, {Claim::use(hers)});
		ClaimIndex claims;
		claims.rebuild(world);
		for (const char* named : {"Axe", "*"}) {
			SCOPED_TRACE(named);
			rules() = StorageConfiguration::createAcceptAll({kTool});
			rules().setRule({.defName = named, .category = kTool, .minAmount = 1});
			const HeldBack held = heldBackByOthers(world, registry, claims, container, id("Axe"), 1, 0, {});
			EXPECT_EQ(held.units, 1U);
			ASSERT_TRUE(held.holder.has_value());
			EXPECT_EQ(held.holder->instanceId, 1U);
			EXPECT_EQ(unitsAboveMinimum(world, registry, container, id("Axe"), 1, {.index = &claims}), 0U) << "as the withdraw reads it";
		}
	}

	// Three of hers stay, so the shared Axe may go though every Hammer is on its way out.
	TEST_F(StorageLevelsTest, SomebodysOwnThatStaysKeepsTheMinimumForASharedOne) {
		const EntityID ana = world.createEntity();
		putOwned("Axe", kInvalidEntity);
		for (int each = 0; each < 3; ++each) {
			putOwned("Axe", ana);
		}
		for (int each = 0; each < 4; ++each) {
			putOwned("Hammer", kInvalidEntity);
		}
		rules().setRule({.defName = "*", .category = kTool, .minAmount = 2});
		claiming(1, {Claim::sourceQuantity(container, id("Hammer"), 4)});
		ClaimIndex claims;
		claims.rebuild(world);
		EXPECT_EQ(heldBackByOthers(world, registry, claims, container, id("Axe"), 1, 0, {}).units, 0U);
		rules().setRule({.defName = "*", .category = kTool, .minAmount = 4});
		EXPECT_EQ(heldBackByOthers(world, registry, claims, container, id("Axe"), 1, 0, {}).units, 1U);
	}

	TEST_F(StorageLevelsTest, NothingIsCountedWhileNobodyTakesAnything) {
		put("Wood", 6);
		rules().setRule({.defName = "*", .category = kRaw, .minAmount = 4});
		std::optional<CategoryTotals> totals;
		EXPECT_EQ(heldBackByOthers(world, registry, ClaimIndex{}, container, id("Wood"), 2, 0, {}, &totals).units, 0U);
		EXPECT_FALSE(totals.has_value());
	}

	TEST_F(StorageLevelsTest, WhatOthersBringOrTakeOfTheCategoryIsCounted) {
		put("Wood", 6);
		put("Stick", 4);
		rules().setRule({.defName = "*", .category = kRaw, .minAmount = 8, .maxAmount = 20});
		const EntityID bringer = claiming(1, {Claim::inFlight(kRoot, id("Wood"), 3), Claim::sourceQuantity(container, id("Stick"), 2)});
		claiming(2, {Claim::inFlight(kRoot, id("Stick"), 2), Claim::inFlight(kRoot, id("Axe"), 1)});
		claiming(3, {Claim::inFlight(kRoot + 1, id("Stick"), 9)});
		ClaimIndex claims;
		claims.rebuild(world);
		const StorageLevel wood = level("Wood");
		const Moving	   arriving = arrivingAt(claims, registry, wood, kRoot, id("Wood"), {});
		EXPECT_EQ(arriving.ofItem, 3U);
		EXPECT_EQ(arriving.ofCategory, 5U);
		EXPECT_EQ(wood.room(arriving), 5U);
		EXPECT_EQ(arrivingAt(claims, registry, wood, kRoot, id("Wood"), {.colonist = bringer}).ofCategory, 2U);

		const HeldBack held = heldBackByOthers(world, registry, claims, container, id("Wood"), 2, 0, {});
		EXPECT_EQ(held.units, 2U);
		ASSERT_TRUE(held.holder.has_value());
		EXPECT_EQ(held.holder->instanceId, 1U);
	}

	TEST_F(StorageLevelsTest, AContainerWithNoCategoryNumbersCountsNoTotals) {
		put("Wood", 6);
		rules().setRule({.defName = "Wood", .category = kRaw, .minAmount = 8, .maxAmount = 20});
		EXPECT_FALSE(CategoryTotals(rules(), *world.getComponent<Inventory>(container), registry).counted());
		EXPECT_FALSE(level("Wood").countsCategory());
		EXPECT_EQ(level("Wood").shortage(), 2U);
		rules().setRule({.defName = "*", .category = kRaw, .maxAmount = 50});
		EXPECT_TRUE(CategoryTotals(rules(), *world.getComponent<Inventory>(container), registry).counted());
	}

} // namespace ecs::test
