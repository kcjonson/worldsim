#include "ResourcesAdapter.h"

#include "ItemLabel.h"

#include <assets/AssetRegistry.h>
#include <ecs/Ownership.h>
#include <ecs/World.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Transform.h>

#include <algorithm>
#include <map>
#include <string>
#include <utility>

namespace world_sim::adapters {

StorageResourcesData getStorageResources(ecs::World& world, const assets::AssetRegistry& registry) {
	StorageResourcesData data;

	std::map<std::pair<std::string, std::string>, uint32_t> totals; // by defName and what it is made of
	for (auto [entity, storageConfig, location, inventory] : world.view<ecs::StorageConfiguration, ecs::Location, ecs::Inventory>()) {
		(void)entity;
		(void)storageConfig;
		(void)location;
		++data.containerCount;
		for (const auto& stack : inventory.items) {
			// Never a blank or zero-count HUD row, and what is somebody's is no stock of the colony's.
			if (stack.defName.empty() || stack.quantity == 0 || !ecs::mayTake(world, ecs::kInvalidEntity, stack.uniqueItem)) {
				continue;
			}
			totals[{stack.defName, materialOf(world, stack.uniqueItem)}] += stack.quantity;
		}
	}

	data.rows.reserve(totals.size());
	for (const auto& [kind, count] : totals) {
		const auto& [defName, material] = kind;
		data.rows.push_back(ResourceRowData{defName + (material.empty() ? "" : "." + material), kindLabel(registry, defName, material), count});
	}
	std::sort(data.rows.begin(), data.rows.end(), [](const ResourceRowData& a, const ResourceRowData& b) {
		if (a.count != b.count) {
			return a.count > b.count;
		}
		return a.displayName < b.displayName;
	});

	return data;
}

} // namespace world_sim::adapters
