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
#include <string>

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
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
	/// Excludes tools (equipment). Hand slots and backpack are both summed.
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
		// A two-handed item shows in both hands as the same stack; counting both double-
		// counts it. Skip the right hand when it mirrors the left.
		if (inv.rightHand.has_value() &&
			!(inv.leftHand.has_value() && inv.leftHand->defName == inv.rightHand->defName && itemIsTwoHand(registry, inv.rightHand->defName))) {
			addStack(inv.rightHand->defName, inv.rightHand->quantity);
		}
		for (const auto& stack : inv.items) {
			addStack(stack.defName, stack.quantity);
		}
		return total;
	}

	/// How many more units of `defName` fit before hitting the cargo weight cap. Weight is the
	/// only bound here; per-stack count limits live in Inventory (addableCount), and a hand
	/// armful is weight-limited by design, so a massless item is unbounded.
	[[nodiscard]] inline uint32_t cargoUnitsThatFit(const Inventory& inv, const assets::AssetRegistry& registry, const std::string& defName) {
		const float remaining = inv.carryCapacityKg - carriedCargoMassKg(inv, registry);
		return massUnitsThatFit(remaining, registry.getItemMassKg(defName), UINT32_MAX);
	}

	/// Visit the def name of each item the inventory holds, as a tool counts held: in a hand, on the belt, or stowed in
	/// the backpack (a stack of at least one), until `visit` returns false. Whether it ran to the end.
	template <typename Visit>
	bool forEachHeldItem(const Inventory& inv, Visit&& visit) {
		for (const auto* hand : {&inv.leftHand, &inv.rightHand}) {
			if (hand->has_value() && !visit((*hand)->defName)) {
				return false;
			}
		}
		for (const auto& slot : inv.belt) {
			if (slot.has_value() && !visit(slot->defName)) {
				return false;
			}
		}
		for (const auto& stack : inv.items) {
			if (stack.quantity > 0 && !visit(stack.defName)) {
				return false;
			}
		}
		return true;
	}

	/// Does the inventory hold an item that provides `toolType` (e.g. "Axe")? Empty toolType always passes (the work
	/// needs no tool).
	[[nodiscard]] inline bool
	inventoryHoldsToolType(const Inventory& inv, const assets::AssetRegistry& registry, const std::string& toolType) {
		if (toolType.empty()) {
			return true;
		}
		return !forEachHeldItem(inv, [&](const std::string& defName) {
			return registry.getToolType(registry.getDefNameId(defName)) != toolType;
		});
	}

	/// The tool type a cut of `definition` needs; empty when it needs none or is no harvestable. The one reading of the
	/// tool gate: the decision's cut, the harvest as it starts, and a mark's wait (MarkSystem) all ask it.
	[[nodiscard]] inline const std::string& toolToCut(const assets::AssetDefinition* definition) {
		static const std::string kNone;
		return definition != nullptr && definition->capabilities.harvestable.has_value() ? definition->capabilities.harvestable->requiredToolType
																						   : kNone;
	}

	/// Whether `inv` holds the tool a cut of `definition` needs.
	[[nodiscard]] inline bool holdsToolToCut(const Inventory& inv, const assets::AssetRegistry& registry, const assets::AssetDefinition* definition) {
		return inventoryHoldsToolType(inv, registry, toolToCut(definition));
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

	/// Quantity of `defName` held in the hands. A two-hand item mirrors across both hands; it is
	/// counted once (right skipped when it mirrors the left), matching carriedCargoMassKg.
	[[nodiscard]] inline uint32_t handHeldQuantity(const Inventory& inv, const std::string& defName) {
		uint32_t qty = 0;
		if (inv.leftHand.has_value() && inv.leftHand->defName == defName) {
			qty += inv.leftHand->quantity;
		}
		if (inv.rightHand.has_value() && inv.rightHand->defName == defName &&
			!(inv.leftHand.has_value() && inv.leftHand->defName == defName && itemIsTwoHand(assets::AssetRegistry::Get(), defName))) {
			qty += inv.rightHand->quantity;
		}
		return qty;
	}

	/// Total `defName` a colonist can draw on: backpack plus hands. Callers that read materials
	/// (craft input, haul, deposit) must use this so hand-carried two-hand goods are seen.
	[[nodiscard]] inline uint32_t availableQuantity(const Inventory& inv, const std::string& defName) {
		return inv.getQuantity(defName) + handHeldQuantity(inv, defName);
	}

	/// Remove up to `quantity` of `defName` from the hands. A two-hand item mirrors across both hands
	/// (both decrement together and clear together); one-hand units drain from each hand in turn, so a
	/// unit in each hand is two units. Returns the amount removed.
	inline uint32_t removeFromHands(Inventory& inv, const std::string& defName, uint32_t quantity) {
		const bool inLeft = inv.leftHand.has_value() && inv.leftHand->defName == defName;
		const bool inRight = inv.rightHand.has_value() && inv.rightHand->defName == defName;
		if (!inLeft && !inRight) {
			return 0;
		}
		if (inLeft && inRight && itemIsTwoHand(assets::AssetRegistry::Get(), defName)) {
			const uint32_t toRemove = std::min(quantity, inv.leftHand->quantity);
			inv.leftHand->quantity -= toRemove;
			inv.rightHand->quantity = inv.leftHand->quantity; // stay mirrored
			if (inv.leftHand->quantity == 0) {
				inv.leftHand.reset();
				inv.rightHand.reset();
			}
			return toRemove;
		}
		uint32_t removed = 0;
		for (auto* hand : {&inv.rightHand, &inv.leftHand}) {
			if (removed >= quantity || !hand->has_value() || (*hand)->defName != defName) {
				continue;
			}
			const uint32_t toRemove = std::min(quantity - removed, (*hand)->quantity);
			(*hand)->quantity -= toRemove;
			removed += toRemove;
			if ((*hand)->quantity == 0) {
				hand->reset();
			}
		}
		return removed;
	}

	/// Remove up to `quantity` of `defName` from what availableQuantity counts: the pack first, then the
	/// hands, so a unit held ready is the last to go. A two-hand armful comes off both hands as one stack
	/// (removeFromHands); Inventory::addItem does not refuse a two-hand good, so one a caller put in the pack
	/// is counted and removed like any other. Returns the amount removed.
	inline uint32_t removeAvailable(Inventory& inv, const std::string& defName, uint32_t quantity) {
		const uint32_t fromPack = inv.removeItem(defName, quantity);
		return fromPack < quantity ? fromPack + removeFromHands(inv, defName, quantity - fromPack) : fromPack;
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
	/// armfulRoom and keeps the two-hand mirror in sync. Returns the amount lifted.
	inline uint32_t addArmful(Inventory& inv, const assets::AssetRegistry& registry, const std::string& defName, uint32_t quantity) {
		const uint32_t lifted = std::min(quantity, armfulRoom(inv, registry, defName, carriedCargoMassKg(inv, registry)));
		if (lifted == 0) {
			return 0;
		}
		if (inv.leftHand.has_value() && inv.leftHand->defName == defName) {
			inv.leftHand->quantity += lifted;
			if (inv.rightHand.has_value() && inv.rightHand->defName == defName) {
				inv.rightHand->quantity += lifted;
			}
			return lifted;
		}
		if (!inv.hasHandsFree(2)) {
			return 0;
		}
		inv.leftHand = ItemStack{defName, lifted};
		inv.rightHand = ItemStack{defName, lifted};
		return lifted;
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
		for (const auto* hand : {&inv.leftHand, &inv.rightHand}) {
			if (hand->has_value() && (*hand)->defName != defName && itemIsTwoHand(registry, (*hand)->defName)) {
				return 0;
			}
		}
		return armfulRoom(inv, registry, defName, carriedKg);
	}

	/// Stow any ONE-hand items held in the hands out of the way so both hands are free for a
	/// two-hand armful. Stow order per slot: belt (if a slot is free) -> pack (by weight) -> drop.
	/// A two-hand item already in the hands (an existing armful mirrored across both hands) is left
	/// alone -- it can't be stowed anywhere, and a fresh two-hand pickup grows it rather than needing
	/// free hands. A stowed tool (an axe) stays valid for the harvest tool-check once belted/packed, so
	/// the colonist keeps working after stowing. `onDrop(defName, count)` performs the loose-ground drop
	/// for whatever neither the belt nor the pack can take.
	template <typename DropFn>
	inline void stowHeldOneHandItemsToFreeHands(Inventory& inv, const assets::AssetRegistry& registry, DropFn&& onDrop) {
		auto stowOne = [&](std::optional<ItemStack>& hand) {
			if (!hand.has_value()) {
				return;
			}
			const std::string defName  = hand->defName;
			const uint32_t	  quantity = hand->quantity;
			// A two-hand item occupies both hands as one mirrored stack; it can't go to belt/pack and
			// must not be dropped here (it's not in the way of itself). Leave it for addArmful to grow.
			if (ecs::itemIsTwoHand(registry, defName)) {
				return;
			}
			// 1. Belt: one one-hand item per slot, quantity 1 (the common held-tool case).
			if (quantity == 1 && inv.stowToBelt(defName)) {
				hand.reset();
				return;
			}
			// 2. Pack: weight-respecting, only as many units as fit under the cargo cap.
			const uint32_t fits	 = ecs::cargoUnitsThatFit(inv, registry, defName);
			const uint32_t toPack = std::min(quantity, fits);
			const uint32_t packed = toPack > 0 ? inv.addItem(defName, toPack) : 0U;
			// 3. Ground: whatever the belt and pack couldn't take drops at the colonist's feet.
			const uint32_t dropped = quantity - packed;
			if (dropped > 0) {
				onDrop(defName, dropped);
			}
			hand.reset();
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

	/// Seat `quantity` units of a one-hand item where a colonist keeps what he is given, whatever they weigh: an empty hand,
	/// then a free belt slot, then the pack. Returns the units seated.
	inline uint32_t seatOneHandItem(Inventory& inv, const std::string& defName, uint32_t quantity) {
		uint32_t seated = 0;
		while (seated < quantity && inv.freeHandCount() > 0) {
			(inv.rightHand.has_value() ? inv.leftHand : inv.rightHand) = ItemStack{defName, 1};
			++seated;
		}
		while (seated < quantity && inv.stowToBelt(defName)) {
			++seated;
		}
		return seated < quantity ? seated + inv.addItem(defName, quantity - seated) : seated;
	}

	/// Canonical "give an item to a colonist" cascade, weight-respecting at every step.
	/// A fresh output (a crafted tool, a gift) lands somewhere sensible instead of being
	/// force-stuffed into one slot. Seating order for a ONE-hand item:
	///   1. an empty hand           (so a just-made axe is actually held)
	///   2. a free belt slot        (quick-draw stow when hands are full)
	///   3. the backpack            (stack/slot limited)
	///   4. drop on the ground      (nothing fits) -- via onDrop, at the colonist's position
	/// A TWO-hand item can only ride in the hands (addArmful) or drop; it never enters belt/backpack.
	/// Weight binds throughout: cargoUnitsThatFit gates how many units may be carried before the
	/// carry-weight cap, so an over-weight colonist's output drops rather than exceeding the cap. A tool
	/// is equipment and weighs nothing here, so a loaded crafter keeps the axe he made.
	/// `onDrop(defName, count)` performs the loose-ground drop (the harvest overflow mechanism).
	/// Returns the number of units that ended up carried (hands + belt + backpack); the rest dropped.
	template <typename DropFn>
	inline uint32_t giveItemToColonist(
		Inventory& inv, const assets::AssetRegistry& registry, const std::string& defName, uint32_t quantity, DropFn&& onDrop
	) {
		if (quantity == 0) {
			return 0;
		}

		// Two-hand bulk goods live in the hands only; whatever weight/hands can't take drops.
		if (ecs::itemIsTwoHand(registry, defName)) {
			const uint32_t carried	 = ecs::addArmful(inv, registry, defName, quantity);
			const uint32_t remainder = quantity - carried;
			if (remainder > 0) {
				onDrop(defName, remainder);
			}
			return carried;
		}

		const auto*	   def = registry.getDefinition(defName);
		const bool	   tool = def != nullptr && def->category == assets::ItemCategory::Tool;
		const uint32_t toCarry = tool ? quantity : std::min(quantity, ecs::cargoUnitsThatFit(inv, registry, defName));
		const uint32_t carried = ecs::seatOneHandItem(inv, defName, toCarry);

		const uint32_t dropped = quantity - carried;
		if (dropped > 0) {
			onDrop(defName, dropped);
		}
		return carried;
	}

} // namespace ecs
