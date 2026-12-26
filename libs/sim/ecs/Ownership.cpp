#include "Ownership.h"

#include "ColonyMembership.h"
#include "InventoryMass.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Owner.h"
#include "components/UniqueItem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <algorithm>
#include <optional>

namespace ecs {

	namespace {
		/// What a take of `defName` by name may have: a shared stack nobody else has claimed by its id.
		[[nodiscard]] auto freeByName(const World& world, const std::string& defName, const ItemsClaimed& claimed) {
			return [&world, &defName, &claimed](const ItemStack& stack) {
				return stack.defName == defName && mayTake(world, kInvalidEntity, stack.uniqueItem) && !claimed.holderOf(stack.uniqueItem).has_value();
			};
		}

		/// The tool type of the unique item `item`; empty for anything else.
		[[nodiscard]] std::string toolTypeOf(const World& world, EntityID item) {
			const auto*					 thing = world.getComponent<UniqueItem>(item);
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			return thing != nullptr ? registry.getToolType(registry.getDefNameId(thing->defName)) : std::string{};
		}
	} // namespace

	bool canHaveOwner(const assets::AssetDefinition* definition) {
		return definition != nullptr && (definition->garment != nullptr || !definition->toolType.empty() ||
										 definition->capabilities.sleepable.has_value() || definition->capabilities.storage.has_value());
	}

	std::optional<ClaimHolder> ItemsClaimed::holderOf(EntityID item) const {
		return index != nullptr && item != kInvalidEntity ? index->useHolder(ClaimTarget::entity(item), self) : std::nullopt;
	}

	bool mayTake(const World& world, EntityID colonist, EntityID item) {
		if (item == kInvalidEntity) {
			return true;
		}
		const EntityID owner = ownerOf(world, item);
		return owner == kInvalidEntity || owner == colonist;
	}

	uint32_t sharedQuantity(const World& world, const Inventory& inventory, const std::string& defName, const ItemsClaimed& claimed) {
		const auto free = freeByName(world, defName, claimed);
		uint64_t   total = unitsInHands(inventory, free);
		for (const ItemStack& stack : inventory.items) {
			total += free(stack) ? stack.quantity : 0U;
		}
		return static_cast<uint32_t>(std::min<uint64_t>(total, UINT32_MAX));
	}

	Goods removeShared(const World& world, Inventory& inventory, const std::string& defName, uint32_t quantity, const ItemsClaimed& claimed) {
		const auto free = freeByName(world, defName, claimed);
		Goods	   removed;
		// From the back, so erasing an emptied slot doesn't disturb the walk.
		for (size_t slot = inventory.items.size(); slot-- > 0 && removed.quantity() < quantity;) {
			if (free(inventory.items[slot])) {
				removed.join(inventory.takeFromSlot(slot, quantity - removed.quantity()));
			}
		}
		removed.join(takeFromHands(inventory, quantity - removed.quantity(), free));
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
		for (std::optional<ItemStack>& slot : inventory.belt) {
			if (slot.has_value() && slot->uniqueItem == item) {
				return liftFrom(slot, 1);
			}
		}
		return takeFromHands(inventory, 1, [item](const ItemStack& stack) { return stack.uniqueItem == item; });
	}

	bool ownsTool(const World& world, EntityID colonist, std::string_view toolType) {
		bool ownsOne = false;
		world.visitEach<Owner>([&](EntityID thing, const Owner& owner) {
			ownsOne = owner.colonist == colonist && toolTypeOf(world, thing) == toolType &&
					  !itemIsTwoHand(assets::AssetRegistry::Get(), world.getComponent<UniqueItem>(thing)->defName);
			return !ownsOne;
		});
		return ownsOne;
	}

	void ownToolEquipped(World& world, EntityID colonist, EntityID item) {
		const std::string toolType = toolTypeOf(world, item);
		if (toolType.empty() || ownerOf(world, item) != kInvalidEntity || !isColonyMember(world, colonist)) {
			return;
		}
		if (!ownsTool(world, colonist, toolType)) {
			setOwner(world, item, colonist);
		}
	}

	bool anyOwned(const World& world, const Goods& goods) {
		return std::ranges::any_of(goods.uniqueItems(), [&world](EntityID item) { return ownerOf(world, item) != kInvalidEntity; });
	}

} // namespace ecs
