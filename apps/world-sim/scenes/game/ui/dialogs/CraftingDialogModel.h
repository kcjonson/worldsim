#pragma once

// CraftingDialogModel - ViewModel for CraftingDialog
//
// Encapsulates:
// - Recipe list for the station
// - Selected recipe details
// - Current queue state
//
// Supports per-frame refresh with change detection for live queue updates.

#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <cstdint>
#include <string>
#include <vector>

namespace world_sim {

struct ObtainableMaterials;

/// A recipe in the list (left column)
struct RecipeListItem {
	std::string defName;  ///< Recipe defName for selection
	std::string label;    ///< Display name
	bool canCraft;        ///< Has all materials (false = warning indicator)

	bool operator==(const RecipeListItem&) const = default;
};

/// A job in the queue (right column)
struct QueuedJobItem {
	std::string recipeDefName;  ///< For cancel action
	uint32_t onlyMaterial = 0;  ///< The one material it was ordered in, for cancel too; 0 for any
	std::string label;          ///< Display name, with the material it was ordered in ("Shirt in Reed Cloth")
	uint32_t quantity;          ///< Total to craft
	uint32_t completed;         ///< Already done
	bool isInProgress;          ///< True if this is the current job
	float progress = 0.0F;      ///< 0-1 progress on current item
	/// Why the current job waits on a material, in the station panel's words ("needs a tool"); empty
	/// when it can be provisioned, and for every job behind it.
	std::string blockedReason;
};

/// Material requirement with availability (center column)
struct MaterialRequirement {
	std::string name;      ///< The input's thing or group, which tells one line from another
	std::string label;     ///< Display name: "Reed Cloth", or "Any Cloth" for a group no material is chosen of
	uint32_t required;     ///< How many needed
	bool obtainable;       ///< The colony can source it: stock, a known loose item, or a known harvestable it can cut
	std::string missingTool;  ///< The tool type none of the colonists who know a source could have; empty otherwise
	std::string toolOwned;    ///< toolOwnedText for missingTool: empty unless every tool of the type is somebody's
	bool tooFewOfOne = false; ///< Some is known, and no one item of its group is enough

	bool operator==(const MaterialRequirement&) const = default;
};

/// What an order can be limited to: "Any Cloth", or one item that will do.
struct MaterialChoice {
	std::string defName;  ///< The item, empty for any
	std::string label;    ///< Display name

	bool operator==(const MaterialChoice&) const = default;
};

/// A material's line in the dialog: "6x Wood [OK]" when the colony can source it, "6x Wood [no Axe]" when the
/// colonists who know a source have no tool for it and could get none ("6x Wood [the only Axe is Ana's]" when every such
/// tool is somebody's), "4x Any Cloth [too few]" when there is some and
/// not enough of any one, "6x Wood [X]" when no source is known.
[[nodiscard]] std::string materialLineText(const MaterialRequirement& need);

/// Output item from recipe (center column)
struct RecipeOutputItem {
	std::string label;  ///< Display name
	uint32_t count;     ///< Quantity produced
};

/// Full details for selected recipe (center column)
struct SelectedRecipeDetails {
	std::string name;         ///< Recipe label
	std::string description;  ///< Recipe description
	std::vector<MaterialRequirement> materials;
	std::vector<MaterialChoice> choices;  ///< What it can be ordered in; empty when nothing is left to choose
	std::vector<RecipeOutputItem> outputs;
	float workSeconds;        ///< The craft action's duration
	bool canCraft;            ///< Has all materials
};

/// A craft action's duration as the dialog shows it: game time, written as the thought log writes a duration
/// ("2 min", "1 hour 15 min", "3 days"), and never under a minute for work that takes any time. No work is "0 min".
[[nodiscard]] std::string workTimeText(float actionSeconds);

/// ViewModel for CraftingDialog
class CraftingDialogModel {
  public:
	/// Type of update needed after refresh()
	enum class UpdateType {
		None,       ///< No change
		Queue,      ///< Queue values changed (progress, or why the current job waits)
		Full,       ///< Station changed, initial load, or what a recipe can be made from changed
	};

	/// Set the station to display recipes for
	/// @param stationId ECS entity ID of the crafting station
	/// @param stationDefName Asset defName (e.g., "CraftingArea")
	void setStation(ecs::EntityID stationId, const std::string& stationDefName);

	/// Clear selection (when dialog closes)
	void clear();

	/// Refresh model from ECS world
	/// @return Type of update the dialog should perform
	[[nodiscard]] UpdateType refresh(
		ecs::World& world,
		const assets::RecipeRegistry& registry
	);

	/// Select a recipe by defName
	void selectRecipe(const std::string& defName);

	/// Order the selected recipe in one item only; empty for any that will do. The details follow at the next refresh.
	void chooseMaterial(const std::string& defName);

	/// Set quantity to queue
	void setQuantity(uint32_t qty);

	/// Increment/decrement quantity
	void adjustQuantity(int delta);

	// --- Getters ---

	[[nodiscard]] bool isValid() const { return valid; }
	[[nodiscard]] const std::string& stationName() const { return stationLabel; }
	[[nodiscard]] ecs::EntityID stationId() const { return currentStationId; }
	[[nodiscard]] const std::string& stationDefName() const { return currentStationDefName; }

	[[nodiscard]] const std::vector<RecipeListItem>& recipes() const { return recipeList; }
	[[nodiscard]] const std::string& selectedRecipeDefName() const { return selectedRecipe; }
	[[nodiscard]] const SelectedRecipeDetails& selectedDetails() const { return details; }
	/// What selectedDetails() would be for each recipe in the list, no material chosen
	[[nodiscard]] std::vector<SelectedRecipeDetails> everyRecipesDetails(ecs::World& world, const assets::RecipeRegistry& registry) const;
	[[nodiscard]] uint32_t quantity() const { return currentQuantity; }
	[[nodiscard]] const std::string& chosenMaterial() const { return material; }
	/// chosenMaterial's id, 0 for any
	[[nodiscard]] uint32_t onlyMaterial() const;

	[[nodiscard]] const std::vector<QueuedJobItem>& queue() const { return queueItems; }

  private:
	/// Extract recipe list from registry (materials = what the colony can source, built once per refresh)
	void extractRecipeList(ObtainableMaterials& materials, const assets::RecipeRegistry& registry);

	/// The details of a recipe ordered in `onlyMaterial` (0 for any), empty when no recipe has the name (materials = what
	/// the colony can source, built once per refresh)
	[[nodiscard]] static SelectedRecipeDetails detailsOf(
		const std::string& defName, uint32_t onlyMaterial, ObtainableMaterials& materials, const assets::RecipeRegistry& registry
	);

	/// Extract queue from WorkQueue component
	void extractQueue(const ecs::World& world, const assets::RecipeRegistry& registry, ObtainableMaterials& materials);

	// State
	ecs::EntityID currentStationId{0};
	std::string currentStationDefName;
	std::string stationLabel;
	bool valid = false;

	// Recipe selection
	std::string selectedRecipe;
	std::string material;
	uint32_t currentQuantity = 1;

	// Cached data
	std::vector<RecipeListItem> recipeList;
	SelectedRecipeDetails details;
	std::vector<QueuedJobItem> queueItems;

	// Change detection
	float prevProgress = 0.0F;
	size_t prevQueueSize = 0;
	uint32_t prevCompletedTotal = 0;
};

} // namespace world_sim
