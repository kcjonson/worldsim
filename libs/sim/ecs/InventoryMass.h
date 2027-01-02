#pragma once

// Carry-weight helpers: turn an Inventory + AssetRegistry into kilograms and
// per-trip unit counts. Lives outside Inventory itself because mass is an asset
// property the component can't resolve on its own.
//
// Tools (ItemCategory::Tool) are treated as equipment, not cargo: a colonist's axe
// does not eat into how much wood they can haul. This keeps the per-trip bound the
// construction system computes (from an empty colonist) consistent with the clamp
// the action system applies at harvest time, so a tool-carrying colonist never
// stalls one unit short of the goal's trip target.

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "Goods.h"
#include "components/Inventory.h"

namespace ecs {

	// ── Pure mass arithmetic (no registry; unit-testable in isolation) ──────────

	/// How many whole units of mass `massKg` fit in `remainingKg` of free capacity.
	/// A massless item is never weight-limited (returns max). Negative headroom is 0.
	[[nodiscard]] inline uint32_t massUnitsThatFit(float remainingKg, float massKg, uint32_t masslessCap) {
		if (massKg <= 0.0F) {
			return masslessCap;
		}
		if (remainingKg <= 0.0F) {
			return 0;
		}
		return static_cast<uint32_t>(std::floor(remainingKg / massKg));
	}

	/// Whole units of mass `massKg` an empty carrier with `capacityKg` hauls per trip. At
	/// least 1 so a unit heavier than the cap still makes progress instead of stalling at 0.
	[[nodiscard]] inline uint32_t massUnitsPerTrip(float capacityKg, float massKg) {
		if (massKg <= 0.0F || capacityKg <= 0.0F) {
			return 1;
		}
		return std::max(1U, static_cast<uint32_t>(std::floor(capacityKg / massKg)));
	}

	/// Mass of everything the inventory carries that counts as cargo, kilograms.
	/// Excludes tools (equipment) and worn clothes. Hand slots and backpack are both summed.
	[[nodiscard]] inline float carriedCargoMassKg(const Inventory& inv, const assets::AssetRegistry& registry) {
		float total = 0.0F;

		auto addStack = [&](const std::string& defName, uint32_t quantity) {
			if (quantity == 0 || defName.empty()) {
				return;
			}
			const auto* def = registry.getDefinition(defName);
			if (def != nullptr && def->category == assets::ItemCategory::Tool) {
				return; // equipment, not cargo
			}
			const float massKg = def != nullptr && def->itemProperties.has_value() ? def->itemProperties->massKg : 1.0F;
			total += massKg * static_cast<float>(quantity);
		};

		if (inv.leftHand.has_value()) {
			addStack(inv.leftHand->defName, inv.leftHand->quantity);
		}
		if (inv.rightHand.has_value() && !inv.handsHoldOneItem()) {
			addStack(inv.rightHand->defName, inv.rightHand->quantity);
		}
		for (const auto& stack : inv.items) {
			addStack(stack.defName, stack.quantity);
		}
		return total;
	}

	/// Mass of everything in the hands, on the belt, and in the pack, tools too, kilograms: what a player is shown. What
	/// limits a haul is carriedCargoMassKg.
	[[nodiscard]] inline float carriedMassKg(const Inventory& inv, const assets::AssetRegistry& registry) {
		float	   total = 0.0F;
		const auto add = [&](const ItemStack& stack) {
			total += registry.getItemMassKg(stack.defName) * static_cast<float>(stack.quantity);
		};
		if (inv.leftHand.has_value()) {
			add(*inv.leftHand);
		}
		if (inv.rightHand.has_value() && !inv.handsHoldOneItem()) {
			add(*inv.rightHand);
		}
		for (const std::optional<ItemStack>& tool : inv.belt) {
			if (tool.has_value()) {
				add(*tool);
			}
		}
		std::ranges::for_each(inv.items, add);
		return total;
	}

	/// How many more units of `defName` fit before hitting the cargo weight cap. Weight is the
	/// only bound here; per-stack count limits live in Inventory (addableCount), and a hand
	/// armful is weight-limited by design, so a massless item is unbounded.
	[[nodiscard]] inline uint32_t cargoUnitsThatFit(const Inventory& inv, const assets::AssetRegistry& registry, const std::string& defName) {
		const float remaining = inv.carryCapacityKg - carriedCargoMassKg(inv, registry);
		return massUnitsThatFit(remaining, registry.getItemMassKg(defName), UINT32_MAX);
	}

