#include "ColonyStock.h"

#include "AIDecisionSystem.h"
#include "GoalSystemHelpers.h"

#include "../World.h"
#include "../components/Memory.h"
#include "../components/StorageConfiguration.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

namespace ecs {

	uint32_t unitsAboveMinimum(const World& world, const assets::AssetRegistry& registry, const queries::KnownStorageContainer& stored) {
		const auto*	   config = world.getComponent<StorageConfiguration>(stored.storageContainer);
		const auto*	   item = registry.getDefinitionById(stored.item);
		const uint32_t minimum = config != nullptr && item != nullptr ? config->getMinAmountFor(item->defName, item->category) : 0U;
		return stored.quantity > minimum ? stored.quantity - minimum : 0U;
	}

	std::vector<queries::KnownStorageContainer> collectFetchableStores(World& world, const assets::AssetRegistry& registry) {
		ColonyStorageKnowledge						knowledge;
		std::vector<queries::KnownStorageContainer> stores;
		listStorageContainers(world, registry, knowledge, stores);
		std::erase_if(stores, [&](queries::KnownStorageContainer& stored) {
			stored.quantity = unitsAboveMinimum(world, registry, stored);
			return stored.packaged || stored.nowhereToStand || stored.quantity == 0;
		});
		return stores;
	}

	std::unordered_set<uint32_t> collectLooseSources(World& world) {
		std::unordered_set<uint32_t> loose;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			const auto carryables = memory.definitionsWith(assets::CapabilityType::Carryable);
			loose.insert(carryables.begin(), carryables.end());
		}
		return loose;
	}

	std::unordered_set<uint32_t> collectColonyStock(World& world, const assets::AssetRegistry& registry) {
		std::unordered_set<uint32_t> stock = collectLooseSources(world);
		for (const queries::KnownStorageContainer& stored : collectFetchableStores(world, registry)) {
			// Only what can be carried is fetched.
			if (registry.hasCapability(stored.item, assets::CapabilityType::Carryable)) {
				stock.insert(stored.item);
			}
		}
		return stock;
	}

} // namespace ecs
