#pragma once

// Inventory Component for Item Storage
//
// Generic inventory component that can be attached to any entity (colonists,
// pack animals, carts, storage containers). Stores items as a list of physical
// stacks: one material per stack, quantity in [1, material.stackSize].
//
// Design notes:
// - Slot-based: maxCapacity is the number of slots; each slot holds one stack.
// - Per-material cap: a stack never exceeds the item's own stackSize (from the
//   asset def). Multiple stacks of the same material may coexist across slots.
// - There is no per-container stack cap; the item's stackSize is the only bound.
// - A defName with no asset def / no itemProperties is unbounded (no stack cap):
//   bare-defName unit tests run without a registry and must not be capped at 1.
//
// Related docs:
// - /docs/technical/physical-stack-inventory.md

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../EntityID.h"
#include "../Goods.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"

namespace ecs {

	/// One physical stack: a single material, quantity in [1, stackSize].
	struct ItemStack {
		std::string defName;
		uint32_t	quantity = 0;
		EntityID	uniqueItem = kInvalidEntity; ///< the item itself, when its definition stacks to 1 (UniqueItem)
	};

	/// Up to `quantity` units out of `stack`; whoever holds the stack removes one left at zero.
	inline Goods liftFrom(ItemStack& stack, uint32_t quantity) {
		const uint32_t lifted = std::min(quantity, stack.quantity);
		stack.quantity -= lifted;
		if (lifted == 0 || stack.uniqueItem == kInvalidEntity) {
			return Goods{stack.defName, lifted};
		}
		return Goods{stack.defName, lifted, {std::exchange(stack.uniqueItem, kInvalidEntity)}};
	}

	/// Up to `quantity` units out of a hand or a belt slot, which is emptied at zero.
	inline Goods liftFrom(std::optional<ItemStack>& slot, uint32_t quantity) {
		if (!slot.has_value()) {
			return {};
		}
		Goods lifted = liftFrom(*slot, quantity);
		if (slot->quantity == 0) {
			slot.reset();
		}
		return lifted;
	}

	/// Up to `quantity` units of `goods` as a stack of their own.
	[[nodiscard]] inline ItemStack stackFrom(Goods& goods, uint32_t quantity) {
		const HandedOver handed = goods.handOver(quantity);
		return ItemStack{goods.defName(), handed.quantity, handed.uniqueItem};
	}

	/// True if `defName` must be carried in both hands (so it lives in the hands, not the pack). A
	/// two-hand item sits mirrored across both hands as one stack; the same def in both hands is two
	/// separate units when it is one-hand. Unknown defs read as one-hand.
	[[nodiscard]] inline bool itemIsTwoHand(const assets::AssetRegistry& registry, const std::string& defName) {
		const auto* def = registry.getDefinition(defName);
		return def != nullptr && def->handsRequired >= 2;
	}

	/// itemIsTwoHand by interned item id.
	[[nodiscard]] inline bool itemIsTwoHand(const assets::AssetRegistry& registry, uint32_t item) {
		const auto* def = registry.getDefinitionById(item);
		return def != nullptr && def->handsRequired >= 2;
	}

	/// Inventory component - stores items as physical stacks, with hand slots, a belt, and what is worn.
	///
	/// Colonists have:
	/// - 2 hand slots (leftHand, rightHand) for actively held items
	/// - Backpack (items list) for stored stacks
	/// - Worn garments, which are not carried
	///
	/// Carrying rules:
	/// - 1-hand items: can be held in hand OR stored in backpack
	/// - 2-hand items: must be held (both hands), cannot fit in backpack
	struct Inventory {
		// ============================================================================
		// Hand Slots (for colonists)
		// ============================================================================

		/// Left hand - holds one item (quantity usually 1)
		std::optional<ItemStack> leftHand;

		/// Right hand - holds one item (quantity usually 1)
		std::optional<ItemStack> rightHand;

		// ============================================================================
		// Belt (quick-draw tool slots)
		// ============================================================================

		/// Belt - fixed quick-draw slots, each holding exactly one one-hand item (a tool
		/// or sidearm), quantity 1. Two-hand "bulky" items never fit here. stowToBelt does not
		/// check hand class, so callers must guarantee what they stow is one-hand.
		std::array<std::optional<ItemStack>, 2> belt;

		// ============================================================================
		// Worn
		// ============================================================================

		/// The garments on, innermost first and none clashing, one unique item a stack. Changed only by putOn and takeOff
		/// (Wearing.h). Clothes on the body are not carried: no count, slot, mass, or hand below includes them.
		std::vector<ItemStack> worn;

