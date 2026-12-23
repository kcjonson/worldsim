#include "Ownership.h"

#include "ClaimIndex.h"
#include "InventoryMass.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Inventory.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <array>
#include <optional>

namespace ecs {

	namespace {
		[[nodiscard]] bool sharedStack(const World& world, const ItemStack& stack, const std::string& defName) {
			return stack.defName == defName && mayTake(world, kInvalidEntity, stack.uniqueItem);
		}

		/// A two-hand item shows in both hands as one stack.
		[[nodiscard]] bool mirrored(const Inventory& inventory) {
			return inventory.leftHand.has_value() && inventory.rightHand.has_value() &&
				   inventory.leftHand->defName == inventory.rightHand->defName &&
				   itemIsTwoHand(assets::AssetRegistry::Get(), inventory.leftHand->defName);
		}
	} // namespace

	bool mayTake(const World& world, EntityID colonist, EntityID item) {
		if (item == kInvalidEntity) {
			return true;
		}
		const EntityID owner = ownerOf(world, item);
		return owner == kInvalidEntity || owner == colonist;
	}

	uint32_t sharedQuantity(const World& world, const Inventory& inventory, const std::string& defName) {
		uint64_t total = 0;
		for (const ItemStack& stack : inventory.items) {
			total += sharedStack(world, stack, defName) ? stack.quantity : 0U;
		}
		if (inventory.leftHand.has_value() && sharedStack(world, *inventory.leftHand, defName)) {
			total += inventory.leftHand->quantity;
		}
		if (inventory.rightHand.has_value() && !mirrored(inventory) && sharedStack(world, *inventory.rightHand, defName)) {
			total += inventory.rightHand->quantity;
		}
		return static_cast<uint32_t>(std::min<uint64_t>(total, UINT32_MAX));
	}

	Goods removeShared(const World& world, Inventory& inventory, const std::string& defName, uint32_t quantity, const ClaimIndex* claims) {
		const auto free = [&](const ItemStack& stack) {
			return sharedStack(world, stack, defName) &&
				   (claims == nullptr || stack.uniqueItem == kInvalidEntity || !claims->useHolder(ClaimTarget::entity(stack.uniqueItem), {}).has_value());
		};
		Goods removed;
		// From the back, so erasing an emptied slot doesn't disturb the walk.
		for (size_t slot = inventory.items.size(); slot-- > 0 && removed.quantity() < quantity;) {
			if (free(inventory.items[slot])) {
				removed.join(inventory.takeFromSlot(slot, quantity - removed.quantity()));
			}
		}
		if (mirrored(inventory)) {
			if (free(*inventory.leftHand)) {
				removed.join(liftFrom(inventory.leftHand, quantity - removed.quantity()));
				inventory.rightHand = inventory.leftHand;
			}
			return removed;
		}
		for (std::optional<ItemStack>* hand : {&inventory.rightHand, &inventory.leftHand}) {
			if (hand->has_value() && free(**hand)) {
				removed.join(liftFrom(*hand, quantity - removed.quantity()));
			}
		}
		return removed;
	}

	bool holdsItem(const Inventory& inventory, EntityID item) {
		const auto isIt = [item](const std::optional<ItemStack>& slot) { return slot.has_value() && slot->uniqueItem == item; };
		return item != kInvalidEntity && (isIt(inventory.leftHand) || isIt(inventory.rightHand) || std::ranges::any_of(inventory.belt, isIt) ||
										  std::ranges::find(inventory.items, item, &ItemStack::uniqueItem) != inventory.items.end());
	}

	Goods takeItem(Inventory& inventory, EntityID item) {
		if (item == kInvalidEntity) {
			return {};
		}
		for (size_t slot = 0; slot < inventory.items.size(); ++slot) {
			if (inventory.items[slot].uniqueItem == item) {
				return inventory.takeFromSlot(slot, 1);
			}
		}
		for (std::optional<ItemStack>* slot : {&inventory.belt[0], &inventory.belt[1], &inventory.rightHand, &inventory.leftHand}) {
			if (!slot->has_value() || (*slot)->uniqueItem != item) {
				continue;
			}
			const bool bothHands = slot == &inventory.rightHand && mirrored(inventory);
			Goods	   taken = liftFrom(*slot, 1);
			if (bothHands) {
				inventory.leftHand.reset();
			}
			return taken;
		}
		return {};
	}

	bool anyOwned(const World& world, const Goods& goods) {
		return std::ranges::any_of(goods.uniqueItems(), [&world](EntityID item) { return ownerOf(world, item) != kInvalidEntity; });
	}

} // namespace ecs
