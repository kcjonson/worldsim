#include "ColonyGoalWork.h"

#include "ChainClaims.h"

#include "../World.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Task.h"

#include <algorithm>

namespace ecs {

	ColonyGoalWork::ColonyGoalWork(World& world, ClaimIndex& claimIndex)
		: claims(claimIndex) {
		claimIndex.rebuild(world);
		const auto addWorker = [](std::unordered_map<uint64_t, std::vector<EntityID>>& byKey, uint64_t key, EntityID colonist) {
			byKey[key].push_back(colonist);
		};
		for (auto [colonist, identity, task] : world.view<Colonist, Task>()) {
			// A work chain works for the goal it was offered for, and a cut whose goods are lifted for its root, where it
			// carries them.
			if (task.chain.active() && task.chain.goal.goalId != 0) {
				const ChainGoal& goal = task.chain.goal;
				const bool		 delivering = goal.expectedYield > 0 && task.chain.goodsTaken && goal.rootGoalId != 0;
				addWorker(workersByGoal, delivering ? goal.rootGoalId : goal.goalId, colonist);
			}

			const auto* trace = world.getComponent<DecisionTrace>(colonist);
			if (trace == nullptr) {
				continue;
			}
			for (const EvaluatedOption& option : trace->options) {
				const bool open = option.status == OptionStatus::Selected || option.status == OptionStatus::Available;
				const bool offered = open || option.status == OptionStatus::NoRoom || option.status == OptionStatus::Reserved;
				const bool sourceFree = open || option.status == OptionStatus::NoRoom || option.status == OptionStatus::Regrowing;
				if (!offered && !sourceFree) {
					continue;
				}
				const uint64_t goal = option.chainGoalId;
				if (goal == 0) {
					continue;
				}
				Offers& toGoal = offers[goal];
				// Every option of one colonist comes before the next colonist's, so this lists each once.
				if (offered && (toGoal.colonists.empty() || toGoal.colonists.back() != colonist)) {
					toGoal.colonists.push_back(colonist);
				}
				toGoal.sourceFree = toGoal.sourceFree || sourceFree;
				toGoal.reserved = toGoal.reserved || option.status == OptionStatus::Reserved;
			}
		}
	}

	std::span<const EntityID> ColonyGoalWork::workersOf(const GoalTask& goal) const {
		if (const auto it = workersByGoal.find(goal.id); it != workersByGoal.end()) {
			return it->second;
		}
		return {};
	}

	std::span<const EntityID> ColonyGoalWork::offeredTo(uint64_t goalId) const {
		const auto it = offers.find(goalId);
		return it != offers.end() ? std::span<const EntityID>{it->second.colonists} : std::span<const EntityID>{};
	}

	bool ColonyGoalWork::allSourcesClaimed(uint64_t goalId) const {
		const auto it = offers.find(goalId);
		return it != offers.end() && it->second.reserved && !it->second.sourceFree;
	}

	bool ColonyGoalWork::hasWork(const GoalTask& goal) const {
		return goal.owner != GoalOwner::StorageGoalSystem || !offeredTo(goal.id).empty() || !workersOf(goal).empty();
	}

	std::optional<GoalItemCount> ColonyGoalWork::itemCount(World& world, const GoalTask& goal) const {
		const bool oneItem = goal.acceptedDefNameIds.size() == 1 && goal.acceptedCategories.empty();
		if ((goal.type != GoalType::Harvest && goal.type != GoalType::Haul) || !oneItem) {
			return std::nullopt;
		}
		const auto&		registry = GoalTaskRegistry::Get();
		const GoalTask* root = registry.getGoal(registry.rootOf(goal.id));
		if (root == nullptr) {
			return std::nullopt;
		}
		const uint32_t item = goal.acceptedDefNameIds.front();
		const uint32_t onTheWay = claims.inFlight(root->id, item, ClaimExclusion{});
		if (goal.type == GoalType::Haul && goal.owner == GoalOwner::StorageGoalSystem) {
			return GoalItemCount{.onTheWay = onTheWay};
		}
		const NeedBasis basis = goal.type == GoalType::Harvest ? harvestBasis(*root) : NeedBasis::Stock;
		const uint32_t	need = registry.remainingNeed(world, root->id, item, basis);
		return GoalItemCount{.needed = need - std::min(need, onTheWay), .onTheWay = onTheWay};
	}

	bool ColonyGoalWork::waitsOnTool(World& world, const GoalTask& goal) const {
		if (goal.missingTool.empty()) {
			return false;
		}
		const auto count = itemCount(world, goal);
		return !count.has_value() || count->needed > 0;
	}

} // namespace ecs