		// ============================================================================
		// Large Entity Carrying
		// ============================================================================

		/// Entity ID of a packaged entity being carried (requires both hands)
		/// This is separate from hand ItemStacks because packaged entities are
		/// full ECS entities (with Location, components, etc.), not simple items.
		/// When set, leftHand/rightHand should show the entity's defName for UI display.
		std::optional<uint64_t> carryingPackagedEntity;

		// ============================================================================
		// Backpack Storage
		// ============================================================================

		/// Stored stacks. Each entry is one physical stack (defName + quantity in
		/// [1, stackSize]); the same material may appear in several entries (slots).
		std::vector<ItemStack> items;

		/// Number of slots: how many distinct stacks the backpack can hold.
		uint32_t maxCapacity = 10;

		/// Max cargo weight this entity can carry, kilograms. Tools (equipment) and worn clothes don't
		/// count against it; see ecs::carriedCargoMassKg. Caps how much a colonist hauls per trip.
		float carryCapacityKg = 35.0F;

		/// Per-stack cap for `defName`: the item's stackSize, or unbounded (UINT32_MAX) when
		/// the def is unknown or carries no itemProperties. Unbounded (not 1) is intentional:
		/// entities and unregistered defNames aren't stack-limited, and registry-free tests
		/// rely on bare defNames staying uncapped.
		[[nodiscard]] static uint32_t itemStackSize(const std::string& defName) {
			return stackSizeOf(assets::AssetRegistry::Get().getDefinition(defName));
		}

		/// itemStackSize of a definition already in hand (nullptr: unbounded).
		[[nodiscard]] static uint32_t stackSizeOf(const assets::AssetDefinition* def) {
			return def != nullptr && def->itemProperties.has_value() ? def->itemProperties->stackSize : UINT32_MAX;
		}

		/// Slots currently holding a stack.
		[[nodiscard]] uint32_t usedSlots() const { return static_cast<uint32_t>(items.size()); }

		/// Free slots remaining (never negative).
		[[nodiscard]] uint32_t freeSlots() const {
			const uint32_t used = usedSlots();
			return used < maxCapacity ? maxCapacity - used : 0U;
		}

		/// Headroom left in the existing stacks of the item: what addItem tops up before it opens a slot.
		[[nodiscard]] uint32_t partialStackRoom(const std::string& defName) const { return partialStackRoom(defName, itemStackSize(defName)); }

		/// partialStackRoom for a caller that already knows the item's stack size (itemStackSize).
		[[nodiscard]] uint32_t partialStackRoom(const std::string& defName, uint32_t cap) const {
			uint64_t total = 0;
			for (const auto& stack : items) {
				if (stack.defName == defName && stack.quantity < cap) {
					total += cap - stack.quantity;
				}
			}
			return total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
		}

		// ============================================================================
		// Query Methods
		// ============================================================================

		/// Check if there's a free slot for one more stack.
		[[nodiscard]] bool hasSpace() const { return usedSlots() < maxCapacity; }

		/// Check if `quantity` of `defName` fits: existing-stack headroom plus free-slot capacity.
		[[nodiscard]] bool canAdd(const std::string& defName, uint32_t quantity = 1) const {
			return quantity <= addableCount(defName);
		}

		/// How many of `defName` addItem() would actually accept right now: the sum of headroom
		/// left in every existing stack of that material, plus a full stack for each free slot.
		/// Callers that withdraw from a finite source (a tree's resource pool) must clamp by this
		/// so they never pull more than the backpack can hold.
		[[nodiscard]] uint32_t addableCount(const std::string& defName) const { return addableCount(defName, itemStackSize(defName)); }

		/// addableCount for a caller that already knows the item's stack size (itemStackSize).
		[[nodiscard]] uint32_t addableCount(const std::string& defName, uint32_t cap) const {
			// 64-bit: the freeSlots * cap term overflows uint32 for an unbounded cap
			const uint64_t total = partialStackRoom(defName, cap) + static_cast<uint64_t>(freeSlots()) * cap;
			return total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
		}

		/// Check if inventory contains any stack of an item.
		[[nodiscard]] bool hasItem(const std::string& defName) const {
			return std::any_of(items.begin(), items.end(), [&](const ItemStack& s) { return s.defName == defName; });
		}

		/// Check if inventory has at least the specified quantity (summed across stacks).
		[[nodiscard]] bool hasQuantity(const std::string& defName, uint32_t quantity) const {
			return getQuantity(defName) >= quantity;
		}

