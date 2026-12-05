#include "ActionSystem.h"

#include "../World.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"
#include "../components/Action.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Needs.h"
#include "../components/Skills.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"

#include <utils/Log.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <variant>

namespace ecs {

	void ActionSystem::update(float deltaTime) {
		// Actions advance on game time, so fast-forward (3x/10x) speeds up work and pause
		// freezes it. TimeSystem is always registered in-game; unit tools/tests that omit it
		// fall back to real time (scale 1.0), keeping action durations equal to seconds there.
		float timeScale = 1.0F;
		if (auto* timeSystem = world->tryGetSystem<TimeSystem>()) {
			timeScale = timeSystem->effectiveTimeScale();
		}
		const float scaledDt = deltaTime * timeScale;
		forgetGoneWalls();
		builderStands.clear();

		// Process all colonists with the required components.
		//
		// Action Interruption Policy: a non-interruptable action (every one but Sleep)
		// runs to completion; AIDecisionSystem holds the task until it ends, unless the
		// colonist loses the task another way (direct control, or a snap back onto the
		// nav mesh), which clears the action with it. When AIDecisionSystem switches away
		// from an interruptable one, it clears the action with the task, and nothing
		// resumes: an action paying at its end pays nothing, and one paying along keeps
		// what it has paid.
		for (auto [entity, position, task, action, needs, memory, inventory] :
			 world->view<Position, Task, Action, NeedsComponent, Memory, Inventory>()) {

			if (task.type == TaskType::Chain) {
				runChain(
					scaledDt,
					{.entity = entity,
					 .position = position,
					 .task = task,
					 .action = action,
					 .needs = needs,
					 .memory = memory,
					 .inventory = inventory}
				);
				continue;
			}

			if (task.state == TaskState::Moving && task.type == TaskType::Craft && !task.standsInUseArea &&
				glm::distance(position.value, task.targetPosition) <= kActionReachMeters) {
				task.state = TaskState::Arrived;
				if (auto* movementTarget = world->getComponent<MovementTarget>(entity)) {
					movementTarget->active = false;
				}
				if (auto* navPath = world->getComponent<NavPath>(entity)) {
					navPath->valid = false;
				}
			}

			if (task.state != TaskState::Arrived) {
				continue;
			}

			if (task.type != TaskType::Craft) {
				// A task with no action (a player's move order) just clears when arrived
				task.clear();
				task.timeSinceEvaluation = 0.0F;
				continue;
			}

			// Start action if not already active
			if (!action.isActive()) {
				startCraftAction(task, action);

				// Only a genuine start counts: the craft declines when the station's store no longer holds every input.
				if (action.isActive()) {
					actionStarted(entity, task, action, memory);
				}

				// A craft that starts nothing cannot be done, so the task ends and the colonist decides again instead of
				// standing on an Arrived task with no action.
				if (!action.isActive()) {
					LOG_DEBUG(
						Engine, "[Action] Entity %llu: nothing to start for its task (type %d) - ending it",
						static_cast<unsigned long long>(entity), static_cast<int>(task.type)
					);
					task.clear();
					task.timeSinceEvaluation = 0.0F;
					continue;
				}
			}

			// Every action's first tick, factory-started or not: where it started is where its spawn lands.
			if (action.state == ActionState::Starting) {
				action.startPosition = position.value;
			}
			const Actor actor{.entity = entity, .position = position.value, .needs = needs, .inventory = inventory, .memory = memory};
			advanceAction(scaledDt, actor, action);

			// Update WorkQueue progress for craft actions (for UI progress bar)
			if (action.hasCraftingEffect() && action.isActive()) {
				const auto& craftEff = action.craftingEffect();
				auto*		workQueue = world->getComponent<WorkQueue>(static_cast<EntityID>(craftEff.stationEntityId));
				if (workQueue != nullptr) {
					workQueue->progress = action.progress();
				}
			}

			// Complete action if done
			if (action.isComplete()) {
				completeAction(entity, position, action, needs, task, inventory, memory);
			}
		}

		for (const ActionEvent& event : m_reportedActions) {
			for (const ActionObserver& observer : m_actionObservers) {
				observer(event);
			}
		}
		m_reportedActions.clear();
	}