	/// Visit each stack the inventory holds, as a tool counts held: in a hand, on the belt, or stowed in the backpack (a
	/// stack of at least one), until `visit` returns false. Whether it ran to the end.
	template <typename Visit>
	bool forEachHeldStack(const Inventory& inv, Visit&& visit) {
		for (const auto* hand : {&inv.leftHand, &inv.rightHand}) {
			if (hand->has_value() && !visit(**hand)) {
				return false;
			}
		}
		for (const auto& slot : inv.belt) {
			if (slot.has_value() && !visit(*slot)) {
				return false;
			}
		}
		for (const auto& stack : inv.items) {
			if (stack.quantity > 0 && !visit(stack)) {
				return false;
			}
		}
		return true;
	}

	/// forEachHeldStack by the item def name.
	template <typename Visit>
	bool forEachHeldItem(const Inventory& inv, Visit&& visit) {
		return forEachHeldStack(inv, [&visit](const ItemStack& stack) { return visit(stack.defName); });
	}

	/// The tool type a cut of `definition` needs; empty when it needs none or is no harvestable. The one reading of the
	/// tool gate: the decision's cut, the harvest as it starts, and a mark's wait (MarkSystem) all ask it.
	[[nodiscard]] inline const std::string& toolToCut(const assets::AssetDefinition* definition) {
		static const std::string kNone;
		return definition != nullptr && definition->capabilities.harvestable.has_value() ? definition->capabilities.harvestable->requiredToolType
																						   : kNone;
	}

	/// How many units of `defName` an empty colonist with `carryCapacityKg` carries in one trip.
	[[nodiscard]] inline uint32_t cargoUnitsPerTrip(const assets::AssetRegistry& registry, const std::string& defName, float carryCapacityKg) {
		return massUnitsPerTrip(carryCapacityKg, registry.getItemMassKg(defName));
	}

	/// cargoUnitsPerTrip by interned item id.
	[[nodiscard]] inline uint32_t cargoUnitsPerTrip(const assets::AssetRegistry& registry, uint32_t item, float carryCapacityKg) {
		return massUnitsPerTrip(carryCapacityKg, registry.itemMassKg(item));
	}

	// ── Hand-carried bulk materials ─────────────────────────────────────────────
	// Two-hand items (handsRequired >= 2, e.g. Wood) live in the hands as a weight-limited
	// armful and never enter the backpack, so anything that reads or consumes materials must
	// look at the hands, not just `items`. A two-hand armful occupies BOTH hands as the same
	// logical stack (equal quantity, same defName); these helpers preserve that mirror.

	/// Units in the hands of the stacks `accept` takes; an armful, in both hands as one stack, counts once.
	template <typename Accept>
	[[nodiscard]] uint32_t unitsInHands(const Inventory& inv, Accept&& accept) {
		uint32_t units = inv.leftHand.has_value() && accept(*inv.leftHand) ? inv.leftHand->quantity : 0U;
		if (inv.rightHand.has_value() && !inv.handsHoldOneItem() && accept(*inv.rightHand)) {
			units += inv.rightHand->quantity;
		}
		return units;
	}

	/// Up to `quantity` units out of the hands, of the stacks `accept` takes: an armful out of both hands together, one-hand
	/// units out of the right hand and then the left.
	template <typename Accept>
	Goods takeFromHands(Inventory& inv, uint32_t quantity, Accept&& accept) {
		if (inv.handsHoldOneItem()) {
			if (!accept(*inv.leftHand)) {
				return {};
			}
			Goods taken = liftFrom(inv.leftHand, quantity);
			inv.rightHand = inv.leftHand;
			return taken;
		}
		Goods taken;
		for (std::optional<ItemStack>* hand : {&inv.rightHand, &inv.leftHand}) {
			if (hand->has_value() && accept(**hand)) {
				taken.join(liftFrom(*hand, quantity - taken.quantity()));
			}
		}
		return taken;
	}

	/// Units in the pack and the hands of the stacks `accept` takes.
	template <typename Accept>
	[[nodiscard]] uint32_t unitsCarried(const Inventory& inv, Accept&& accept) {
		uint32_t units = unitsInHands(inv, accept);
		for (const ItemStack& stack : inv.items) {
			units += accept(stack) ? stack.quantity : 0U;
		}
		return units;
	}

