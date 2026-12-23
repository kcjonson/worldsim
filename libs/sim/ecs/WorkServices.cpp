#include "WorkServices.h"

#include "GoalTaskRegistry.h"
#include "InventoryMass.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/StorageConfiguration.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include "assets/AssetRegistry.h"

namespace ecs {

	namespace {
		/// What a storage root holds short of the minimum `minimumOf` reads from its rules for `item`, net of the in-flight of
		/// every task `self` leaves out.
		uint32_t leftToMinimum(
			World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, const GoalTask& root, uint32_t item,
			uint32_t (StorageConfiguration::*minimumOf)(const std::string&, assets::ItemCategory) const
		) {
			const auto* config = world.getComponent<StorageConfiguration>(root.destinationEntity);
			const auto* store = world.getComponent<Inventory>(root.destinationEntity);
			const auto* def = registry.getDefinitionById(item);
			if (config == nullptr || store == nullptr || def == nullptr) {
				return 0;
			}
			const uint32_t minimum = (config->*minimumOf)(def->defName, def->category);
			if (minimum == 0) {
				return 0;
			}
			const uint32_t held = store->getQuantity(def->defName);
			return rootAvailable(minimum > held ? minimum - held : 0U, claims, root.id, item, self);
		}
	} // namespace

	uint32_t carriedToward(const Task& task, const Inventory& inventory, const assets::AssetRegistry& registry, uint64_t root, uint32_t item) {
		const uint32_t held = ecs::availableQuantity(inventory, registry.getDefName(item));
		if (held == 0) {
			return 0;
		}
		return cargoToward(task, root, item, held, carriedAsOwn(registry.getDefinitionById(item)));
	}

	uint32_t stockingMinimumLeft(
		World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, const GoalTask& root, uint32_t item
	) {
		return leftToMinimum(world, registry, claims, self, root, item, &StorageConfiguration::getNamedMinAmountFor);
	}

	bool shortOfMinimum(
		World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, const GoalTask& root, uint32_t item
	) {
		return leftToMinimum(world, registry, claims, self, root, item, &StorageConfiguration::getMinAmountFor) > 0;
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