	void ActionSystem::actionStarted(EntityID entity, Task& task, Action& action, const Memory& memory) {
		// A duration from the target's durability is work, not a fixed time: the action is created with the durability
		// (work units) in `duration`, converted to seconds here using the colonist's level in the entry's skill (time =
		// durability / rate). A skilled chopper fells a tree faster. Sampled once per action; other actions keep their
		// authored seconds.
		if (action.values->duration == assets::ActionDuration::FromDurability) {
			float skillLevel = 0.0F;
			if (const auto* skills = world->getComponent<Skills>(entity)) {
				skillLevel = skills->getLevel(action.values->skill);
			}
			action.duration /= harvestWorkRate(skillLevel);
		}
		LOG_INFO(
			Engine,
			"[Action] Entity %llu: Started %s action (%.1fs duration)",
			static_cast<unsigned long long>(entity),
			actionName(action),
			action.duration
		);
		if (!continuesWork(action)) {
			reportAction(entity, action, ActionMoment::Started, task, memory);
		}
	}

	void ActionSystem::advanceAction(float deltaTime, const Actor& actor, Action& action) {
		const ActionValues& values = *action.values;
		switch (values.bound) {
			case ActionBound::Work:
				advanceWork(deltaTime, std::get<WorkRow>(values.effects[values.boundRow]), action, actor.entity);
				return;
			case ActionBound::Restore:
				advanceRestore(deltaTime, std::get<RestoreRow>(values.effects[values.boundRow]), action, actor.needs);
				return;
			case ActionBound::Consume:
				advanceRounds(deltaTime, std::get<ConsumeRow>(values.effects[values.boundRow]), actor, action);
				return;
			case ActionBound::None:
				break;
		}
		processAction(deltaTime, action);
		if (values.pays == assets::Pays::Along) {
			payAlong(action, actor.needs);
		}
	}

	void ActionSystem::processAction(float deltaTime, Action& action) {
		// Update elapsed time
		action.elapsed += deltaTime;

		// Transition from Starting to InProgress
		if (action.state == ActionState::Starting) {
			action.state = ActionState::InProgress;
		}

		// Check for completion
		if (action.elapsed >= action.duration) {
			action.state = ActionState::Complete;
		}
	}

	void ActionSystem::payAlong(Action& action, NeedsComponent& needs) {
		const ActionValues& values = *action.values;
		const float			done = action.duration > 0.0F ? std::min(action.elapsed / action.duration, 1.0F) : 1.0F;
		const float			share = earnedShare(action.paidFraction, done, values.curve);
		action.paidFraction = done;
		for (std::size_t index = 0; index < values.effects.size(); ++index) {
			if (const auto* restore = std::get_if<RestoreRow>(&values.effects[index])) {
				payRestore(index, *restore, restoredAmount(*restore, action.context) * share, action, needs);
			}
		}
	}

	void ActionSystem::advanceRestore(float deltaTime, const RestoreRow& row, Action& action, NeedsComponent& needs) {
		action.elapsed += deltaTime;
		if (action.state == ActionState::Starting) {
			action.state = ActionState::InProgress;
		}
		const Need* need = restoredNeed(row, action.context, needs);
		const float rate = restoredAmount(row, action.context) / row.seconds;
		const auto	reached = [&] {
			 return rate > 0.0F ? need->value >= row.upTo : need->value <= row.upTo;
		};
		if (need == nullptr || reached()) {
			action.state = ActionState::Complete;
			return;
		}
		const float toBound = row.upTo - need->value;
		const float step = rate > 0.0F ? std::min(rate * deltaTime, toBound) : std::max(rate * deltaTime, toBound);
		payRestore(action.values->boundRow, row, step, action, needs);
		++action.rounds;
		if (reached()) {
			action.state = ActionState::Complete;
		}
	}

	void ActionSystem::payRestore(std::size_t index, const RestoreRow& row, float amount, Action& action, NeedsComponent& needs) {
		applyRestore(row, amount, action.context, needs);
		if (index == action.values->primaryRow) {
			action.restored += amount;
		}
	}

