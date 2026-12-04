#include "ChainClaims.h"

#include "../ClaimIndex.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"

#include "assets/AssetRegistry.h"

#include <algorithm>

namespace ecs {

	namespace {

		void push(Task& task, const Claim& claim) {
			[[maybe_unused]] const bool pushed = task.claims.push(claim);
		}

		/// The most one cut of the remembered harvestable gives, capped by what the colonist can still
		/// carry of the yield. Over-estimating only makes another colonist briefly see less available;
		/// under-estimating would let it re-cut.
		uint32_t mostPerCut(const assets::AssetRegistry& registry, const Memory& memory, const Inventory& inventory, const Task& task) {
			const KnownWorldEntity* source = memory.getWorldEntity(task.harvestTargetKey);
			if (source == nullptr) {
				return 0;
			}
			const auto* def = registry.getDefinitionById(source->defNameId);
			if (def == nullptr || !def->capabilities.harvestable.has_value()) {
				return 0;
			}
			const uint32_t room = ecs::pickupUnitsThatFit(inventory, registry, task.harvestYieldDefNameId, ecs::carriedCargoMassKg(inventory, registry));
			return std::min(def->capabilities.harvestable->amountMax, room);
		}

		/// The Inbound quantity of `item` the task took over with its cargo, removing that cargo's
		/// claims so the chain records them afresh.
		uint32_t takeCargoClaims(Task& task, uint32_t item) {
			uint32_t carried = 0;
			for (const Claim& claim : task.claims) {
				if (claim.kind() == ClaimKind::Inbound && claim.itemDefNameId() == item) {
					carried += claim.quantity();
				}
			}
			task.claims.eraseIf([](const Claim& claim) { return claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight; });
			return carried;
		}

	} // namespace