	/// Quantity of `defName` held in the hands.
	[[nodiscard]] inline uint32_t handHeldQuantity(const Inventory& inv, const std::string& defName) {
		return unitsInHands(inv, [&defName](const ItemStack& stack) { return stack.defName == defName; });
	}

	/// All of `defName` in the backpack and the hands, whoever's it is: what a lift or a put moved is read with this.
	/// What work may draw on is sharedQuantity (Ownership.h).
	[[nodiscard]] inline uint32_t availableQuantity(const Inventory& inv, const std::string& defName) {
		return unitsCarried(inv, [&defName](const ItemStack& stack) { return stack.defName == defName; });
	}

	/// Up to `quantity` of `defName` out of the hands, whoever's it is.
	inline Goods removeFromHands(Inventory& inv, const std::string& defName, uint32_t quantity) {
		return takeFromHands(inv, quantity, [&defName](const ItemStack& stack) { return stack.defName == defName; });
	}

	/// Units of `defName` an armful of it in the hands has room for, by weight and stack cap; whether
	/// the hands are free for it is the caller's question. An armful is one stack, bounded by carry
	/// weight AND the item's stackSize, whichever binds first (for wood weight binds well below 40).
	/// `carriedKg` is carriedCargoMassKg(inv).
	[[nodiscard]] inline uint32_t
	armfulRoom(const Inventory& inv, const assets::AssetRegistry& registry, const std::string& defName, float carriedKg) {
		const auto*	   def		= registry.getDefinition(defName);
		const uint32_t stackCap = (def != nullptr && def->itemProperties.has_value()) ? def->itemProperties->stackSize : UINT32_MAX;
		const uint32_t held		= handHeldQuantity(inv, defName);
		if (held >= stackCap) {
			return 0;
		}
		return std::min(stackCap - held, massUnitsThatFit(inv.carryCapacityKg - carriedKg, registry.getItemMassKg(defName), UINT32_MAX));
	}

	/// Add a weight-limited armful of a two-hand material to the hands: grow an armful of the
	/// same material already held, or seat a new one (which needs both hands free). Clamps to
	/// armfulRoom and keeps the two-hand mirror in sync. Returns what wasn't lifted.
	inline Goods addArmful(Inventory& inv, const assets::AssetRegistry& registry, Goods goods) {
		const uint32_t room = armfulRoom(inv, registry, goods.defName(), carriedCargoMassKg(inv, registry));
		if (goods.empty() || room == 0) {
			return goods;
		}
		if (inv.leftHand.has_value() && inv.leftHand->defName == goods.defName()) {
			const uint32_t lifted = goods.handOver(room).quantity;
			for (std::optional<ItemStack>* hand : {&inv.leftHand, &inv.rightHand}) {
				if (hand->has_value() && (*hand)->defName == goods.defName()) {
					(*hand)->quantity += lifted;
					(*hand)->askedFor = (*hand)->askedFor || goods.askedFor;
				}
			}
			return goods;
		}
		if (!inv.hasHandsFree(2)) {
			return goods;
		}
		inv.leftHand = stackFrom(goods, room);
		inv.rightHand = inv.leftHand;
		return goods;
	}

	/// The pack slot that makes way for its owner's garment, which stays with them: the last counted stack, food only when
	/// there is nothing else. A thing with an id never goes.
	[[nodiscard]] inline std::optional<size_t> slotToMakeWay(const Inventory& inv, const assets::AssetRegistry& registry) {
		for (const bool food : {false, true}) {
			for (size_t slot = inv.items.size(); slot-- > 0;) {
				const auto* def = registry.getDefinition(inv.items[slot].defName);
				if (inv.items[slot].uniqueItem == kInvalidEntity && (def != nullptr && def->isEdible()) == food) {
					return slot;
				}
			}
		}
		return std::nullopt;
	}

	/// Whether what the hands hold can be put aside for an armful or a crate: a garment in them needs a belt slot, a free
	/// pack slot, or one that makes way (slotToMakeWay), since it is never dropped for one.
	[[nodiscard]] inline bool handsCanBeFreed(const Inventory& inv, const assets::AssetRegistry& registry) {
		bool	 garment = false;
		uint32_t held = 0;
		for (const auto* hand : {&inv.leftHand, &inv.rightHand}) {
			if (hand->has_value()) {
				const auto* def = registry.getDefinition((*hand)->defName);
				garment = garment || (def != nullptr && def->garment != nullptr);
				++held;
			}
		}
		if (!garment) {
			return true;
		}
		const auto onBelt = static_cast<uint32_t>(std::ranges::count_if(inv.belt, [](const auto& slot) { return !slot.has_value(); }));
		const auto counted = static_cast<uint32_t>(std::ranges::count(inv.items, kInvalidEntity, &ItemStack::uniqueItem));
		return held <= onBelt + inv.freeSlots() + counted;
	}

