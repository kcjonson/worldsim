#include "ColonySupply.h"

#include "ColonyStock.h"
#include "PlacedItemSystem.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		/// One way of getting one item, and the goal already open for it (0 for none).
		struct SupplyWay {
			GoalType   type{};
			uint32_t   item = 0;
			GoalStatus status = GoalStatus::Available;
			uint64_t   goalId = 0;
		};

		/// Whether `child` brings goods to its root: a construction site's marks are its children too.
		[[nodiscard]] bool bringsGoods(const GoalTask& child) {
			return child.type == GoalType::Haul || child.type == GoalType::Harvest;
		}
	} // namespace

	bool ColonySupply::keepGoals(uint64_t rootGoalId, std::span<const uint32_t> items) {
		auto&			goals = GoalTaskRegistry::Get();
		const GoalTask* root = goals.getGoal(rootGoalId);
		if (root == nullptr) {
			return false;
		}
		const bool			   noRoom = nowhereToStand(world, root->destinationEntity);
		std::vector<SupplyWay> ways;
		bool				   allIn = true;
		const auto			   open = [&](GoalType type, uint32_t item, GoalStatus status) {
			ways.push_back({.type = type, .item = item, .status = noRoom ? GoalStatus::NowhereToStand : status});
		};
		for (const uint32_t item : items) {
			if (goals.remainingNeed(world, rootGoalId, item, NeedBasis::Stock) == 0) {
				continue;
			}
			allIn = false;
			if (!stock.has_value()) {
				stock = collectColonyStock(world, assets::AssetRegistry::Get());
				harvest = collectColonyHarvest(world, assets::AssetRegistry::Get());
			}
			const bool inStock = stock->contains(item);
			const bool harvestable = harvest->knows(item);
			if (inStock || !harvestable) {
				open(GoalType::Haul, item, inStock ? GoalStatus::Available : GoalStatus::NoSource);
			}
			if (harvestable) {
				open(GoalType::Harvest, item, GoalStatus::Available);
			}
		}

		std::vector<uint64_t> closed;
		for (const GoalTask* child : goals.getChildGoals(rootGoalId)) {
			if (!bringsGoods(*child)) {
				continue;
			}
			const auto way = std::ranges::find_if(ways, [&](const SupplyWay& candidate) {
				return candidate.goalId == 0 && candidate.type == child->type &&
					   std::ranges::find(child->acceptedDefNameIds, candidate.item) != child->acceptedDefNameIds.end();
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
			child.acceptedDefNameIds = {way.item};
			child.parentGoalId = rootGoalId;
			child.status = way.status;
			child.yieldDefNameId = way.type == GoalType::Harvest ? way.item : 0U;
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