		/// Get total quantity of an item across all its stacks (0 if not present).
		[[nodiscard]] uint32_t getQuantity(const std::string& defName) const {
			uint64_t total = 0;
			for (const auto& stack : items) {
				if (stack.defName == defName) {
					total += stack.quantity;
				}
			}
			return total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
		}

		/// Get all items for UI display, aggregated to ONE ItemStack per material (summed),
		/// so the gear panel shows "Wood x46" rather than one row per slot. Each unique item is one of its own.
		[[nodiscard]] std::vector<ItemStack> getAllItems() const {
			std::vector<ItemStack> result;
			for (const auto& stack : items) {
				auto existing = std::find_if(result.begin(), result.end(), [&](const ItemStack& s) { return s.defName == stack.defName; });
				if (existing != result.end() && stack.uniqueItem == kInvalidEntity) {
					existing->quantity += stack.quantity;
				} else {
					result.push_back(stack);
				}
			}
			return result;
		}

		/// Number of slots in use (one per stack).
		[[nodiscard]] uint32_t getSlotCount() const { return usedSlots(); }

		/// Check if backpack is empty.
		[[nodiscard]] bool isEmpty() const { return items.empty(); }

		/// Check if nothing is carried (no items in hands, belt, backpack, or carrying entity)
		[[nodiscard]] bool isCompletelyEmpty() const {
			const bool beltEmpty = !belt[0].has_value() && !belt[1].has_value();
			return items.empty() && !leftHand.has_value() && !rightHand.has_value() && beltEmpty &&
				   !carryingPackagedEntity.has_value();
		}

		// ============================================================================
		// Hand Query Methods
		// ============================================================================

		/// Get number of free hands (0, 1, or 2)
		[[nodiscard]] uint8_t freeHandCount() const {
			uint8_t count = 0;
			if (!leftHand.has_value()) {
				++count;
			}
			if (!rightHand.has_value()) {
				++count;
			}
			return count;
		}

		/// Check if colonist has enough free hands
		[[nodiscard]] bool hasHandsFree(uint8_t count) const { return freeHandCount() >= count; }

		/// Check if holding a specific item in either hand
		[[nodiscard]] bool isHolding(const std::string& defName) const {
			return (leftHand.has_value() && leftHand->defName == defName) || (rightHand.has_value() && rightHand->defName == defName);
		}

		/// Get item held in left hand (nullptr if empty)
		[[nodiscard]] const ItemStack* getLeftHand() const { return leftHand.has_value() ? &leftHand.value() : nullptr; }

		/// Get item held in right hand (nullptr if empty)
		[[nodiscard]] const ItemStack* getRightHand() const { return rightHand.has_value() ? &rightHand.value() : nullptr; }

		// ============================================================================
		// Mutation Methods
		// ============================================================================

		/// Put goods in the pack: top up existing non-full stacks of the item to its stackSize, then open new slots
		/// (each a stack <= stackSize) while a free slot remains.
		/// @return What didn't fit.
		Goods addItem(Goods goods) {
			const uint32_t cap = itemStackSize(goods.defName());
			if (cap == 0) {
				return goods; // an unstackable-at-zero item can never be held
			}

			// Top up existing stacks of this material first.
			for (auto& stack : items) {
				if (goods.empty()) {
					break;
				}
				if (stack.defName == goods.defName() && stack.quantity < cap) {
					stack.quantity += goods.handOver(cap - stack.quantity).quantity;
				}
			}

			// Spill the rest into new slots.
			while (!goods.empty() && hasSpace()) {
				items.push_back(stackFrom(goods, cap));
			}
			return goods;
		}

		/// Take items out of the pack, draining across this material's stacks (last slot first)
		/// and erasing emptied slots.
		/// @return What was taken (may be less if not enough).
		Goods removeItem(const std::string& defName, uint32_t quantity) {
			Goods taken;
			// From the back, so erasing emptied slots doesn't disturb the iteration.
			for (size_t slot = items.size(); slot-- > 0 && taken.quantity() < quantity;) {
				if (items[slot].defName == defName) {
					taken.join(takeFromSlot(slot, quantity - taken.quantity()));
				}
			}
			return taken;
		}

		/// Up to `quantity` units out of pack slot `slot`, erased once empty.
		Goods takeFromSlot(size_t slot, uint32_t quantity) {
			Goods taken = liftFrom(items[slot], quantity);
			if (items[slot].quantity == 0) {
				items.erase(items.begin() + static_cast<std::ptrdiff_t>(slot));
			}
			return taken;
		}

