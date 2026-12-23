#include "ColonyStock.h"

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "GoalSystemHelpers.h"

#include "../World.h"
#include "../components/Memory.h"
#include "../components/StorageConfiguration.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <algorithm>

namespace ecs {

	uint32_t unitsAboveMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item, uint32_t held) {
		const auto*	   config = world.getComponent<StorageConfiguration>(storageContainer);
		const auto*	   definition = registry.getDefinitionById(item);
		const uint32_t minimum = config != nullptr && definition != nullptr ? config->getMinAmountFor(definition->defName, definition->category) : 0U;
		return held > minimum ? held - minimum : 0U;
	}

	std::vector<queries::KnownStorageContainer> collectFetchableStores(World& world, const assets::AssetRegistry& registry) {
		ColonyStorageKnowledge						knowledge;
		std::vector<queries::KnownStorageContainer> stores;
		listStorageContainers(world, registry, knowledge, stores);
		for (queries::KnownStorageContainer& stored : stores) {
			stored.quantity = unitsAboveMinimum(world, registry, stored.storageContainer, stored.item, stored.quantity);
		}
		std::erase_if(stores, [](const queries::KnownStorageContainer& stored) {
			return stored.owner != kInvalidEntity || stored.packaged || stored.nowhereToStand || stored.quantity == 0;
		});
		return stores;
	}

	std::unordered_set<uint32_t> collectLooseSources(World& world) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const auto*					 actions = world.tryGetSystem<ActionSystem>();
		std::unordered_set<uint32_t> loose;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			for (const uint32_t item : memory.definitionsWith(assets::CapabilityType::Carryable)) {
				const auto* definition = registry.getDefinitionById(item);
				const bool	canHaveOwner = actions != nullptr && definition != nullptr && definition->isUniqueItem();
				if (loose.contains(item)) {
					continue;
				}
				// Counted goods are always shared. What he remembers and has gone still counts, as he will walk there for it.
				const bool shared = !canHaveOwner || std::ranges::any_of(memory.rememberedOfDefinition(item)->keys, [&](const PlaceKey& key) {
					const world::WorldPoint at = memory.getWorldEntity(key)->position;
					return actions->loosePiles().find(world, item, at) != kInvalidEntity || actions->loosePiles().any(world, item, at) == kInvalidEntity;
				});
				if (shared) {
					loose.insert(item);
				}
			}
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