	void ActionSystem::advanceRounds(float deltaTime, const ConsumeRow& row, const Actor& actor, Action& action) {
		action.elapsed += deltaTime;
		if (action.state == ActionState::Starting) {
			action.state = ActionState::InProgress;
		}
		// A creature without the need has nothing to consume toward.
		const uint8_t slot = actionNeedSlots.slotOf(actor.needs, row.need);
		while (slot != kNoNeedSlot && actor.needs.at(slot).value < row.upTo) {
			if (action.elapsed < static_cast<float>(action.rounds + 1) * row.seconds) {
				return;
			}
			if (!applyRows(actor, action, RowsDue::All)) {
				break;
			}
			++action.rounds;
		}
		action.state = ActionState::Complete;
	}

	bool ActionSystem::applyRows(const Actor& actor, Action& action, RowsDue due) {
		const ActionValues& values = *action.values;
		for (std::size_t index = 0; index < values.effects.size(); ++index) {
			const EffectRow& row = values.effects[index];
			if ((due == RowsDue::AllButBound && index == values.boundRow) ||
				(due == RowsDue::AllButRestores && std::holds_alternative<RestoreRow>(row))) {
				continue;
			}
			bool took = true;
			if (const auto* restore = std::get_if<RestoreRow>(&row)) {
				payRestore(index, *restore, restoredAmount(*restore, action.context), action, actor.needs);
			} else if (const auto* consume = std::get_if<ConsumeRow>(&row)) {
				took = applyConsume(*consume, action, actor.inventory);
			} else if (const auto* take = std::get_if<TakeRow>(&row)) {
				took = applyTake(*take, action, actor.position, actor.inventory, actor.memory);
			} else if (std::holds_alternative<PutRow>(row)) {
				took = applyPut(action, actor.position, actor.inventory);
			} else if (const auto* work = std::get_if<WorkRow>(&row)) {
				took = completeWork(*work, action);
			} else if (std::holds_alternative<CraftRow>(row)) {
				took = applyCraft(action, actor.inventory);
			} else if (const auto* spawn = std::get_if<SpawnRow>(&row)) {
				took = applySpawn(*spawn, action.startPosition, actor.inventory);
			} else if (std::holds_alternative<InstallRow>(row)) {
				took = applyInstall(action, actor.inventory);
			}
			if (!took) {
				return false;
			}
		}
		return true;
	}

	bool ActionSystem::refuseWithoutTarget(const Action& action, const char* element) {
		LOG_WARNING(Engine, "[Action] %s: its <%s> has no target to act on, so it takes nothing", action.values->id.c_str(), element);
		return false;
	}

	void ActionSystem::applyRestore(const RestoreRow& row, float amount, const EffectContext& context, NeedsComponent& needs) {
		if (Need* need = restoredNeed(row, context, needs)) {
			need->move(amount);
		}
	}

	Need* ActionSystem::restoredNeed(const RestoreRow& row, const EffectContext& context, NeedsComponent& needs) {
		// A creature without the need is not restored.
		NeedsComponent* restored = row.onTarget ? world->getComponent<NeedsComponent>(context.targetCreature) : &needs;
		const uint8_t	slot = restored != nullptr ? actionNeedSlots.slotOf(*restored, row.need) : kNoNeedSlot;
		return slot != kNoNeedSlot ? &restored->at(slot) : nullptr;
	}

	bool ActionSystem::finishAction(
		EntityID		entity,
		const Position& position,
		Action&			action,
		NeedsComponent& needs,
		Task&			task,
		Inventory&		inventory,
		Memory&			memory
	) {
		// The rows not yet paid apply in the order written, and the action finishes only when every one takes: a
		// restore, a spawn, and a construction bound reached always take; the rest can find their thing gone at
		// completion, which stops the rows after it. An action paying along has paid its restores; an open-ended
		// one has paid its bound (a work bound's row completing signals the layer above, which knows the
		// ConstructionWorld), and an open-ended consume has applied every row once per round. An open-ended
		// restore or consume already at its bound when it started has paid nothing and finishes nothing.
		const ActionValues& values = *action.values;
		const Actor			actor{.entity = entity, .position = position.value, .needs = needs, .inventory = inventory, .memory = memory};
		bool				took = true;
		switch (values.bound) {
			case ActionBound::None:
				took = applyRows(actor, action, values.pays == assets::Pays::Along ? RowsDue::AllButRestores : RowsDue::All);
				break;
			case ActionBound::Work:
				took = applyRows(actor, action, RowsDue::All);
				break;
			case ActionBound::Restore:
				took = action.rounds > 0 && applyRows(actor, action, RowsDue::AllButBound);
				break;
			case ActionBound::Consume:
				took = action.rounds > 0;
				break;
		}
		// What the action restores to the need it serves: a fixed-duration action's whole amount, offered whether or not
		// its rows took; an open-ended one's what it paid as it went.
		float restored = action.restored;
		if (values.bound == ActionBound::None && values.primaryRow != kNoRow) {
			restored = restoredAmount(std::get<RestoreRow>(values.effects[values.primaryRow]), action.context);
		}
		LOG_INFO(
			Engine,
			"[Action] Entity %llu: Completed %s action (restored %.1f%%)",
			static_cast<unsigned long long>(entity),
			actionName(action),
			restored
		);
		if (took) {
			reportAction(entity, action, ActionMoment::Finished, task, memory);
		}
		return took;
	}

