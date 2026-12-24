#include "ColonySupply.h"

#include "ColonyStock.h"
#include "PlacedItemSystem.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../components/Task.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		/// One way of getting one item, or a wait for any of several, and the goal already open for it (0 for none).
		struct SupplyWay {
			GoalType			  type{};
			std::vector<uint32_t> items;
			GoalStatus			  status = GoalStatus::Available;
			uint64_t			  goalId = 0;
		};

		/// Whether `child` brings goods to its root: a construction site's marks are its children too.
		[[nodiscard]] bool bringsGoods(const GoalTask& child) {
			return child.type == GoalType::Haul || child.type == GoalType::Harvest;
		}
	} // namespace

	const ColonySupply::Knowledge& ColonySupply::known() {
		if (!knowledge.has_value()) {
			const auto& registry = assets::AssetRegistry::Get();
			knowledge.emplace();
			knowledge->stock = collectColonyStock(world, registry);
			knowledge->harvest = collectColonyHarvest(world, registry);
			knowledge->claims.rebuild(world);
			for (auto [colonist, task] : world.view<Task>()) {
				const ChainGoal& goal = task.chain.goal;
				if (task.chain.active() && goal.item != 0 && goal.expectedYield == 0 && !goal.carried) {
					knowledge->fetches.emplace(goal.rootGoalId, goal.item);
				}
			}
		}
		return *knowledge;
	}

	bool ColonySupply::keepGoals(uint64_t rootGoalId, std::span<const uint32_t> items, std::span<const uint32_t> anyOf) {
		auto&			goals = GoalTaskRegistry::Get();
		const GoalTask* root = goals.getGoal(rootGoalId);
		if (root == nullptr) {
			return false;
		}
		const bool			   noRoom = nowhereToStand(world, root->destinationEntity);
		std::vector<SupplyWay> ways;
		bool				   allIn = anyOf.empty();
		const auto			   open = [&](GoalType type, std::vector<uint32_t> accepted, GoalStatus status) {
			ways.push_back({.type = type, .items = std::move(accepted), .status = noRoom ? GoalStatus::NowhereToStand : status});
		};
		for (const uint32_t item : items) {
			const uint32_t need = goals.remainingNeed(world, rootGoalId, item, NeedBasis::Stock);
			if (need == 0) {
				continue;
			}
			allIn = false;
			const bool inStock = known().stock.contains(item);
			const bool harvestable = known().harvest.knows(item);
			if (inStock || !harvestable || known().fetches.contains({rootGoalId, item})) {
				const bool waits = !inStock && !harvestable && known().claims.inFlight(rootGoalId, item, ClaimExclusion{}) < need;
				open(GoalType::Haul, {item}, waits ? GoalStatus::NoSource : GoalStatus::Available);
			}
			if (harvestable) {
				open(GoalType::Harvest, {item}, GoalStatus::Available);
			}
		}
		if (!anyOf.empty()) {
			open(GoalType::Haul, {anyOf.begin(), anyOf.end()}, GoalStatus::NoSource);
		}

		std::vector<uint64_t> closed;
		for (const GoalTask* child : goals.getChildGoals(rootGoalId)) {
			if (!bringsGoods(*child)) {
				continue;
			}
			const auto way = std::ranges::find_if(ways, [&](const SupplyWay& candidate) {
				return candidate.goalId == 0 && candidate.type == child->type && candidate.items == child->acceptedDefNameIds;
			});
			if (way != ways.end()) {
				way->goalId = child->id;
			} else {
				closed.push_back(child->id);
			}
		}
		for (const uint64_t goalId : closed) {
			goals.removeGoal(goalId);
		}
		for (const SupplyWay& way : ways) {
			if (way.goalId != 0) {
				goals.updateGoal(way.goalId, [&way](GoalTask& goal) { goal.status = way.status; });
				continue;
			}
			GoalTask child;
			child.type = way.type;
			child.owner = root->owner;
			child.destinationEntity = root->destinationEntity;
			child.destinationPosition = root->destinationPosition;
			child.acceptedDefNameIds = way.items;
			child.parentGoalId = rootGoalId;
			child.status = way.status;
			child.yieldDefNameId = way.type == GoalType::Harvest ? way.items.front() : 0U;
			goals.createGoal(std::move(child));
		}
		return allIn;
	}

	void holdSupplyGoals(uint64_t rootGoalId) {
		auto&				  goals = GoalTaskRegistry::Get();
		std::vector<uint64_t> held;
		for (const GoalTask* child : goals.getChildGoals(rootGoalId)) {
			if (bringsGoods(*child)) {
				held.push_back(child->id);
			}
		}
		for (const uint64_t goalId : held) {
			goals.updateGoal(goalId, [](GoalTask& goal) { goal.status = GoalStatus::Blocked; });
		}
	}

} // namespace ecs
