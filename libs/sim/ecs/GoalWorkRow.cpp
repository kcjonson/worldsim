#include "GoalWorkRow.h"

#include "World.h"
#include "components/Appearance.h"
#include "components/WorkQueue.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/WorkRows.h>

namespace ecs {

	std::optional<assets::WorkRoot> workRootOf(const GoalTask& root) {
		if (root.type == GoalType::Build && root.owner == GoalOwner::ConstructionGoalSystem) {
			return assets::WorkRoot::Build;
		}
		if (root.type == GoalType::Craft) {
			return assets::WorkRoot::Craft;
		}
		if (root.type == GoalType::Haul && root.owner == GoalOwner::StorageGoalSystem) {
			return assets::WorkRoot::Storage;
		}
		if (root.type == GoalType::Field) {
			return assets::WorkRoot::Field;
		}
		return std::nullopt;
	}

	bool takesGoods(const GoalTask& root) {
		const std::optional<assets::WorkRoot> kind = workRootOf(root);
		return kind.has_value() && takesGoods(*kind);
	}

	assets::EntryHandle<assets::WorkRow> goalWorkRow(const GoalWorkReading& reading, const GoalWork& work) {
		const GoalTask&	 goal = work.goal;
		const GoalTask&	 root = work.root;
		uint32_t		 item = work.item;
		const uint32_t	 source = goal.marked.has_value() ? goal.destinationDefNameId : work.source;
		assets::WorkTask task{.work = work.work, .root = workRootOf(root)};
		const auto definitionOf = [&](EntityID entity) -> std::optional<uint32_t> {
			const auto* appearance = reading.world.isAlive(entity) ? reading.world.getComponent<Appearance>(entity) : nullptr;
			return appearance != nullptr ? std::optional(reading.definitions.getDefNameId(appearance->defName)) : std::nullopt;
		};
		// A placing's goal brings no goods: its item is the packaged thing itself.
		if (goal.type == GoalType::PlacePackaged) {
			item = definitionOf(goal.destinationEntity).value_or(0U);
		}
		if (task.root == assets::WorkRoot::Craft && reading.world.isAlive(root.destinationEntity)) {
			task.station = definitionOf(root.destinationEntity);
			const auto*		   queue = reading.world.getComponent<WorkQueue>(root.destinationEntity);
			const CraftingJob* job = queue != nullptr ? queue->getNextJob() : nullptr;
			task.recipe = job != nullptr ? reading.recipes.getRecipe(job->recipeDefName) : nullptr;
		}
		if (goal.marked.has_value()) {
			task.cut = goal.marked->kind;
		}
		const assets::AssetDefinition* taken = source != 0 ? reading.definitions.getDefinitionById(source) : nullptr;
		if (taken != nullptr && taken->capabilities.harvestable.has_value()) {
			if (!task.cut.valid()) {
				task.cut = reading.library.findMark(taken->capabilities.harvestable->orderKind);
			}
			if (item == 0) {
				item = reading.definitions.harvestYieldId(source);
			}
		}
		if (item != 0) {
			task.item = item;
			const assets::AssetDefinition* carried = reading.definitions.getDefinitionById(item);
			if (carried != nullptr && carried->category != assets::ItemCategory::None) {
				task.itemCategory = carried->category;
			}
		}
		return assets::workRowOf(reading.library, task);
	}

} // namespace ecs
