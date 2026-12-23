#include "ColonyStock.h"

#include "AIDecisionSystem.h"
#include "GoalSystemHelpers.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../components/Memory.h"
#include "../components/StorageConfiguration.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

namespace ecs {

	namespace {
		/// Every storage container a colonist could take goods from now, with each item it holds and how many: one the colony
		/// knows, set up, with room to stand at it.
		std::vector<queries::KnownStorageContainer> collectReachableStores(World& world, const assets::AssetRegistry& registry) {
			ColonyStorageKnowledge						knowledge;
			std::vector<queries::KnownStorageContainer> stores;
			listStorageContainers(world, registry, knowledge, stores);
			std::erase_if(stores, [](const queries::KnownStorageContainer& stored) {
				return stored.packaged || stored.nowhereToStand || stored.quantity == 0;
			});
			return stores;
		}
	} // namespace

	bool leavesMinimum(uint64_t rootGoalId) {
		if (rootGoalId == 0) {
			return false;
		}
		const GoalTask* root = GoalTaskRegistry::Get().getGoal(rootGoalId);
		return root == nullptr || root->owner == GoalOwner::StorageGoalSystem;
	}

	uint32_t unitsAboveMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item, uint32_t held) {
		const auto*	   config = world.getComponent<StorageConfiguration>(storageContainer);
		const auto*	   definition = registry.getDefinitionById(item);
		const uint32_t minimum = config != nullptr && definition != nullptr ? config->getMinAmountFor(definition->defName, definition->category) : 0U;
		return held > minimum ? held - minimum : 0U;
	}

	std::vector<queries::KnownStorageContainer> collectPullableStores(World& world, const assets::AssetRegistry& registry) {
		std::vector<queries::KnownStorageContainer> stores = collectReachableStores(world, registry);
		for (queries::KnownStorageContainer& stored : stores) {
			stored.quantity = unitsAboveMinimum(world, registry, stored.storageContainer, stored.item, stored.quantity);
		}
		std::erase_if(stores, [](const queries::KnownStorageContainer& stored) { return stored.quantity == 0; });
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
		for (const queries::KnownStorageContainer& stored : collectReachableStores(world, registry)) {
			// Only what can be carried is fetched.
			if (registry.hasCapability(stored.item, assets::CapabilityType::Carryable)) {
				stock.insert(stored.item);
			}
		}
		return stock;
	}

} // namespace ecs
