#include "ChainClaims.h"

#include "ColonyStock.h"

#include "../ClaimIndex.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../LoosePileIndex.h"
#include "../Ownership.h"
#include "../UniqueItems.h"
#include "../World.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/ResourceStack.h"
#include "../components/UniqueItem.h"

#include "assets/AssetRegistry.h"

#include <algorithm>

namespace ecs {

	uint32_t claimedCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId) {
		uint32_t cargo = cargoOnClaims(task.claims, rootGoalId, itemDefNameId);
		if (const SuspendedWork* record = task.recordOf(itemDefNameId); record != nullptr && record->rootGoalId == rootGoalId) {
			cargo += record->cargo();
		}
		return cargo;
	}

	uint32_t promisedBeyondCargo(const Task& task, uint64_t rootGoalId, uint32_t itemDefNameId) {
		uint32_t promised = 0;
		for (const Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == itemDefNameId && claim.target().goalId() == rootGoalId) {
				promised += claim.quantity();
			}
		}
		const uint32_t cargo = cargoOnClaims(task.claims, rootGoalId, itemDefNameId);
		return promised > cargo ? promised - cargo : 0U;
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
		const bool	  ownGoods = task.chain.goal.rootGoalId == rootGoalId && task.chain.goal.item == itemDefNameId;
		SuspendedWork handed{
			.instanceId = task.instanceId,
			.claimSeq = task.claimSeq,
			.rootGoalId = rootGoalId,
			// Only work on this root may follow its goal; claims handed for another root have no goal of their own here.
			.goalId = task.chain.entryKind == ChainEntryKind::Work && task.chain.goal.rootGoalId == rootGoalId ? task.chain.goal.goalId : 0U,
			.itemDefNameId = itemDefNameId,
			.row = task.chain.row,
			.stocks = ownGoods && task.chain.goal.stocks,
			.pulledFrom = ownGoods ? task.pulledFrom : kInvalidEntity,
			.boundFor = ownGoods ? task.boundFor : kInvalidEntity,
		};
		for (const Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::Inbound && claim.itemDefNameId() == itemDefNameId) {
				[[maybe_unused]] const bool pushed = handed.claims.push(Claim::inbound(claim.target().entityId(), itemDefNameId, cargo));
				[[maybe_unused]] const bool paired = handed.claims.push(Claim::inFlight(rootGoalId, itemDefNameId, cargo));
				break;
			}
		}
		return handed;
	}

	void followMovedRoots(Task& task) {
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		// The root a goal stands under now; none while its parent chain is broken (a root going), which the decision reads
		// as the root gone.
		const auto liveRoot = [&goals](uint64_t goalId) -> uint64_t {
			const GoalTask* root = goals.getGoal(goals.rootOf(goalId));
			return root != nullptr && !root->parentGoalId.has_value() ? root->id : 0U;
		};
		const auto retarget = [](auto& claims, uint64_t from, uint64_t to) {
			for (Claim& claim : claims) {
				if (claim.kind() == ClaimKind::InFlight && claim.target().goalId() == from) {
					claim = Claim::inFlight(to, claim.itemDefNameId(), claim.quantity());
				}
			}
		};
		if (task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.goal.goalId != 0) {
			const uint64_t root = liveRoot(task.chain.goal.goalId);
			if (root != 0 && root != task.chain.goal.rootGoalId) {
				retarget(task.claims, task.chain.goal.rootGoalId, root);
				task.chain.goal.rootGoalId = root;
			}
		}
		for (SuspendedWork& record : task.load) {
			const uint64_t root = record.goalId != 0 ? liveRoot(record.goalId) : 0U;
			if (root != 0 && root != record.rootGoalId) {
				retarget(record.claims, record.rootGoalId, root);
				record.rootGoalId = root;
			}
		}
	}

	uint32_t taskCargo(const Task& task) {
		const uint32_t item = chainItem(task);
		for (const Claim& claim : task.claims) {
			if (item != 0 && claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == item) {
				return cargoOnClaims(task.claims, claim.target().goalId(), item);
			}
		}
		return 0;
	}

	uint32_t chainItem(const Task& task) {
		return task.chain.active() ? task.chain.goal.item : 0U;
	}

	NeedBasis harvestBasis(const GoalTask& root) {
		return root.owner == GoalOwner::StorageGoalSystem ? NeedBasis::Harvest : NeedBasis::Stock;
	}

	std::optional<SuspendedWork> suspendableWork(const Task& task, uint32_t held) {
		if (!task.chain.active() || held == 0 || task.instanceId == 0) {
			return std::nullopt;
		}
		const uint32_t item = chainItem(task);
		uint64_t	   root = 0;
		for (const Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == item) {
				root = claim.target().goalId();
			}
		}
		const uint32_t cargo = std::min(cargoOnClaims(task.claims, root, item), held);
		if (root == 0 || cargo == 0) {
			return std::nullopt; // the goods held are not this chain's yet
		}
		// Seed is for the strip he was sowing and not for a delivery he could take up again.
		if (const GoalTask* served = GoalTaskRegistry::Get().getGoal(root); served != nullptr && served->type == GoalType::Field) {
			return std::nullopt;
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

	void refreshLoad(World& world, RemainingNeedCache& needs, const assets::AssetRegistry& registry, const Inventory& inventory, Task& task) {
		for (std::size_t at = 0; at < task.load.size();) {
			SuspendedWork& record = task.load[at];
			const uint32_t item = record.itemDefNameId;
			const uint32_t held = sharedQuantity(world, inventory, registry.getDefName(item));
			if (held == 0) {
				task.discardRecord(item);
				continue;
			}
			// The need read is the root's own, whatever is on its way: the record's goods are part of what would meet it.
			if (GoalTaskRegistry::Get().getGoal(record.rootGoalId) == nullptr || needs.get(world, record.rootGoalId, item, NeedBasis::Stock) == 0) {
				task.abandonRecord(item);
				continue;
			}
			for (Claim& claim : record.claims) {
				claim.setQuantity(std::min(claim.quantity(), held));
			}
			++at;
		}
	}

	void cargoGone(Task& task, uint32_t itemDefNameId, uint32_t quantity) {
		for (Claim& claim : task.claims) {
			if ((claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) && claim.itemDefNameId() == itemDefNameId) {
				claim.setQuantity(claim.quantity() - std::min(claim.quantity(), quantity));
			}
		}
		task.claims.eraseIf([](const Claim& claim) {
			return (claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) && claim.quantity() == 0;
		});
	}

	bool ownedThingGone(const World& world, Task& task, const Inventory& inventory, EntityID item, uint32_t itemDefNameId) {
		// The one he lifted for the haul is the haul's loss. Of another, a haul loses only what the rest he holds doesn't cover.
		const uint32_t left = sharedQuantity(world, inventory, assets::AssetRegistry::Get().getDefName(itemDefNameId));
		const bool	   wasLifted = std::erase(task.liftedTools, item) > 0;
		const auto	   cargoLost = [left, wasLifted](uint32_t cargo) {
			return std::min(cargo, std::max(cargo - std::min(cargo, left), wasLifted ? 1U : 0U));
		};
		if (const auto record = std::ranges::find(task.load, itemDefNameId, &SuspendedWork::itemDefNameId); record != task.load.end()) {
			const uint32_t cargo = record->cargo();
			const uint32_t lost = cargoLost(cargo);
			for (Claim& claim : record->claims) {
				claim.setQuantity(claim.quantity() - std::min(claim.quantity(), lost));
			}
			if (cargo == lost) {
				task.load.erase(record);
			}
		}
		if (chainItem(task) != itemDefNameId) {
			return false;
		}
		const uint32_t cargo = taskCargo(task);
		const uint32_t lost = cargoLost(cargo);
		cargoGone(task, itemDefNameId, lost);
		task.chain.goodsClaimed -= std::min(task.chain.goodsClaimed, lost);
		return lost > 0 && lost == cargo && task.chain.goodsTaken;
	}

	uint32_t goodsOf(const Task& task, uint32_t item) {
		uint32_t goods = cargoClaimed(task, item);
		for (const AbandonedCargo& cargo : task.abandoned) {
			goods += cargo.itemDefNameId == item ? cargo.quantity : 0U;
		}
		return goods;
	}

	bool holdsOwnTool(
		const World& world, EntityID holder, const Inventory& inventory, const Task& task, const assets::AssetRegistry& registry, uint32_t item
	) {
		const std::string& defName = registry.getDefName(item);
		const bool		   belongsToHim = !forEachHeldStack(inventory, [&](const ItemStack& stack) {
			return stack.defName != defName || stack.uniqueItem == kInvalidEntity || ownerOf(world, stack.uniqueItem) != holder;
		});
		// A tool among his goods is in a hand or the pack, never on the belt (makeRoomToEat, handleChainInterruption).
		if (belongsToHim || std::ranges::any_of(inventory.belt, [&](const auto& slot) {
				return slot.has_value() && slot->defName == defName && mayTake(world, holder, slot->uniqueItem);
			})) {
			return true;
		}
		return sharedQuantity(world, inventory, defName) > goodsOf(task, item);
	}

	EntityID
	sharedToolToEquip(const World& world, const Inventory& inventory, const Task& task, const assets::AssetRegistry& registry, const std::string& toolType) {
		const auto sharedTool = [&](const std::optional<ItemStack>& slot) {
			return slot.has_value() && slot->uniqueItem != kInvalidEntity && mayTake(world, kInvalidEntity, slot->uniqueItem) &&
				   registry.getToolType(registry.getDefNameId(slot->defName)) == toolType;
		};
		if (const auto onBelt = std::ranges::find_if(inventory.belt, sharedTool); onBelt != inventory.belt.end()) {
			return (*onBelt)->uniqueItem;
		}
		EntityID found = kInvalidEntity;
		forEachHeldStack(inventory, [&](const ItemStack& stack) {
			if (sharedTool(stack) && sharedQuantity(world, inventory, stack.defName) > goodsOf(task, registry.getDefNameId(stack.defName))) {
				found = stack.uniqueItem;
			}
			return found == kInvalidEntity;
		});
		return found;
	}

	uint32_t heldToolOf(
		const World& world, EntityID holder, const Inventory& inventory, const assets::AssetRegistry& registry, const std::string& toolType, bool ownOnly
	) {
		uint32_t held = 0;
		forEachHeldStack(inventory, [&](const ItemStack& stack) {
			const uint32_t item = registry.getDefNameId(stack.defName);
			const bool	   his = registry.getToolType(item) == toolType && !itemIsTwoHand(registry, item) && mayTake(world, holder, stack.uniqueItem) &&
								 (!ownOnly || ownerOf(world, stack.uniqueItem) != kInvalidEntity);
			held = his ? item : 0U;
			return held == 0;
		});
		return held;
	}

	bool holdsOwnToolToCut(
		const World& world, EntityID holder, const Inventory& inventory, const Task& task, const assets::AssetRegistry& registry,
		const assets::AssetDefinition* definition
	) {
		const std::string& toolType = toolToCut(definition);
		return toolType.empty() || !forEachHeldItem(inventory, [&](const std::string& defName) {
			const uint32_t item = registry.getDefNameId(defName);
			return registry.getToolType(item) != toolType || !holdsOwnTool(world, holder, inventory, task, registry, item);
		});
	}

	uint32_t cargoClaimed(const Task& task, uint32_t itemDefNameId) {
		uint32_t cargo = 0;
		for (const Claim& claim : task.claims) {
			if (claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == itemDefNameId) {
				cargo += cargoOnClaims(task.claims, claim.target().goalId(), itemDefNameId);
			}
		}
		if (const SuspendedWork* record = task.recordOf(itemDefNameId)) {
			cargo += record->cargo();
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
				carryAbandonedOn(task, claim.itemDefNameId(), cargoOnClaims(task.claims, claim.target().goalId(), claim.itemDefNameId()));
			}
		}
	}

	bool setDownWhenAbandoned(const assets::AssetDefinition* definition) {
		return definition != nullptr && definition->category == assets::ItemCategory::Tool;
	}

	bool carriesLoad(const Task& task) {
		return taskCargo(task) > 0 || !task.load.empty();
	}

	bool goesTo(const SuspendedWork& record, EntityID destination) {
		return std::ranges::any_of(record.claims, [destination](const Claim& claim) {
			return claim.kind() == ClaimKind::Inbound && claim.target().entityId() == static_cast<uint64_t>(destination);
		});
	}

	const SuspendedWork* recordToAdopt(const Task& task, const ChainGoal& goal, EntityID destination) {
		const SuspendedWork* record = task.recordOf(goal.item);
		return record != nullptr && record->rootGoalId == goal.rootGoalId && goesTo(*record, destination) ? record : nullptr;
	}

	std::optional<ChainTarget> targetOfItem(const World& world, const assets::AssetRegistry& registry, EntityID colonist, EntityID item) {
		return targetOfItem(world, registry, colonist, item, findItem(world, item));
	}

	std::optional<ChainTarget> targetOfItem(
		const World& world, const assets::AssetRegistry& registry, EntityID colonist, EntityID item, const std::optional<ItemWhere>& where
	) {
		const auto* thing = world.getComponent<UniqueItem>(item);
		if (thing == nullptr || !mayTake(world, colonist, item)) {
			return std::nullopt;
		}
		const EntityID holder = where.has_value() ? where->holder : kInvalidEntity;
		const auto*	   at = world.getComponent<Location>(holder);
		if (at == nullptr || where->place == ItemPlace::Worn || (holder != colonist && world.hasComponent<Colonist>(holder))) {
			return std::nullopt;
		}
		ChainTarget target;
		target.item = registry.getDefNameId(thing->defName);
		target.defNameId = target.item;
		target.uniqueItem = item;
		target.position = at->point;
		target.goal = at->point;
		target.claimQuantity = 1;
		target.claimTarget = ClaimTarget::entity(item);
		if (where->place == ItemPlace::Pile) {
			target.identity = placeKey(at->point, target.item);
		} else {
			const auto* appearance = world.getComponent<Appearance>(holder);
			target.identity = StorageContainerKey{
				.place = placeKey(at->point, appearance != nullptr ? registry.getDefNameId(appearance->defName) : 0U), .container = holder
			};
		}
		return target;
	}

	bool claimsTarget(const Claim& claim, const ChainTarget& target) {
		if (claim.kind() != ClaimKind::Use && claim.kind() != ClaimKind::SourceQuantity) {
			return false;
		}
		return claim.target() == target.claimedTarget() ||
			   (target.uniqueItem != kInvalidEntity && claim.target() == ClaimTarget::entity(target.uniqueItem));
	}

	std::optional<uint32_t> takeableUnits(
		const World& world, const LoosePileIndex& piles, const assets::AssetRegistry& registry, const ChainTarget& target, bool keepsMinimum,
		const ItemsClaimed& claimed
	) {
		if (target.kind() == ChainTarget::Kind::StorageContainer) {
			const auto* store = goodsAt(world, target.entity());
			if (store == nullptr) {
				return std::nullopt;
			}
			if (target.uniqueItem != kInvalidEntity) {
				const bool may = holdsItem(*store, target.uniqueItem) &&
								 (!keepsMinimum || isBeyondMinimum(world, registry, target.entity(), target.uniqueItem));
				return may ? 1U : 0U;
			}
			const uint32_t held = sharedQuantity(world, *store, registry.getDefName(target.item), claimed);
			return keepsMinimum ? unitsAboveMinimum(world, registry, target.entity(), target.item, held, claimed) : held;
		}
		const bool	   byId = target.uniqueItem != kInvalidEntity;
		const EntityID pile = byId ? piles.holding(world, target.item, target.position, target.uniqueItem)
								   : piles.find(world, target.item, target.position, kInvalidEntity, claimed);
		if (pile == kInvalidEntity) {
			const bool allClaimed = !byId && piles.find(world, target.item, target.position) != kInvalidEntity;
			return allClaimed ? std::optional<uint32_t>(0U) : std::nullopt;
		}
		return world.getComponent<ResourceStack>(pile)->quantity;
	}

} // namespace ecs