	uint32_t claimedCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId) {
		uint32_t cargo = task.type == TaskType::FulfillNeed ? 0U : cargoOnClaims(task.claims, rootGoalId, itemDefNameId);
		if (task.suspended && task.suspended->rootGoalId == rootGoalId && task.suspended->itemDefNameId == itemDefNameId) {
			cargo += cargoOnClaims(task.suspended->claims, rootGoalId, itemDefNameId);
		}
		return cargo;
	}

	bool carriedAsOwn(const assets::AssetDefinition* definition) {
		return definition != nullptr && (definition->isEdible() || definition->category == assets::ItemCategory::Tool);
	}

	uint32_t cargoToward(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId, uint32_t held, bool asOwn) {
		return asOwn ? std::min(held, claimedCargo(task, rootGoalId, itemDefNameId)) : held;
	}

	std::optional<SuspendedWork> handOverCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId) {
		const uint32_t cargo = cargoOnClaims(task.claims, rootGoalId, itemDefNameId);
		if (cargo == 0 || task.instanceId == 0) {
			return std::nullopt;
		}
		SuspendedWork handed{.instanceId = task.instanceId, .claimSeq = task.claimSeq, .rootGoalId = rootGoalId, .itemDefNameId = itemDefNameId};
		for (const Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::Inbound && claim.itemDefNameId() == itemDefNameId) {
				[[maybe_unused]] const bool pushed = handed.claims.push(Claim::inbound(claim.target(), itemDefNameId, cargo));
				[[maybe_unused]] const bool paired = handed.claims.push(Claim::inFlight(rootGoalId, itemDefNameId, cargo));
				break;
			}
		}
		return handed;
	}

	uint32_t taskCargo(const Task& task) {
		const uint32_t item = chainItem(task);
		for (const Claim& claim : task.claims) {
			if (item != 0 && claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == item) {
				return cargoOnClaims(task.claims, claim.target(), item);
			}
		}
		return 0;
	}

	uint32_t chainItem(const Task& task) {
		switch (task.type) {
			case TaskType::Haul:
				return task.haulItemDefNameId;
			case TaskType::Harvest:
				return task.harvestYieldDefNameId;
			case TaskType::Chain:
				return task.chain.goal.item;
			case TaskType::None:
			case TaskType::FulfillNeed:
			case TaskType::Craft:
			case TaskType::PlacePackaged:
			case TaskType::Build:
			case TaskType::Deconstruct:
			case TaskType::Wander:
				return 0;
		}
		return 0;
	}

	uint32_t rootAvailable(uint32_t need, const ClaimIndex& claims, uint64_t rootGoalId, uint32_t itemDefNameId, ClaimExclusion exclude) {
		const uint32_t inFlight = need > 0 ? claims.inFlight(rootGoalId, itemDefNameId, exclude) : 0U;
		return need > inFlight ? need - inFlight : 0U;
	}

	NeedBasis harvestBasis(const GoalTask& root) {
		return root.owner == GoalOwner::StorageGoalSystem ? NeedBasis::Harvest : NeedBasis::Stock;
	}

	void recordChainClaims(
		World& world, RemainingNeedCache& needs, const ClaimIndex& claims, const assets::AssetRegistry& registry, const Memory& memory,
		const Inventory& inventory, Task& task
	) {
		const auto& goals = GoalTaskRegistry::Get();
		switch (task.type) {
			case TaskType::Harvest: {
				const uint32_t item = task.harvestYieldDefNameId;
				const uint32_t handedOver = takeCargoClaims(task, item);
				push(task, Claim::use(TargetKind::WorldKey, task.harvestTargetKey));
				// A footprint clear removes what stands there and brings nothing toward a need.
				const GoalTask* goal = goals.getGoal(task.harvestGoalId);
				if (goal == nullptr || goal->type == GoalType::Clear || item == 0) {
					break;
				}
				const GoalTask* root = goals.getGoal(goals.rootOf(goal->id));
				if (root == nullptr) {
					break;
				}
				// The cut's in-flight covers what the colonist already carries toward the root as well as
				// what this cut lands, so its goods stay committed between cuts and nobody re-cuts them.
				// Food or a tool it carries that no earlier cut handed on is its own (carriedAsOwn).
				const uint32_t held = ecs::availableQuantity(inventory, registry.getDefName(item));
				const bool	   asOwn = carriedAsOwn(registry.getDefinitionById(item));
				const uint32_t wanted =
					rootAvailable(needs.get(world, root->id, item, harvestBasis(*root)), claims, root->id, item, ClaimExclusion::of(task));
				const uint32_t carried = std::min({handedOver > 0 ? handedOver : asOwn ? 0U : held, held, wanted});
				const uint32_t expected = std::min(mostPerCut(registry, memory, inventory, task), wanted - carried);
				if (carried > 0) {
					push(task, Claim::inbound(static_cast<uint64_t>(root->destinationEntity), item, carried));
				}
				if (carried + expected > 0) {
					push(task, Claim::inFlight(root->id, item, carried + expected));
				}
				break;
			}
			case TaskType::Haul: {
				const uint32_t item = task.haulItemDefNameId;
				const uint64_t root = goals.rootOf(task.haulGoalId);
				const uint32_t handedOver = takeCargoClaims(task, item);
				if (item == 0 || root == 0 || task.haulQuantity == 0) {
					break;
				}
				if (!task.haulFromInventory) {
					if (task.haulSourceStorageId != 0) {
						push(task, Claim::sourceQuantity(TargetKind::Entity, task.haulSourceStorageId, item, task.haulQuantity));
					} else {
						push(task, Claim::sourceQuantity(TargetKind::WorldKey, hashWorldEntity(task.haulSourcePosition, item), item, task.haulQuantity));
					}
					// A pile pickup that took a gathering over delivers what it carries with what it lifts.
					task.haulQuantity += handedOver;
				}
				push(task, Claim::inbound(task.haulDestinationId, item, task.haulQuantity));
				push(task, Claim::inFlight(root, item, task.haulQuantity));
				break;
			}
			case TaskType::PlacePackaged:
				// One already in this colonist's hands is possessed; nobody else can take it.
				if (inventory.carryingPackagedEntity != task.placePackagedEntityId) {
					push(task, Claim::use(TargetKind::Entity, task.placePackagedEntityId));
				}
				break;
			case TaskType::Craft:
				push(task, Claim::slot(task.targetStationId));
				break;
			case TaskType::FulfillNeed:
				// Food the colonist walks to: a bush it will cut, or one meal from a pile or storage container. Food in its
				// own pack is possessed, and water is unbounded.
				if (task.needToFulfill != NeedType::Hunger) {
					break;
				}
				if (task.needSourceStorageId != 0) {
					push(task, Claim::sourceQuantity(TargetKind::Entity, task.needSourceStorageId, task.needItemDefNameId, task.needQuantity));
				} else if (task.needItemDefNameId != 0) {
					push(task, Claim::sourceQuantity(TargetKind::WorldKey, task.needSourceKey, task.needItemDefNameId, task.needQuantity));
				} else if (task.needSourceKey != 0) {
					push(task, Claim::use(TargetKind::WorldKey, task.needSourceKey));
				}
				break;
			case TaskType::Build:
				// A foundation's builder spot; a structure with no spots caps no builders.
				if (task.builderSlot != kAnySlot) {
					push(task, Claim::slot(task.buildBlueprintEntityId, task.builderSlot));
				}
				break;
			case TaskType::Deconstruct:
			case TaskType::Wander:
			case TaskType::None:
				break;
			case TaskType::Chain:
				// A chain's claims are named on its steps, and the runner takes them (ActionSystem::startChain).
				break;
		}
	}

	void claimsToDeliveryLeg(Task& task, uint32_t carried) {
		for (Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) {
				claim.setQuantity(std::min(claim.quantity(), carried));
			}
		}
		task.claims.eraseIf([](const Claim& claim) {
			return claim.kind() == ClaimKind::Use || claim.kind() == ClaimKind::SourceQuantity || claim.quantity() == 0;
		});
		if (task.type == TaskType::Haul) {
			task.haulQuantity = std::min(task.haulQuantity, carried);
		}
	}

	void harvestToDeliveryLeg(Task& task, uint64_t rootGoalId, EntityID destination, uint32_t itemDefNameId, uint32_t quantity) {
		task.claims.clear();
		push(task, Claim::inbound(static_cast<uint64_t>(destination), itemDefNameId, quantity));
		push(task, Claim::inFlight(rootGoalId, itemDefNameId, quantity));
	}

	std::optional<SuspendedWork> suspendableWork(const Task& task, uint32_t held) {
		if ((task.type != TaskType::Haul && task.type != TaskType::Harvest && task.type != TaskType::Chain) || held == 0 ||
			task.instanceId == 0) {
			return std::nullopt;
		}
		const uint32_t item = chainItem(task);
		uint64_t	   root = 0;
		for (const Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == item) {
				root = claim.target();
			}
		}
		const uint32_t cargo = std::min(cargoOnClaims(task.claims, root, item), held);
		if (root == 0 || cargo == 0) {
			return std::nullopt; // the goods held are not this chain's yet
		}
		auto record = handOverCargo(task, root, item);
		if (!record) {
			return std::nullopt;
		}
		for (Claim& claim : record->claims) {
			claim.setQuantity(cargo);
		}
		return record;
	}

	void refreshSuspended(World& world, RemainingNeedCache& needs, const assets::AssetRegistry& registry, const Inventory& inventory, Task& task) {
		if (!task.suspended) {
			return;
		}
		SuspendedWork& record = *task.suspended;
		const uint32_t held = ecs::availableQuantity(inventory, registry.getDefName(record.itemDefNameId));
		if (held == 0) {
			task.discardSuspended();
			return;
		}
		// The need read is the root's own, whatever is on its way: the record's goods are part of what would meet it.
		if (GoalTaskRegistry::Get().getGoal(record.rootGoalId) == nullptr ||
			needs.get(world, record.rootGoalId, record.itemDefNameId, NeedBasis::Stock) == 0) {
			task.abandonSuspended();
			return;
		}
		for (Claim& claim : record.claims) {
			claim.setQuantity(std::min(claim.quantity(), held));
		}
	}

	void cargoDelivered(Task& task, uint32_t itemDefNameId, uint32_t quantity) {
		for (Claim& claim : task.claims) {
			if ((claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) && claim.itemDefNameId() == itemDefNameId) {
				claim.setQuantity(claim.quantity() - std::min(claim.quantity(), quantity));
			}
		}
		task.claims.eraseIf([](const Claim& claim) {
			return (claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) && claim.quantity() == 0;
		});
	}

	uint32_t cargoClaimed(const Task& task, uint32_t itemDefNameId) {
		uint32_t cargo = 0;
		for (const Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == itemDefNameId) {
				cargo += cargoOnClaims(task.claims, claim.target(), itemDefNameId);
			}
		}
		if (task.suspended && task.suspended->itemDefNameId == itemDefNameId) {
			cargo += cargoOnClaims(task.suspended->claims, task.suspended->rootGoalId, itemDefNameId);
		}
		return cargo;
	}

	void carryAbandonedOn(Task& task, uint32_t itemDefNameId, uint32_t quantity) {
		for (AbandonedCargo& cargo : task.abandoned) {
			if (cargo.itemDefNameId == itemDefNameId) {
				cargo.quantity -= std::min(cargo.quantity, quantity);
			}
		}
		std::erase_if(task.abandoned, [](const AbandonedCargo& cargo) { return cargo.quantity == 0; });
	}

	void carryAbandonedOn(Task& task) {
		if (task.abandoned.empty()) {
			return;
		}
		for (const Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::InFlight) {
				carryAbandonedOn(task, claim.itemDefNameId(), cargoOnClaims(task.claims, claim.target(), claim.itemDefNameId()));
			}
		}
	}

	bool setDownWhenAbandoned(const assets::AssetDefinition* definition) {
		return definition != nullptr && definition->category == assets::ItemCategory::Tool;
	}

	bool adoptsSuspended(const Task& task) {
		if (!task.suspended.has_value()) {
			return false;
		}
		const auto&		goals = GoalTaskRegistry::Get();
		const uint64_t	goalId = task.type == TaskType::Haul ? task.haulGoalId : task.harvestGoalId;
		const GoalTask* goal = goals.getGoal(goalId);
		const GoalTask* root = goals.getGoal(goals.rootOf(goalId));
		// A build-site clear brings nothing toward a need, so it never carries a gathering's goods on.
		const bool carries = (task.type == TaskType::Haul && task.haulFromInventory) ||
							 (task.type == TaskType::Harvest && goal != nullptr && goal->type != GoalType::Clear);
		if (!carries || root == nullptr || root->id != task.suspended->rootGoalId || chainItem(task) != task.suspended->itemDefNameId) {
			return false;
		}
		const uint64_t destination = task.type == TaskType::Haul ? task.haulDestinationId : static_cast<uint64_t>(root->destinationEntity);
		return std::any_of(task.suspended->claims.begin(), task.suspended->claims.end(), [&](const Claim& claim) {
			return claim.kind() == ClaimKind::Inbound && claim.target() == destination;
		});
	}

	void takeOverCargo(Task& task, const SuspendedWork& cargo) {
		task.instanceId = cargo.instanceId;
		task.claimSeq = cargo.claimSeq;
		task.claims.clear();
		for (const Claim& claim : cargo.claims) {
			push(task, claim);
		}
	}

} // namespace ecs