	/// How many units of `defName` a pickup could lift right now: a two-hand good as an armful (growing
	/// one of the same good, or seating a new one once held one-hand items are stowed, so an armful of
	/// another good blocks it; pack slots don't bound it), anything else into the pack, bounded by weight
	/// and slot room. Zero means a pickup now would collect nothing. The Pickup and Withdraw effects size
	/// their take with this, so the AI's no-room gate and what they lift are one rule.
	/// `carriedKg` is carriedCargoMassKg(inv), passed so a caller asking about several items sums it once.
	[[nodiscard]] inline uint32_t
	pickupUnitsThatFit(const Inventory& inv, const assets::AssetRegistry& registry, const std::string& defName, float carriedKg);

	/// pickupUnitsThatFit by interned item id, for the AI, which asks it of every item it weighs.
	[[nodiscard]] inline uint32_t pickupUnitsThatFit(const Inventory& inv, const assets::AssetRegistry& registry, uint32_t item, float carriedKg) {
		const auto*		   def = registry.getDefinitionById(item);
		const std::string& defName = registry.getDefName(item);
		const float		   massKg = registry.itemMassKg(item);
		const uint32_t	   stackCap = Inventory::stackSizeOf(def);
		if (def == nullptr || def->handsRequired < 2) {
			const uint32_t byWeight = massUnitsThatFit(inv.carryCapacityKg - carriedKg, massKg, UINT32_MAX);
			return std::min(byWeight, inv.addableCount(defName, stackCap));
		}
		if (!handsCanBeFreed(inv, registry)) {
			return 0;
		}
		for (const auto* hand : {&inv.leftHand, &inv.rightHand}) {
			if (hand->has_value() && (*hand)->defName != defName && itemIsTwoHand(registry, (*hand)->defName)) {
				return 0;
			}
		}
		const uint32_t held = handHeldQuantity(inv, defName);
		if (held >= stackCap) {
			return 0;
		}
		return std::min(stackCap - held, massUnitsThatFit(inv.carryCapacityKg - carriedKg, massKg, UINT32_MAX));
	}

	inline uint32_t pickupUnitsThatFit(const Inventory& inv, const assets::AssetRegistry& registry, const std::string& defName, float carriedKg) {
		if (!itemIsTwoHand(registry, defName)) {
			const uint32_t byWeight = massUnitsThatFit(inv.carryCapacityKg - carriedKg, registry.getItemMassKg(defName), UINT32_MAX);
			return std::min(byWeight, inv.addableCount(defName));
		}
		if (!handsCanBeFreed(inv, registry)) {
			return 0;
		}
		for (const auto* hand : {&inv.leftHand, &inv.rightHand}) {
			if (hand->has_value() && (*hand)->defName != defName && itemIsTwoHand(registry, (*hand)->defName)) {
				return 0;
			}
		}
		return armfulRoom(inv, registry, defName, carriedKg);
	}

	/// Whether `defName` may hang on the belt: a one-hand tool or garment. Nothing takes other goods off it again, and they
	/// aren't counted there (availableQuantity).
	[[nodiscard]] inline bool hangsOnBelt(const assets::AssetRegistry& registry, const std::string& defName) {
		const auto* def = registry.getDefinition(defName);
		return def != nullptr && !itemIsTwoHand(registry, defName) &&
			   (def->category == assets::ItemCategory::Tool || def->garment != nullptr);
	}

