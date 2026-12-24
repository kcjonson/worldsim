#include "scenes/game/dev/GarmentMoves.h"

#include "scenes/game/dev/GiveShortfall.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <ecs/ColonyClothing.h>
#include <ecs/Goods.h>
#include <ecs/StorageChanges.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/UniqueItem.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <optional>
#include <utility>

namespace world_sim {

	namespace {
		struct Found {
			const assets::AssetDefinition* definition = nullptr;
			ecs::EntityID				   holder = ecs::kInvalidEntity;
			ecs::ItemPlace				   place = ecs::ItemPlace::Pack;
		};

		std::string numbered(ecs::EntityID entity) {
			return "#" + std::to_string(static_cast<unsigned long long>(entity));
		}

		/// Where `garment` is, or why it can't be moved from there.
		std::string find(const ecs::World& world, ecs::EntityID garment, Found& found) {
			const auto* item = world.getComponent<ecs::UniqueItem>(garment);
			found.definition = item != nullptr ? assets::AssetRegistry::Get().getDefinition(item->defName) : nullptr;
			if (found.definition == nullptr || found.definition->garment == nullptr) {
				return numbered(garment) + " is no garment";
			}
			const std::optional<ecs::ItemWhere> where = ecs::findItem(world, garment);
			if (!where.has_value() || (where->place != ecs::ItemPlace::Worn && where->place != ecs::ItemPlace::Pack) ||
				!world.hasComponent<ecs::Inventory>(where->holder)) {
				return numbered(garment) + " is not worn, in a pack, or in a storage container";
			}
			found.holder = where->holder;
			found.place = where->place;
			return {};
		}

		ecs::Goods lift(ecs::World& world, ecs::EntityID garment, const Found& found) {
			if (found.place == ecs::ItemPlace::Worn) {
				return ecs::takeOff(world, found.holder, garment);
			}
			auto&		inventory = *world.getComponent<ecs::Inventory>(found.holder);
			const auto	slot = std::ranges::find(inventory.items, garment, &ecs::ItemStack::uniqueItem);
			ecs::Goods	lifted = inventory.takeFromSlot(static_cast<std::size_t>(slot - inventory.items.begin()), 1);
			if (world.hasComponent<ecs::StorageConfiguration>(found.holder)) {
				ecs::storageChanged(world);
			}
			return lifted;
		}

		/// `garment` goes on, and what comes off goes in the pack, which has room for it.
		void putOnAndPack(ecs::World& world, ecs::EntityID colonist, ecs::Goods garment) {
			ecs::Inventory& inventory = *world.getComponent<ecs::Inventory>(colonist);
			for (ecs::Goods& off : ecs::putOn(world, colonist, std::move(garment))) {
				const ecs::Goods left = inventory.addItem(std::move(off));
				assert(left.empty() && "a garment that came off has no slot");
			}
		}

		constexpr const char* kNoRoomForOff = "their pack has no room for what comes off";
	} // namespace

	std::string wearNewGarment(ecs::World& world, ecs::EntityID colonist, const std::string& garment, const std::string& madeOf) {
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* definition = registry.getDefinition(garment);
		if (definition == nullptr || definition->garment == nullptr) {
			return "'" + garment + "' is no garment";
		}
		if (std::string refusal = giveMadeOfRefusal(*definition, registry.getDefinition(madeOf), madeOf); !refusal.empty()) {
			return refusal;
		}
		const ecs::Inventory& inventory = *world.getComponent<ecs::Inventory>(colonist);
		if (ecs::wouldComeOff(inventory, garment).size() > inventory.freeSlots()) {
			return kNoRoomForOff;
		}
		putOnAndPack(world, colonist, ecs::makeGoods(world, garment, 1, materialGiven(garment, madeOf)));
		return {};
	}

	std::string wearGarmentItem(ecs::World& world, ecs::EntityID colonist, ecs::EntityID garment) {
		Found found;
		if (std::string refusal = find(world, garment, found); !refusal.empty()) {
			return refusal;
		}
		if (found.place == ecs::ItemPlace::Worn && found.holder == colonist) {
			return "they have " + numbered(garment) + " on";
		}
		const ecs::Inventory& inventory = *world.getComponent<ecs::Inventory>(colonist);
		const std::uint32_t	  room = inventory.freeSlots() + (found.holder == colonist ? 1U : 0U);
		if (ecs::wouldComeOff(inventory, found.definition->defName).size() > room) {
			return kNoRoomForOff;
		}
		putOnAndPack(world, colonist, lift(world, garment, found));
		return {};
	}

	std::string stowGarmentItem(ecs::World& world, ecs::EntityID garment, ecs::EntityID holder) {
		Found found;
		if (std::string refusal = find(world, garment, found); !refusal.empty()) {
			return refusal;
		}
		const bool storage = world.hasComponent<ecs::StorageConfiguration>(holder);
		auto*	   inventory = world.getComponent<ecs::Inventory>(holder);
		if (inventory == nullptr || (!storage && !world.hasComponent<ecs::Colonist>(holder))) {
			return numbered(holder) + " is no colonist or storage container";
		}
		if (storage) {
			const auto* appearance = world.getComponent<ecs::Appearance>(holder);
			const auto* container = appearance != nullptr ? assets::AssetRegistry::Get().getDefinition(appearance->defName) : nullptr;
			if (std::string refusal = storageHoldsRefusal(container, found.definition->defName, found.definition->category); !refusal.empty()) {
				return refusal;
			}
		}
		if (found.place == ecs::ItemPlace::Pack && found.holder == holder) {
			return numbered(garment) + " is in there";
		}
		if (!inventory->canAdd(found.definition->defName)) {
			return giveShortfallReason(*inventory, found.definition->defName, "pack");
		}
		const ecs::Goods left = inventory->addItem(lift(world, garment, found));
		assert(left.empty() && "a garment has no slot in an inventory with room for it");
		if (storage) {
			ecs::storageChanged(world);
		}
		ecs::garmentMoved(world, garment);
		return {};
	}

} // namespace world_sim
