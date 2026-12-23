#include "WorkServices.h"

#include "GoalTaskRegistry.h"
#include "Ownership.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/StorageConfiguration.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include "assets/AssetRegistry.h"

namespace ecs {

	namespace {
		/// Units of `item` `storageContainer` holds short of the minimum `minimumOf` reads from its rules.
		uint32_t belowMinimum(
			const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item,
			uint32_t (StorageConfiguration::*minimumOf)(const std::string&, assets::ItemCategory) const
		) {
			const auto* config = world.getComponent<StorageConfiguration>(storageContainer);
			const auto* store = world.getComponent<Inventory>(storageContainer);
			const auto* def = registry.getDefinitionById(item);
			if (config == nullptr || store == nullptr || def == nullptr) {
				return 0;
			}
			const uint32_t minimum = (config->*minimumOf)(def->defName, def->category);
			const uint32_t held = minimum > 0 ? sharedQuantity(world, *store, def->defName) : 0U;
			return minimum > held ? minimum - held : 0U;
		}
	} // namespace

	uint32_t
	carriedToward(const World& world, const Task& task, const Inventory& inventory, const assets::AssetRegistry& registry, uint64_t root, uint32_t item) {
		const uint32_t held = sharedQuantity(world, inventory, registry.getDefName(item));
		if (held == 0) {
			return 0;
		}
		return cargoToward(task, root, item, held, carriedAsOwn(registry.getDefinitionById(item)));
	}

	uint32_t stockingMinimumLeft(
		World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, const GoalTask& root, uint32_t item
	) {
		const uint32_t below = belowMinimum(world, registry, root.destinationEntity, item, &StorageConfiguration::getNamedMinAmountFor);
		return rootAvailable(below, claims, root.id, item, self);
	}

	uint32_t unitsBelowMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item) {
		return belowMinimum(world, registry, storageContainer, item, &StorageConfiguration::getMinAmountFor);
	}

	uint32_t refillLeft(
		const World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, const GoalTask& root, uint32_t item
	) {
		return rootAvailable(unitsBelowMinimum(world, registry, root.destinationEntity, item), claims, root.id, item, self);
	}

	bool deliveringTo(const Task& task, uint64_t root, uint32_t item) {
		return task.deliveryChosen && task.chain.active() && task.chain.goal.rootGoalId == root && task.chain.goal.item == item;
	}

	bool onWorkDelivery(const Task& task) {
		return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.goal.item != 0 &&
			   (task.chain.goal.carried || task.chain.goodsTaken);
	}

	uint64_t deliveryDestination(const Task& task) {
		return task.chain.active() ? static_cast<uint64_t>(task.chain.destination.entity()) : 0U;
	}

	bool gathersFor(const Task& task, uint64_t root, uint32_t item) {
		return !deliveringTo(task, root, item) && claimedCargo(task, root, item) > 0;
	}

} // namespace ecs