	/// Stow any ONE-hand items held in the hands out of the way so both hands are free for a
	/// two-hand armful. Stow order per slot: belt (hangsOnBelt, if a slot is free) -> pack (a tool whatever is in it weighs) -> drop.
	/// A two-hand item already in the hands (an existing armful mirrored across both hands) is left
	/// alone -- it can't be stowed anywhere, and a fresh two-hand pickup grows it rather than needing
	/// free hands. A stowed tool (an axe) stays valid for the harvest tool-check once belted/packed, so
	/// the colonist keeps working after stowing. `onDrop(goods)` gets rid of whatever neither the
	/// belt nor the pack can take (storeOrDropHeld).
	template <typename DropFn>
	inline void stowHeldOneHandItemsToFreeHands(Inventory& inv, const assets::AssetRegistry& registry, DropFn&& onDrop) {
		auto stowOne = [&](std::optional<ItemStack>& hand) {
			if (!hand.has_value()) {
				return;
			}
			// A two-hand item occupies both hands as one mirrored stack; it can't go to belt/pack and
			// must not be dropped here (it's not in the way of itself). Leave it for addArmful to grow.
			if (ecs::itemIsTwoHand(registry, hand->defName)) {
				return;
			}
			// Read while the hand still holds them, so they count against the cap they have to fit under.
			const uint32_t fits = ecs::cargoUnitsThatFit(inv, registry, hand->defName);
			const auto*	   def = registry.getDefinition(hand->defName);
			const bool	   tool = def != nullptr && def->category == assets::ItemCategory::Tool;
			Goods		   held = liftFrom(hand, hand->quantity);
			// 1. Belt: one tool or garment per slot, quantity 1 (the common held-tool case).
			if (held.quantity() == 1 && hangsOnBelt(registry, held.defName())) {
				held = inv.stowToBelt(std::move(held));
			}
			// 2. Pack: only as many units as fit under the cargo cap, which a tool, being equipment, is no part of.
			held.join(inv.addItem(held.split(tool ? held.quantity() : fits)));
			// 3. What the belt and pack couldn't take goes.
			if (!held.empty()) {
				onDrop(std::move(held));
			}
		};
		stowOne(inv.leftHand);
		stowOne(inv.rightHand);
	}

	/// Whether a colonist could take `item`, a tool, for himself: a hand, a belt slot, or room in the pack for it. No weight
	/// counts, as tools are equipment. A two-hand tool has nowhere to go while he works, so there is none.
	[[nodiscard]] inline bool roomForTool(const Inventory& inv, const assets::AssetRegistry& registry, uint32_t item) {
		const std::string& defName = registry.getDefName(item);
		return !itemIsTwoHand(registry, defName) && (inv.freeHandCount() > 0 || inv.beltHasFreeSlot() || inv.addableCount(defName) > 0);
	}

	/// Seat `goods`, a one-hand item, where a colonist keeps what he is given, whatever they weigh: an empty hand, then a free
	/// belt slot (hangsOnBelt), then the pack. Returns what didn't fit.
	inline Goods seatOneHandItem(Inventory& inv, const assets::AssetRegistry& registry, Goods goods) {
		goods = inv.pickUp(std::move(goods));
		if (hangsOnBelt(registry, goods.defName())) {
			goods = inv.stowToBelt(std::move(goods));
		}
		return inv.addItem(std::move(goods));
	}

	/// Canonical "give an item to a colonist" cascade, weight-respecting at every step.
	/// A fresh output (a crafted good, a gift) lands somewhere sensible instead of being
	/// force-stuffed into one slot. Seating order for a ONE-hand item:
	///   1. an empty hand
	///   2. a free belt slot        (a tool or a garment, when hands are full)
	///   3. the backpack            (stack/slot limited)
	///   4. drop on the ground      (nothing fits) -- via onDrop, at the colonist's position
	/// A TWO-hand item can only ride in the hands (addArmful) or drop; it never enters belt/backpack.
	/// Weight binds throughout: cargoUnitsThatFit gates how many units may be carried before the
	/// carry-weight cap, so an over-weight colonist's output drops rather than exceeding the cap.
	/// `onDrop(goods)` performs the loose-ground drop (the harvest overflow mechanism).
	/// Returns the number of units that ended up carried (hands + belt + backpack); the rest dropped.
	template <typename DropFn>
	inline uint32_t giveItemToColonist(Inventory& inv, const assets::AssetRegistry& registry, Goods goods, DropFn&& onDrop) {
		const uint32_t given = goods.quantity();
		if (given == 0) {
			return 0;
		}

		if (ecs::itemIsTwoHand(registry, goods.defName())) {
			// Two-hand bulk goods live in the hands only; whatever weight/hands can't take drops.
			goods = ecs::addArmful(inv, registry, std::move(goods));
		} else {
			goods.join(ecs::seatOneHandItem(inv, registry, goods.split(ecs::cargoUnitsThatFit(inv, registry, goods.defName()))));
		}

		const uint32_t carried = given - goods.quantity();
		if (!goods.empty()) {
			onDrop(std::move(goods));
		}
		return carried;
	}

} // namespace ecs
