#include "CraftingDialogModel.h"

#include "scenes/game/ui/adapters/CraftingAdapter.h"
#include "scenes/game/ui/models/ThoughtLogModel.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/TimeSystem.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace world_sim {

std::string workTimeText(float actionSeconds) {
	if (actionSeconds <= 0.0F) {
		return gameDurationText(0.0);
	}
	// Any work at all reads as at least a minute.
	return gameDurationText(std::max(ecs::kSimulationSecondsPerGameMinute, static_cast<double>(actionSeconds)) / ecs::kSimulationSecondsPerGameHour);
}

std::string materialLineText(const MaterialRequirement& need) {
	const std::string tool = need.toolOwned.empty() ? "no " + need.missingTool : need.toolOwned;
	const std::string mark = need.obtainable ? "OK" : need.tooFewOfOne ? "too few" : need.missingTool.empty() ? "X" : tool;
	return std::format("{}x {} [{}]", need.required, need.label, mark);
}

void CraftingDialogModel::setStation(ecs::EntityID stationId, const std::string& stationDefName) {
	currentStationId = stationId;
	currentStationDefName = stationDefName;

	// The station's display name, its def's <label>.
	stationLabel = assets::AssetRegistry::Get().labelOf(stationDefName);

	// Reset selection
	selectedRecipe.clear();
	material.clear();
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
	material.clear();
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
	ObtainableMaterials materials = collectObtainableMaterials(world, currentStationId);

	const std::vector<RecipeListItem> previousList = std::move(recipeList);
	const SelectedRecipeDetails previousDetails = std::move(details);
	const std::string previousBlocked = queueItems.empty() ? std::string{} : queueItems.front().blockedReason;

	// Extract all data
	extractRecipeList(materials, registry);
	details = detailsOf(selectedRecipe, onlyMaterial(), materials, registry);
	extractQueue(world, registry, materials);

	// Auto-select first recipe if none selected
	if (selectedRecipe.empty() && !recipeList.empty()) {
		selectedRecipe = recipeList[0].defName;
		details = detailsOf(selectedRecipe, onlyMaterial(), materials, registry);
		return UpdateType::Full;
	}

	// If we just became valid, it's a full update
	if (!wasValid) {
		return UpdateType::Full;
	}

	// What the colony can source moves while the dialog is open (a tool picked up, a tree seen, a
	// pile hauled away), and the list's dimming and the selected recipe's lines follow it.
	const bool availabilityChanged = recipeList != previousList || details.canCraft != previousDetails.canCraft ||
	                                 details.materials != previousDetails.materials;

	// Check for queue changes
	bool queueChanged = (queueItems.empty() ? std::string{} : queueItems.front().blockedReason) != previousBlocked;
	const auto* workQueue = world.getComponent<ecs::WorkQueue>(currentStationId);
	if (workQueue != nullptr) {
		const float currentProgress = queueItems.empty() ? 0.0F : queueItems.front().progress;
		// Count total completed across all jobs
		uint32_t completedTotal = 0;
		for (const auto& job : workQueue->jobs) {
			completedTotal += job.completed;
		}

		// Detect changes
		queueChanged = queueChanged || (workQueue->jobs.size() != prevQueueSize) ||
		               (completedTotal != prevCompletedTotal) ||
		               (std::abs(currentProgress - prevProgress) > 0.01F);

		prevQueueSize = workQueue->jobs.size();
		prevCompletedTotal = completedTotal;
		prevProgress = currentProgress;
	}

	if (availabilityChanged) {
		return UpdateType::Full;
	}
	return queueChanged ? UpdateType::Queue : UpdateType::None;
}

void CraftingDialogModel::selectRecipe(const std::string& defName) {
	if (defName != selectedRecipe) {
		selectedRecipe = defName;
		material.clear();
		currentQuantity = 1;  // Reset quantity on selection change
	}
}

void CraftingDialogModel::chooseMaterial(const std::string& defName) {
	material = defName;
}

uint32_t CraftingDialogModel::onlyMaterial() const {
	return material.empty() ? 0U : assets::AssetRegistry::Get().getDefNameId(material);
}

void CraftingDialogModel::setQuantity(uint32_t qty) {
	currentQuantity = std::max(1U, qty);
}

