#include "WorkServices.h"

#include "GoalTaskRegistry.h"
#include "Ownership.h"
#include "StorageLevels.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include "assets/AssetRegistry.h"

namespace ecs {

	uint32_t
	carriedToward(const World& world, const Task& task, const Inventory& inventory, const assets::AssetRegistry& registry, uint64_t root, uint32_t item) {
		const uint32_t held = sharedQuantity(world, inventory, registry.getDefName(item));
		if (held == 0) {
			return 0;
		}
		return cargoToward(task, root, item, held, carriedAsOwn(registry.getDefinitionById(item)));
	}

	uint32_t refillLeft(
		const World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, const GoalTask& root, uint32_t item
	) {
		const StorageLevel level = storageLevelOf(world, registry, root.destinationEntity, item);
		return level.shortage() > 0 ? level.shortage(arrivingAt(claims, registry, level, root.id, item, self)) : 0U;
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
