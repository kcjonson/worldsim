#pragma once

// A crop, its seed, and seed in a shared storage container, for the tests of what fields and their workers do with them.

#include "EntityID.h"
#include "EntityPosition.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/StorageConfiguration.h"

#include <assets/AssetRegistry.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <utility>

namespace ecs::test {

	inline constexpr const char* kCrop = "Test_Crop";
	inline constexpr const char* kSeed = "Test_Seed";
	inline constexpr float		 kRipeDegreeDays = 2000.0F; // every stand of it is Ripe by then

	/// A plant sown with `seedPerSquareMeter` of kSeed, which a colonist cuts from it three at a time, and giving one to the square
	/// metre in a field. Returns its id. With no `standWidthMeters` its strips to sow are those to till.
	inline std::uint32_t defineCrop(float seedPerSquareMeter = 0.5F, float standWidthMeters = 0.0F) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition seed;
		seed.defName = kSeed;
		seed.label = "Test Seed";
		seed.category = assets::ItemCategory::Food;
		seed.itemProperties = assets::ItemProperties{};
		seed.itemProperties->stackSize = 20;
		seed.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
		registry.registerTestDefinition(std::move(seed));
		assets::AssetDefinition plant;
		plant.defName = kCrop;
		plant.label = "Test Crop";
		plant.capabilities.harvestable =
			assets::HarvestableCapability{.yieldDefName = kSeed, .amountMin = 3, .amountMax = 3, .durability = 10.0F};
		plant.cultivation.emplace();
		plant.cultivation->seed = {.itemDefName = kSeed, .perSquareMeter = seedPerSquareMeter};
		plant.cultivation->standWidthMeters = standWidthMeters;
		plant.cultivation->product = {.itemDefName = kSeed, .perSquareMeter = 1.0F};
		plant.cultivation->stages = {{.degreeDays = kRipeDegreeDays / 2.0F}}; // it gains none, so a test says when it is ripe
		plant.cultivation->lossPerDay = 0.1F;
		registry.registerTestDefinition(std::move(plant));
		return registry.getDefNameId(kCrop);
	}

	/// A storage container that takes nothing more, holding `units` of kSeed.
	inline EntityID seedStoreAt(World& world, world::WorldPoint where, std::uint32_t units) {
		const EntityID container = world.createEntity();
		setPosition(world, container, where);
		Inventory store = Inventory::createForStorage();
		if (units > 0) {
			store.items.push_back(ItemStack{.defName = kSeed, .quantity = units});
		}
		world.addComponent<Inventory>(container, std::move(store));
		world.addComponent<StorageConfiguration>(container, StorageConfiguration{});
		return container;
	}

	inline void setSeedIn(World& world, EntityID container, std::uint32_t units) {
		world.getComponent<Inventory>(container)->items.assign(1, ItemStack{.defName = kSeed, .quantity = units});
	}

} // namespace ecs::test
