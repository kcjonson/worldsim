#include "ColonyStock.h"

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "GoalSystemHelpers.h"

#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../LoosePileIndex.h"
#include "../Ownership.h"
#include "../PlaceKey.h"
#include "../UniqueItems.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/StorageConfiguration.h"
#include "../components/UniqueItem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <algorithm>

namespace ecs {

	bool leavesMinimum(uint64_t rootGoalId) {
		if (rootGoalId == 0) {
			return false;
		}
		const GoalTask* root = GoalTaskRegistry::Get().getGoal(rootGoalId);
		return root == nullptr || root->owner == GoalOwner::StorageGoalSystem;
	}

	uint32_t unitsAboveMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item, uint32_t held) {
		if (ownerOf(world, storageContainer) != kInvalidEntity) {
			return held;
		}
		const auto*	   config = world.getComponent<StorageConfiguration>(storageContainer);
		const auto*	   definition = registry.getDefinitionById(item);
		const uint32_t minimum = config != nullptr && definition != nullptr ? config->getMinAmountFor(definition->defName, definition->category) : 0U;
		return held > minimum ? held - minimum : 0U;
	}

	bool isBeyondMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, EntityID item) {
		if (!mayTake(world, kInvalidEntity, item)) {
			return true;
		}
		const auto* thing = world.getComponent<UniqueItem>(item);
		const auto* store = world.getComponent<Inventory>(storageContainer);
		return thing != nullptr && store != nullptr &&
			   unitsAboveMinimum(
				   world, registry, storageContainer, registry.getDefNameId(thing->defName), sharedQuantity(world, *store, thing->defName)
			   ) > 0;
	}

	bool isNamedByRule(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item) {
		const auto*		   config = world.getComponent<StorageConfiguration>(storageContainer);
		const auto*		   definition = registry.getDefinitionById(item);
		const StorageRule* rule = config != nullptr && definition != nullptr ? config->governingRule(definition->defName, definition->category) : nullptr;
		return rule != nullptr && !rule->isWildcard();
	}

	bool mayPull(
		const World& world, const assets::AssetRegistry& registry, EntityID source, uint8_t sourceLevel, EntityID destination, uint8_t destinationRank,
		uint32_t item
	) {
		if (ownerOf(world, source) != kInvalidEntity) {
			return true;
		}
		return sourceLevel < destinationRank && isNamedByRule(world, registry, destination, item);
	}

	std::vector<queries::KnownStorageContainer> collectReachableStores(World& world, const assets::AssetRegistry& registry) {
		ColonyStorageKnowledge						knowledge;
		std::vector<queries::KnownStorageContainer> stores;
		listStorageContainers(world, registry, knowledge, stores);
		std::erase_if(stores, [](const queries::KnownStorageContainer& stored) {
			return stored.owner != kInvalidEntity || stored.packaged || stored.nowhereToStand || stored.quantity == 0;
		});
		return stores;
	}

	std::vector<queries::KnownStorageContainer> collectPullableStores(World& world, const assets::AssetRegistry& registry) {
		std::vector<queries::KnownStorageContainer> stores = collectReachableStores(world, registry);
		for (queries::KnownStorageContainer& stored : stores) {
			stored.quantity = unitsAboveMinimum(world, registry, stored.storageContainer, stored.item, stored.quantity);
		}
		std::erase_if(stores, [](const queries::KnownStorageContainer& stored) { return stored.quantity == 0; });
		return stores;
	}

	void forgetGone(World& world, Memory& memory, world::WorldPoint at, uint32_t defNameId) {
		memory.forgetWorldEntity(at, defNameId);
		if (!assets::AssetRegistry::Get().hasCapability(defNameId, assets::CapabilityType::Carryable)) {
			return;
		}
		const auto remembered = [&](const PlaceKey& key) {
			for (auto [colonist, other, member] : colonyMemories(world)) {
				if (other.getWorldEntity(key) != nullptr) {
					return true;
				}
			}
			return false;
		};
		// Swept before the new one is noted, or at the cap one of no use would push out one that is.
		for (auto [holder, held, member] : colonyMemories(world)) {
			std::erase_if(held.knownGone, [&](const PlaceKey& key) { return !remembered(key); });
		}
		if (const PlaceKey key = placeKey(at, defNameId); remembered(key)) {
			memory.noteGone(key);
		}
	}

	std::unordered_set<PlaceKey> collectKnownGone(World& world) {
		std::unordered_set<PlaceKey> gone;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			gone.insert(memory.knownGone.begin(), memory.knownGone.end());
		}
		return gone;
	}

	std::unordered_set<uint32_t> collectLooseSources(World& world, const std::unordered_set<PlaceKey>& knownGone) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const auto*					 actions = world.tryGetSystem<ActionSystem>();
		const LoosePileIndex*		 piles = actions != nullptr ? &actions->loosePiles() : nullptr;
		std::unordered_set<uint32_t> loose;
		for (auto [colonist, memory, member] : colonyMemories(world)) {
			for (const uint32_t item : memory.definitionsWith(assets::CapabilityType::Carryable)) {
				if (loose.contains(item)) {
					continue;
				}
				// Counted goods are always shared. What he remembers and has gone still counts, as he will walk there for it.
				const bool ownable = piles != nullptr && canHaveOwner(registry.getDefinitionById(item));
				const bool shared = (!ownable && knownGone.empty()) || std::ranges::any_of(memory.rememberedOfDefinition(item)->keys, [&](const PlaceKey& key) {
					const world::WorldPoint at = memory.getWorldEntity(key)->position;
					if (knownGone.contains(key) && (piles == nullptr || piles->any(world, item, at) == kInvalidEntity)) {
						return false;
					}
					return !ownable || piles->mayHoldShared(world, item, at);
				});
				if (shared) {
					loose.insert(item);
				}
			}
		}
		return loose;
	}

	std::vector<EntityID> ownersOfEveryKnown(World& world, const assets::AssetRegistry& registry, uint32_t item) {
		const std::string&	   name = registry.getDefName(item);
		ColonyStorageKnowledge knowledge;
		std::vector<EntityID>  owners;
		bool				   anyShared = false;
		if (!canHaveOwner(registry.getDefinitionById(item))) {
			return owners;
		}
		const auto remembered = [&](EntityID pile) {
			const auto* at = world.getComponent<Location>(pile);
			for (auto [colonist, memory, member] : colonyMemories(world)) {
				if (at != nullptr && memory.knowsWorldEntity(at->point, item)) {
					return true;
				}
			}
			return false;
		};
		const auto known = [&](const PlacedStack& stack) {
			if (stack.place == ItemPlace::Pile) {
				return remembered(stack.holder);
			}
			return world.hasComponent<ColonyMember>(stack.holder) || world.hasComponent<LaidByPack>(stack.holder) ||
				   (world.hasComponent<StorageConfiguration>(stack.holder) && knowledge.knows(world, registry, stack.holder));
		};
		forEachPlacedStack(world, [&](const PlacedStack& stack) {
			if (stack.defName == name && !anyShared && known(stack)) {
				const EntityID owner = ownerOf(world, stack.uniqueItem);
				anyShared = owner == kInvalidEntity;
				owners.push_back(owner);
			}
		});
		return anyShared ? std::vector<EntityID>{} : owners;
	}

	std::unordered_set<uint32_t> collectColonyStock(World& world, const assets::AssetRegistry& registry, const std::unordered_set<PlaceKey>& knownGone) {
		std::unordered_set<uint32_t> stock = collectLooseSources(world, knownGone);
		for (const queries::KnownStorageContainer& stored : collectReachableStores(world, registry)) {
			// Only what can be carried is fetched.
			if (registry.hasCapability(stored.item, assets::CapabilityType::Carryable)) {
				stock.insert(stored.item);
			}
		}
		return stock;
	}

} // namespace ecs
