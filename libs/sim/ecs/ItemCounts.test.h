#pragma once

// Goods in tests, by name and count. A test fills and empties an inventory through these, which read as the Inventory
// member does with the inventory first, and answer how many units moved:
//   addItem(inventory, "Berry", 3)
// They're found through their Inventory argument, so a file outside ecs calls them unqualified too.

#include "DropResourceCallback.h"
#include "EntityID.h"
#include "Goods.h"
#include "InventoryMass.h"
#include "WorldSource.h"
#include "components/Inventory.h"

#include <assets/AssetRegistry.h>

#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <string>
#include <utility>

namespace ecs {

	/// How many units `goods` holds, which end here.
	inline uint32_t unitsOf(Goods goods) {
		return goods.handOver(goods.quantity());
	}

	inline uint32_t addItem(Inventory& inventory, const std::string& defName, uint32_t quantity) {
		return quantity - unitsOf(inventory.addItem(Goods::lifted(defName, quantity)));
	}

	inline uint32_t removeItem(Inventory& inventory, const std::string& defName, uint32_t quantity) {
		return unitsOf(inventory.removeItem(defName, quantity));
	}

	/// One unit into the hands. Whether they took it.
	inline bool pickUp(Inventory& inventory, const std::string& defName, uint8_t handsRequired = 1) {
		return unitsOf(inventory.pickUp(Goods::lifted(defName, 1), handsRequired)) == 0;
	}

	/// One unit onto the belt. Whether it had a slot.
	inline bool stowToBelt(Inventory& inventory, const std::string& defName) {
		return unitsOf(inventory.stowToBelt(Goods::lifted(defName, 1))) == 0;
	}

	inline uint32_t addArmful(Inventory& inventory, const assets::AssetRegistry& registry, const std::string& defName, uint32_t quantity) {
		return quantity - unitsOf(addArmful(inventory, registry, Goods::lifted(defName, quantity)));
	}

	inline void makeLoosePile(World& world, EntityID entity, uint32_t defNameId, world::WorldPoint position, uint32_t quantity) {
		makeLoosePile(world, entity, position, Goods::lifted(assets::AssetRegistry::Get().getDefName(defNameId), quantity));
	}

	/// A drop callback that ends the goods and tells `landed` what they were: (defName, at, quantity, fallback).
	template <typename Landed>
	[[nodiscard]] DropResourceCallback countedDrops(Landed landed) {
		return [landed = std::move(landed)](Goods goods, world::WorldPoint at, world::WorldPoint fallback) mutable {
			const std::string defName = goods.defName();
			landed(defName, at, unitsOf(std::move(goods)), fallback);
		};
	}

} // namespace ecs
