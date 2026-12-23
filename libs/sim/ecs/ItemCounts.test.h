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

	/// Units of a counted item a test puts somewhere, made in no world. A unique item is made in one, by makeGoods.
	struct GoodsForTest {
		static Goods of(const std::string& defName, uint32_t quantity) { return Goods{defName, quantity}; }
	};

	/// How many units `goods` holds, which end here.
	inline uint32_t unitsOf(Goods goods) {
		const uint32_t units = goods.quantity();
		while (!goods.empty()) {
			(void)goods.handOver(goods.quantity());
		}
		return units;
	}

	inline uint32_t addItem(Inventory& inventory, const std::string& defName, uint32_t quantity) {
		return quantity - unitsOf(inventory.addItem(GoodsForTest::of(defName, quantity)));
	}

	/// addItem of a unique item, made in `world`. The units that fitted; what didn't is spent.
	inline uint32_t addItem(World& world, Inventory& inventory, const std::string& defName, uint32_t quantity) {
		return quantity - spend(world, inventory.addItem(makeGoods(world, defName, quantity)));
	}

	inline uint32_t removeItem(Inventory& inventory, const std::string& defName, uint32_t quantity) {
		return unitsOf(inventory.removeItem(defName, quantity));
	}

	/// One unit into the hands. Whether they took it.
	inline bool pickUp(Inventory& inventory, const std::string& defName, uint8_t handsRequired = 1) {
		return unitsOf(inventory.pickUp(GoodsForTest::of(defName, 1), handsRequired)) == 0;
	}

	/// pickUp of a unique item, made in `world`.
	inline bool pickUp(World& world, Inventory& inventory, const std::string& defName, uint8_t handsRequired = 1) {
		return spend(world, inventory.pickUp(makeGoods(world, defName, 1), handsRequired)) == 0;
	}

	/// One unit onto the belt. Whether it had a slot.
	inline bool stowToBelt(Inventory& inventory, const std::string& defName) {
		return unitsOf(inventory.stowToBelt(GoodsForTest::of(defName, 1))) == 0;
	}

	/// stowToBelt of a unique item, made in `world`.
	inline bool stowToBelt(World& world, Inventory& inventory, const std::string& defName) {
		return spend(world, inventory.stowToBelt(makeGoods(world, defName, 1))) == 0;
	}

	/// One unique item for a slot a test fills directly, made in `world`.
	inline ItemStack stackOf(World& world, const std::string& defName) {
		Goods goods = makeGoods(world, defName, 1);
		return stackFrom(goods, 1);
	}

	/// What the hands lifted; addArmful gives back what they didn't.
	inline uint32_t liftArmful(Inventory& inventory, const assets::AssetRegistry& registry, const std::string& defName, uint32_t quantity) {
		return quantity - unitsOf(addArmful(inventory, registry, GoodsForTest::of(defName, quantity)));
	}

	inline void makeLoosePile(World& world, EntityID entity, uint32_t defNameId, world::WorldPoint position, uint32_t quantity) {
		makeLoosePile(world, entity, position, makeGoods(world, assets::AssetRegistry::Get().getDefName(defNameId), quantity));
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
