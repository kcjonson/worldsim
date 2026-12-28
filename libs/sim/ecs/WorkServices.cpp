#include "WorkServices.h"

#include "Ownership.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include "assets/AssetRegistry.h"

#include <algorithm>

namespace ecs {

	uint32_t
	carriedToward(const World& world, const Task& task, const Inventory& inventory, const assets::AssetRegistry& registry, uint64_t root, uint32_t item) {
		const uint32_t held = sharedQuantity(world, inventory, registry.getDefName(item));
		if (held == 0) {
			return 0;
		}
		return cargoToward(task, root, item, held, carriedAsOwn(registry.getDefinitionById(item)));
	}

	bool deliveringTo(const Task& task, uint64_t root, uint32_t item) {
		const bool delivers = (task.deliveryChosen || task.pulledFrom != kInvalidEntity) && task.chain.active() && task.chain.goal.rootGoalId == root &&
							  task.chain.goal.item == item;
		const SuspendedWork* record = task.recordOf(item);
		return delivers || (record != nullptr && (record->deliveryChosen || record->pulledFrom != kInvalidEntity) && record->rootGoalId == root);
	}

	std::optional<GoodsBound> boundForStorage(const Task& task, uint32_t item) {
		if (task.chain.active() && task.chain.goal.stocks && task.chain.goal.item == item &&
			cargoOnClaims(task.claims, task.chain.goal.rootGoalId, item) > 0) {
			return task.chainBound(item);
		}
		if (const SuspendedWork* record = task.recordOf(item); record != nullptr && record->stocks) {
			return record->bound();
		}
		const auto noted = std::ranges::find(task.abandoned, item, &AbandonedCargo::itemDefNameId);
		return noted != task.abandoned.end() && noted->bound.stocks ? std::optional(noted->bound) : std::nullopt;
	}

	EntityID containerBoundFor(const Task& task, uint32_t item) {
		const std::optional<GoodsBound> bound = boundForStorage(task, item);
		return bound.has_value() ? bound->boundFor : kInvalidEntity;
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
