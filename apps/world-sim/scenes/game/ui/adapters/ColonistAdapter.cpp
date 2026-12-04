#include "ColonistAdapter.h"

#include <ecs/ColonyMembership.h>
#include <ecs/components/Action.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Mood.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Transform.h>
#include <ecs/components/Task.h>
#include <ecs/systems/AIDecisionSystem.h>

namespace world_sim::adapters {

	namespace {
		// Concise verb for the roster tile's meter. Kept short for the narrow card; the
		// dossier carries the richer, nav-aware phrasing.
		std::string taskLabel(const ecs::World& world, const ecs::Task& task) {
			switch (task.type) {
				case ecs::TaskType::Craft:         return "Crafting";
				case ecs::TaskType::Haul:          return "Hauling";
				case ecs::TaskType::Harvest:       return "Harvesting";
				case ecs::TaskType::Build:         return "Building";
				case ecs::TaskType::Deconstruct:   return "Deconstructing";
				case ecs::TaskType::Chain:
					// By the kind of entry its option came from, as the hand-written tasks are named by type.
					switch (task.chain.entryKind) {
						case ecs::ChainEntryKind::Need: return "Tending need";
						case ecs::ChainEntryKind::Work:
							if (const std::string* card = world.getSystem<ecs::AIDecisionSystem>().workCardOf(task)) {
								return *card;
							}
							return "Working";
						case ecs::ChainEntryKind::Idle:
							if (const std::string* card = world.getSystem<ecs::AIDecisionSystem>().idleCardOf(task)) {
								return *card;
							}
							return "Idling";
						case ecs::ChainEntryKind::Order:
							if (const std::string* label = world.getSystem<ecs::AIDecisionSystem>().orderLabelOf(task)) {
								return *label;
							}
							break;
						case ecs::ChainEntryKind::None: break;
					}
					return ecs::kRunningChainLabel;
				default:                           return "";
			}
		}
	} // namespace

	ColonistActivity getColonistActivity(ecs::World& world, ecs::EntityID colonist) {
		const auto* task = world.getComponent<ecs::Task>(colonist);
		// With no task he stands: holding with a reason (no ground to walk yet) reads "Waiting"; with none the card
		// reads "Idle" (ColonistListItem).
		if (task == nullptr || !task->isActive()) {
			return {task != nullptr && !task->reason.empty() ? "Waiting" : "", -1.0F};
		}

		// Progress comes from the running action, if it has started. Before that (still
		// walking over) the colonist has a task but no live action, so progress stays <0
		// and the tile shows the labelled-but-empty track.
		float progress = -1.0F;
		if (const auto* action = world.getComponent<ecs::Action>(colonist); action != nullptr && action->isActive()) {
			if (action->hasProgressEffect()) {
				// Build/Deconstruct advance the blueprint's workDone, not the action clock.
				// Deconstruct counts workDone DOWN, so its meter is the complement (see
				// StructureBlueprint::displayProgress) -- raw progress() would run backwards.
				if (task->buildBlueprintEntityId != 0) {
					if (const auto* bp = world.getComponent<ecs::StructureBlueprint>(static_cast<ecs::EntityID>(task->buildBlueprintEntityId))) {
						progress = bp->displayProgress(task->type == ecs::TaskType::Deconstruct);
					}
				}
			} else {
				progress = action->progress();
			}
		}

		return {taskLabel(world, *task), progress};
	}

	std::vector<ColonistData> getColonists(ecs::World& world) {
		std::vector<ColonistData> result;

		// The colony's members; a human who left the colony is no colonist the player sees.
		for (auto [entity, colonist, member, mood] : world.view<ecs::Colonist, ecs::ColonyMember, ecs::Mood>()) {
			Foundation::Vec2 position{0.0F, 0.0F};
			if (const auto* pos = world.getComponent<ecs::Position>(entity)) {
				position = {pos->value.x, pos->value.y};
			}

			ColonistActivity activity = getColonistActivity(world, entity);
			result.push_back({
				.id = entity,
				.name = colonist.name,
				.mood = mood.value,
				.position = position,
				.activity = std::move(activity.label),
				.activityProgress = activity.progress,
				.playerControlled = world.getComponent<ecs::PlayerControlled>(entity) != nullptr,
			});
		}

		return result;
	}

} // namespace world_sim::adapters
