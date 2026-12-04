#include "CraftingDialogModel.h"

#include "scenes/game/ui/adapters/CraftingAdapter.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <ecs/components/WorkQueue.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace world_sim {

std::string workTimeText(float seconds) {
	constexpr float kWholeSecondsFrom = 10.0F;
	const float tenths = std::round(seconds * 10.0F) / 10.0F;
	if (tenths >= kWholeSecondsFrom || tenths == std::round(tenths)) {
		const long whole = std::lround(tenths);
		return std::format("{} {}", whole, whole == 1 ? "second" : "seconds");
	}
	return std::format("{:.1f} seconds", tenths);
}

std::string materialLineText(const MaterialRequirement& need) {
	const std::string mark = need.obtainable ? "OK" : need.missingTool.empty() ? "X" : "no " + need.missingTool;
	return std::format("{}x {} [{}]", need.required, need.label, mark);
}

void CraftingDialogModel::setStation(ecs::EntityID stationId, const std::string& stationDefName) {
	currentStationId = stationId;
	currentStationDefName = stationDefName;

	// The station's display name, its def's <label>.
	stationLabel = assets::AssetRegistry::Get().labelOf(stationDefName);

	// Reset selection
	selectedRecipe.clear();
	currentQuantity = 1;
	valid = false;

	// Clear cached data
	recipeList.clear();
	details = {};
	queueItems.clear();

	// Reset change detection
	prevProgress = 0.0F;
	prevQueueSize = 0;
	prevCompletedTotal = 0;
}

void CraftingDialogModel::clear() {
	currentStationId = 0;
	currentStationDefName.clear();
	stationLabel.clear();
	valid = false;
	selectedRecipe.clear();
	currentQuantity = 1;
	recipeList.clear();
	details = {};
	queueItems.clear();
}

CraftingDialogModel::UpdateType CraftingDialogModel::refresh(
	ecs::World& world,
	const assets::RecipeRegistry& registry
) {
	if (currentStationId == 0) {
		valid = false;
		return UpdateType::None;
	}

	bool wasValid = valid;
	valid = true;

	// Work out what the colony can source once; reused by every availability check below
	// instead of re-scanning all inventories + memories per recipe input.
	const ObtainableMaterials materials = collectObtainableMaterials(world);

	// Extract all data
	extractRecipeList(materials, registry);
	extractSelectedDetails(materials, registry);
	extractQueue(world, registry);

	// Auto-select first recipe if none selected
	if (selectedRecipe.empty() && !recipeList.empty()) {
		selectedRecipe = recipeList[0].defName;
		extractSelectedDetails(materials, registry);
		return UpdateType::Full;
	}

	// If we just became valid, it's a full update
	if (!wasValid) {
		return UpdateType::Full;
	}

	// Check for queue changes
	const auto* workQueue = world.getComponent<ecs::WorkQueue>(currentStationId);
	if (workQueue != nullptr) {
		// Count total completed across all jobs
		uint32_t completedTotal = 0;
		for (const auto& job : workQueue->jobs) {
			completedTotal += job.completed;
		}

		// Detect changes
		bool queueChanged = (workQueue->jobs.size() != prevQueueSize) ||
		                    (completedTotal != prevCompletedTotal) ||
		                    (std::abs(workQueue->progress - prevProgress) > 0.01F);

		prevQueueSize = workQueue->jobs.size();
		prevCompletedTotal = completedTotal;
		prevProgress = workQueue->progress;

		if (queueChanged) {
			return UpdateType::Queue;
		}
	}

	return UpdateType::None;
}

void CraftingDialogModel::selectRecipe(const std::string& defName) {
	if (defName != selectedRecipe) {
		selectedRecipe = defName;
		currentQuantity = 1;  // Reset quantity on selection change
	}
}

void CraftingDialogModel::setQuantity(uint32_t qty) {
	currentQuantity = std::max(1U, qty);
}

void CraftingDialogModel::adjustQuantity(int delta) {
	int newQty = static_cast<int>(currentQuantity) + delta;
	currentQuantity = static_cast<uint32_t>(std::max(1, newQty));
}

void CraftingDialogModel::extractRecipeList(const ObtainableMaterials& materials, const assets::RecipeRegistry& registry) {
	recipeList.clear();

	auto recipes = registry.getRecipesForStation(currentStationDefName);
	recipeList.reserve(recipes.size());

	for (const auto* recipe : recipes) {
		RecipeListItem item;
		item.defName = recipe->defName;
		item.label = recipe->label;
		item.canCraft = checkMaterialAvailability(materials, *recipe);
		recipeList.push_back(item);
	}

	// Sort: craftable recipes first, then alphabetically
	std::sort(recipeList.begin(), recipeList.end(), [](const RecipeListItem& a, const RecipeListItem& b) {
		if (a.canCraft != b.canCraft) {
			return a.canCraft;  // true (craftable) comes before false
		}
		return a.label < b.label;
	});
}

void CraftingDialogModel::extractSelectedDetails(const ObtainableMaterials& materials, const assets::RecipeRegistry& registry) {
	details = {};

	if (selectedRecipe.empty()) {
		return;
	}

	const auto* recipe = registry.getRecipe(selectedRecipe);
	if (recipe == nullptr) {
		return;
	}

	details.name = recipe->label;
	details.description = recipe->description;
	details.canCraft = checkMaterialAvailability(materials, *recipe);

	details.workSeconds = assets::jobWorkSeconds(recipe->workAmount);

	// Materials. obtainable means "the colony can source this input" (known loose item, known
	// harvestable it holds the tool for, or existing stock), not a counted stockpile - colonists
	// only act on materials they've discovered and can cut, so an unsourced input is what
	// actually blocks the craft.
	details.materials.reserve(recipe->inputs.size());
	for (const auto& input : recipe->inputs) {
		MaterialRequirement mat;
		mat.defName = input.defName;
		mat.label = assets::AssetRegistry::Get().labelOf(input.defName);
		mat.required = input.count;
		mat.obtainable = isMaterialObtainable(materials, input.defName);
		mat.missingTool = missingToolFor(materials, input.defName);
		details.materials.push_back(mat);
	}

	// Outputs
	details.outputs.reserve(recipe->outputs.size());
	for (const auto& output : recipe->outputs) {
		RecipeOutputItem out;
		out.label = assets::AssetRegistry::Get().labelOf(output.defName);
		out.count = output.count;
		details.outputs.push_back(out);
	}
}

void CraftingDialogModel::extractQueue(const ecs::World& world, const assets::RecipeRegistry& registry) {
	queueItems.clear();

	const auto* workQueue = world.getComponent<ecs::WorkQueue>(currentStationId);
	if (workQueue == nullptr) {
		return;
	}

	bool firstJob = true;
	for (const auto& job : workQueue->jobs) {
		// Skip completed jobs
		if (job.isComplete()) {
			continue;
		}

		QueuedJobItem item;
		item.recipeDefName = job.recipeDefName;

		item.label = registry.labelOf(job.recipeDefName);

		item.quantity = job.quantity;
		item.completed = job.completed;
		item.isInProgress = firstJob;
		item.progress = firstJob ? workQueue->progress : 0.0F;

		queueItems.push_back(item);
		firstJob = false;
	}
}

bool CraftingDialogModel::checkMaterialAvailability(const ObtainableMaterials& materials, const assets::RecipeDef& recipe) const {
	return unobtainableInputs(materials, recipe).empty();
}

} // namespace world_sim