	void ActionSystem::completeAction(
		EntityID		entity,
		const Position& position,
		Action&			action,
		NeedsComponent& needs,
		Task&			task,
		Inventory&		inventory,
		Memory&			memory
	) {
		finishAction(entity, position, action, needs, task, inventory, memory);

		// Clear the action and task
		action.clear();
		task.clear();
		task.timeSinceEvaluation = 0.0F;
	}

	void ActionSystem::reportAction(EntityID entity, const Action& action, ActionMoment moment, const Task& task, const Memory& memory) {
		if (m_actionObservers.empty()) {
			return;
		}
		const auto& registry = assets::AssetRegistry::Get();
		uint32_t	about = 0;
		if (action.context.consumedDefNameId != 0) {
			about = action.context.consumedDefNameId;
		} else if (action.hasCraftingEffect() && !action.craftingEffect().outputs.empty()) {
			about = registry.getDefNameId(action.craftingEffect().outputs.front().first);
		} else if (action.hasCollectionEffect()) {
			about = registry.getDefNameId(action.collectionEffect().sourceDefName);
		} else if (action.hasDepositEffect()) {
			about = registry.getDefNameId(action.depositEffect().itemDefName);
		} else if (task.type == TaskType::Chain) {
			about = task.chain.stepTarget.defNameId;
		}
		m_reportedActions.push_back(
			{.colonist = entity, .type = action.type, .action = action.values->entry, .moment = moment, .aboutDefinition = about}
		);
	}

	bool ActionSystem::continuesWork(const Action& action) const {
		if (action.hasProgressEffect()) {
			const ProgressEffect&	  effect = action.progressEffect();
			const StructureBlueprint* blueprint = world->getComponent<StructureBlueprint>(static_cast<EntityID>(effect.targetEntityId));
			if (blueprint == nullptr) {
				return false;
			}
			const auto& work = std::get<WorkRow>(action.values->effects[action.values->boundRow]);
			return work.down ? blueprint->teardownBegun : blueprint->workDone > 0.0F;
		}
		if (action.hasCraftingEffect()) {
			const CraftingEffect& effect = action.craftingEffect();
			const WorkQueue*	  queue = world->getComponent<WorkQueue>(static_cast<EntityID>(effect.stationEntityId));
			const CraftingJob*	  job = queue != nullptr ? queue->getNextJob() : nullptr;
			return job != nullptr && job->recipeDefName == effect.recipeDefName && job->completed > 0;
		}
		return false;
	}

	void ActionSystem::headTo(EntityID entity, Task& task, glm::vec2 target) {
		// A route still out was asked for the leg just finished.
		if (task.routeTicket != 0) {
			if (auto* nav = world->tryGetSystem<NavigationSystem>()) {
				nav->cancelRoute(task.routeTicket);
			}
			task.routeTicket = 0;
		}
		// Moving with an active target and no route: the AI asks for the route to the new target, so the
		// colonist never slides straight at it, and the old leg's route can't carry him the wrong way.
		task.targetPosition = target;
		task.obstructedTarget.reset();
		task.standsInUseArea = false;
		task.state			= TaskState::Moving;
		if (auto* movementTarget = world->getComponent<MovementTarget>(entity)) {
			movementTarget->target = target;
			movementTarget->active = true;
		}
		if (auto* navPath = world->getComponent<NavPath>(entity)) {
			navPath->valid = false;
		}
	}

} // namespace ecs
