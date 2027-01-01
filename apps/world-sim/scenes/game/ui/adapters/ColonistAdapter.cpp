#include "ColonistAdapter.h"

#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/WorkRowStats.h>
#include <ecs/components/Action.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/HeldControl.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/components/Task.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/StripSystem.h>
#include <fields/WorkedGround.h>

#include <bit>
#include <cstdlib>
#include <string>
#include <utility>

namespace world_sim::adapters {

	namespace {
		// Concise verb for the roster tile's meter. Kept short for the narrow card; the
		// dossier carries the richer, nav-aware phrasing.
		std::string taskLabel(const ecs::World& world, ecs::EntityID colonist, const ecs::Task& task) {
			if (!task.chain.active()) {
				return "";
			}
			// An idle row's own text, one out searching for a need's source included.
			if (task.chain.idleRow != nullptr) {
				if (const std::string* card = world.getSystem<ecs::AIDecisionSystem>().idleCardOf(task)) {
					return *card;
				}
			}
			// By the kind of entry its option came from.
			switch (task.chain.entryKind) {
				case ecs::ChainEntryKind::Need:
					if (const std::string* label = servedBehaviorLabel(world, colonist, task)) {
						return *label;
					}
					break;
				case ecs::ChainEntryKind::Work:
					if (const std::string* card = world.getSystem<ecs::AIDecisionSystem>().workCardOf(task)) {
						return *card;
					}
					return "Working";
				case ecs::ChainEntryKind::Idle: return "Idling";
				case ecs::ChainEntryKind::Order:
					if (const std::string* label = world.getSystem<ecs::AIDecisionSystem>().orderLabelOf(task)) {
						return *label;
					}
					break;
				// The card's own short text, since the label names the target and a long name would not fit; the info
				// panel reads the whole label.
				case ecs::ChainEntryKind::LowMood:
					if (const std::string* card = world.getSystem<ecs::AIDecisionSystem>().lowMoodCardOf(task)) {
						return *card;
					}
					break;
				case ecs::ChainEntryKind::Change:
					if (const std::string* label = world.getSystem<ecs::AIDecisionSystem>().changeLabelOf(task)) {
						return *label;
					}
					break;
				case ecs::ChainEntryKind::None: break;
			}
			return ecs::kRunningChainLabel;
		}
	} // namespace

	const std::string* servedBehaviorLabel(const ecs::World& world, ecs::EntityID colonist, const ecs::Task& task) {
		const auto* needs = world.getComponent<ecs::NeedsComponent>(colonist);
		if (needs == nullptr || !task.chain.active() || task.chain.needs == 0 || task.chain.idleRow != nullptr) {
			return nullptr;
		}
		const std::string& label = needs->behaviorLabelOf(static_cast<std::size_t>(std::countr_zero(task.chain.needs)));
		return label.empty() ? nullptr : &label;
	}

	std::string taskText(const ecs::World& world, ecs::EntityID creature, const ecs::Task& task) {
		const std::string* label = task.chain.entryKind == ecs::ChainEntryKind::Need ? servedBehaviorLabel(world, creature, task) : nullptr;
		if (label != nullptr) {
			return *label;
		}
		const auto*					actions = world.tryGetSystem<ecs::ActionSystem>();
		const assets::EntryLibrary* library = actions != nullptr ? actions->entries() : nullptr;
		return library != nullptr ? ecs::taskReason(*library, task) : task.reason;
	}

	float actionProgress(const ecs::World& world, ecs::EntityID creature, const ecs::Action& action) {
		if (action.hasWorkedBlueprint()) {
			// A `<work>` advances its blueprint's workDone, not the action clock. Work counting
			// down (a teardown) shows the complement (StructureBlueprint::displayProgress), or
			// raw progress() would run backwards.
			const auto& work = std::get<ecs::WorkRow>(action.values->effects[action.values->boundRow]);
			const auto* blueprint = world.getComponent<ecs::StructureBlueprint>(static_cast<ecs::EntityID>(action.workedBlueprint().targetEntityId));
			return blueprint != nullptr ? blueprint->displayProgress(work.down) : -1.0F;
		}
		if (action.hasCraftAtStation()) {
			// A craft resumed after an interruption runs only the work left, so its own clock would restart at 0; the
			// job's work is the unit's real progress, as the station panel shows it.
			const auto&				 craft = action.craftAtStation();
			const auto*				 queue = world.getComponent<ecs::WorkQueue>(static_cast<ecs::EntityID>(craft.stationEntityId));
			const ecs::CraftingJob*	 job = queue != nullptr ? queue->getNextJob() : nullptr;
			const assets::RecipeDef* recipe = assets::RecipeRegistry::Get().getRecipe(craft.recipeDefName);
			return job != nullptr && recipe != nullptr && job->isFor(craft.recipeDefName, craft.material) ? job->progress(recipe->workAmount)
																										 : action.progress();
		}
		if (const ecs::WorkedStrip* till = action.workedStrip()) {
			const auto*			   strips = world.tryGetSystem<ecs::StripSystem>();
			const fields::Stretch* stretch = strips != nullptr ? strips->stretchOf(creature, till->strip) : nullptr;
			return stretch != nullptr ? static_cast<float>(stretch->workedMm / static_cast<double>(std::abs(stretch->to - stretch->from)))
									  : -1.0F;
		}
		// A cut taken up part-way runs only the work left, as a craft does; the plant's own is the progress.
		const auto* actions = world.tryGetSystem<ecs::ActionSystem>();
		return (actions != nullptr ? actions->cutProgress(action) : std::nullopt).value_or(action.progress());
	}

	ColonistActivity getColonistActivity(ecs::World& world, ecs::EntityID colonist) {
		// The card reads "Idle" for an empty label (ColonistListItem). One taken over in a pause has his task until the game
		// runs, and is shown without it already.
		if (ecs::shownAsControlled(world, colonist) || ecs::standsIdle(world, colonist)) {
			return {"", -1.0F};
		}
		const auto* task = world.getComponent<ecs::Task>(colonist);
		// With no chain he stands, held for a reason (no ground to walk yet).
		if (!task->isActive()) {
			return {"Waiting", -1.0F};
		}

		// Progress comes from the running action, if it has started. Before that (still
		// walking over) the colonist has a task but no live action, so progress stays <0
		// and the tile shows the labelled-but-empty track.
		// A mood episode lasts hours and its label is the news, not how far along an action is: no progress shows.
		float progress = -1.0F;
		if (const auto* action = world.getComponent<ecs::Action>(colonist);
			action != nullptr && action->isActive() && world.getComponent<ecs::LowMoodEpisode>(colonist) == nullptr) {
			progress = actionProgress(world, colonist, *action);
		}

		return {taskLabel(world, colonist, *task), progress};
	}

	std::vector<ColonistData> getColonists(ecs::World& world) {
		std::vector<ColonistData> result;

		// The colony's members; a human who left the colony is no colonist the player sees.
		for (auto [entity, colonist, member, mood] : world.view<ecs::Colonist, ecs::ColonyMember, ecs::Mood>()) {
			ColonistActivity activity = getColonistActivity(world, entity);
			result.push_back({
				.id = entity,
				.name = colonist.name,
				.mood = mood.value,
				.activity = std::move(activity.label),
				.activityProgress = activity.progress,
				.playerControlled = ecs::shownAsControlled(world, entity),
				.inEpisode = world.getComponent<ecs::LowMoodEpisode>(entity) != nullptr,
			});
		}

		return result;
	}

	std::string firstNameOf(const std::string& full) {
		return full.substr(0, full.find(' '));
	}

} // namespace world_sim::adapters