		// ============================================================================
		// Hand Mutation Methods
		// ============================================================================

		/// Take goods into free hands
		/// @param handsRequired How many hands a unit needs (1 or 2)
		/// @return What the hands didn't take: a one-hand item fills each free hand with one unit, a
		///         two-hand one takes both hands for one unit
		Goods pickUp(Goods goods, uint8_t handsRequired = 1) {
			if (handsRequired == 2) {
				// Two-handed: need both hands free
				if (!goods.empty() && hasHandsFree(2)) {
					// In both hands (one item, mirrored)
					leftHand = stackFrom(goods, 1);
					rightHand = leftHand;
				}
				return goods;
			}

			for (auto* hand : {&rightHand, &leftHand}) {
				if (!goods.empty() && !hand->has_value()) {
					*hand = stackFrom(goods, 1);
				}
			}
			return goods;
		}

		/// Put down item(s) from hands. A two-hand item clears both hands (one mirrored stack); a
		/// one-hand item clears one hand, so a second unit in the other hand stays held.
		/// @param defName If specified, only put down this item; otherwise put down what the right
		///        hand holds (the left if the right is empty)
		/// @return What was put down (empty if nothing)
		Goods putDown(const std::string& defName = "") {
			for (auto* hand : {&rightHand, &leftHand}) {
				if (!hand->has_value() || (!defName.empty() && (*hand)->defName != defName)) {
					continue;
				}
				if (hand == &rightHand && leftHand.has_value() && leftHand->defName == rightHand->defName &&
					itemIsTwoHand(assets::AssetRegistry::Get(), rightHand->defName)) {
					leftHand.reset();
				}
				return liftFrom(*hand, (*hand)->quantity);
			}
			return {};
		}

		/// Stow one unit of an item from hands to backpack
		/// @param defName Item to stow (must be in hands)
		/// @return true if successfully stowed
		/// @note Two-handed items (held in both hands) cannot be stowed - they must be
		///       placed on the ground. This is intentional as large items like furniture
		///       shouldn't fit in a backpack.
		bool stowToBackpack(const std::string& defName) {
			// Check if we're holding this item
			bool inRight = rightHand.has_value() && rightHand->defName == defName;
			bool inLeft = leftHand.has_value() && leftHand->defName == defName;

			if (!inRight && !inLeft) {
				return false; // Not holding this item
			}

			// Two-handed items can't go in backpack
			if (inRight && inLeft && itemIsTwoHand(assets::AssetRegistry::Get(), defName)) {
				return false;
			}

			// Check if backpack has room
			if (!canAdd(defName, 1)) {
				return false;
			}
			return addItem(liftFrom(inRight ? rightHand : leftHand, 1)).empty();
		}

		// ============================================================================
		// Belt Mutation Methods
		// ============================================================================

		/// Check if the belt has a free quick-draw slot
		[[nodiscard]] bool beltHasFreeSlot() const { return !belt[0].has_value() || !belt[1].has_value(); }

		/// Stow a one-hand item into the free belt slots, one unit to a slot
		/// @return What the belt had no slot for
		/// @note The belt only accepts one-hand items; this does not check hand class, so the
		///       CALLER must guarantee the item is one-hand.
		Goods stowToBelt(Goods goods) {
			for (auto& slot : belt) {
				if (!goods.empty() && !slot.has_value()) {
					slot = stackFrom(goods, 1);
				}
			}
			return goods;
		}

		// ============================================================================
		// Factory Methods
		// ============================================================================

		/// Create inventory for a colonist (standard slot count)
		static Inventory createForColonist() {
			Inventory inv;
			inv.maxCapacity = 10;
			inv.carryCapacityKg = 35.0F;
			return inv;
		}

		/// Create inventory for a pack animal (more slots)
		static Inventory createForPackAnimal() {
			Inventory inv;
			inv.maxCapacity = 30;
			inv.carryCapacityKg = 120.0F;
			return inv;
		}

		/// Create inventory for a cart/wagon (most slots)
		static Inventory createForCart() {
			Inventory inv;
			inv.maxCapacity = 100;
			inv.carryCapacityKg = 500.0F;
			return inv;
		}

		/// Create inventory for a storage container (static; weight is effectively unbounded)
		static Inventory createForStorage() {
			Inventory inv;
			inv.maxCapacity = 50;
			inv.carryCapacityKg = 1.0e9F;
			return inv;
		}
	};

} // namespace ecs