void CraftingDialogModel::adjustQuantity(int delta) {
	int newQty = static_cast<int>(currentQuantity) + delta;
	currentQuantity = static_cast<uint32_t>(std::max(1, newQty));
}

void CraftingDialogModel::extractRecipeList(ObtainableMaterials& materials, const assets::RecipeRegistry& registry) {
	recipeList.clear();

	auto recipes = registry.getRecipesForStation(currentStationDefName);
	recipeList.reserve(recipes.size());

	for (const auto* recipe : recipes) {
		RecipeListItem item;
		item.defName = recipe->defName;
		item.label = recipe->label;
		item.canCraft = unobtainableInputs(materials, *recipe, 0).empty();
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

std::vector<SelectedRecipeDetails> CraftingDialogModel::everyRecipesDetails(ecs::World& world, const assets::RecipeRegistry& registry) const {
	ObtainableMaterials materials = collectObtainableMaterials(world, currentStationId);
	std::vector<SelectedRecipeDetails> every;
	every.reserve(recipeList.size());
	for (const RecipeListItem& recipe : recipeList) {
		every.push_back(detailsOf(recipe.defName, 0, materials, registry));
	}
	return every;
}

SelectedRecipeDetails CraftingDialogModel::detailsOf(
	const std::string& defName, uint32_t onlyMaterial, ObtainableMaterials& materials, const assets::RecipeRegistry& registry
) {
	SelectedRecipeDetails details{};
	const auto* recipe = registry.getRecipe(defName);
	if (recipe == nullptr) {
		return details;
	}

	details.name = recipe->label;
	details.description = recipe->description;
	details.canCraft = unobtainableInputs(materials, *recipe, onlyMaterial).empty();

	details.workSeconds = assets::jobWorkSeconds(recipe->workAmount);

	// Materials. obtainable means "the colony can source this input" (known loose or stored goods, a
	// known harvestable it could have the tool for, or all of it already here), not a counted stockpile - colonists
	// only act on materials they've discovered and can cut, so an unsourced input is what
	// actually blocks the craft.
	details.materials.reserve(recipe->inputs.size());
	for (const auto& input : recipe->inputs) {
		MaterialRequirement mat;
		mat.name = input.group.empty() ? input.defName : input.group;
		mat.label = inputLabel(input, onlyMaterial);
		mat.required = input.count;
		const auto missing = unobtainable(materials, *recipe, input, onlyMaterial);
		mat.obtainable = !missing.has_value();
		mat.missingTool = missing.has_value() ? missing->missingTool : std::string{};
		mat.toolOwned = missing.has_value() ? missing->toolOwned : std::string{};
		mat.tooFewOfOne = missing.has_value() && !missing->tooFewOfOne.empty();
		details.materials.push_back(mat);
	}

	if (const assets::RecipeInput* choice = recipe->choice()) {
		details.choices.push_back({.defName = {}, .label = assets::RecipeRegistry::labelOf(*choice)});
		for (const uint32_t item : choice->items) {
			const std::string& name = assets::AssetRegistry::Get().getDefName(item);
			details.choices.push_back({.defName = name, .label = assets::AssetRegistry::Get().labelOf(name)});
		}
		std::ranges::sort(details.choices.begin() + 1, details.choices.end(), {}, &MaterialChoice::label);
	}

	// Outputs
	details.outputs.reserve(recipe->outputs.size());
	for (const auto& output : recipe->outputs) {
		RecipeOutputItem out;
		out.label = assets::AssetRegistry::Get().labelOf(output.defName);
		out.count = output.count;
		details.outputs.push_back(out);
	}
	return details;
}

void CraftingDialogModel::extractQueue(
	const ecs::World& world, const assets::RecipeRegistry& registry, ObtainableMaterials& materials
) {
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
		item.onlyMaterial = job.onlyMaterial;

		item.label = orderLabel(job);

		item.quantity = job.quantity;
		item.completed = job.completed;
		item.isInProgress = firstJob;
		// Only the job at the head has work done, and only it is provisioned, so only it can wait on a material.
		if (const auto* recipe = firstJob ? registry.getRecipe(job.recipeDefName) : nullptr) {
			item.progress = job.progress(recipe->workAmount);
			item.blockedReason = blockedReason(unobtainableInputs(materials, *recipe, job.onlyMaterial));
		}

		queueItems.push_back(item);
		firstJob = false;
	}
}

} // namespace world_sim
