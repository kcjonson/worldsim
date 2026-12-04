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
		const auto* config = world.getComponent<StorageConfiguration>(root.destinationEntity);
		const auto* store = world.getComponent<Inventory>(root.destinationEntity);
		const auto* def = registry.getDefinitionById(item);
		if (config == nullptr || store == nullptr || def == nullptr) {
			return 0;
		}
		const std::string& name = registry.getDefName(item);
		const uint32_t	   minimum = config->getNamedMinAmountFor(name, def->category);
		const uint32_t	   held = store->getQuantity(name);
		return rootAvailable(minimum > held ? minimum - held : 0U, claims, root.id, item, self);
	}

	bool deliveringTo(const Task& task, uint64_t root, uint32_t item) {
		if (!task.deliveryChosen) {
			return false;
		}
		if (task.type == TaskType::Chain) {
			return task.chain.goal.rootGoalId == root && task.chain.goal.item == item;
		}
		return task.type == TaskType::Haul && GoalTaskRegistry::Get().rootOf(task.haulGoalId) == root && task.haulItemDefNameId == item;
	}

	uint64_t deliveryDestination(const Task& task) {
		if (task.type == TaskType::Chain) {
			return static_cast<uint64_t>(task.chain.destination.entity);
		}
		return task.type == TaskType::Haul ? task.haulDestinationId : 0U;
	}

	bool gathersFor(const Task& task, uint64_t root, uint32_t item) {
		return !deliveringTo(task, root, item) && claimedCargo(task, root, item) > 0;
	}

} // namespace ecs
