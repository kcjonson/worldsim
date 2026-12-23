#pragma once

// CraftingAdapter - Transforms crafting station data into panel content
//
// Provides two views for crafting stations:
// - Status: Current work queue, progress, station info
// - Recipes: Available recipes with clickable slots to queue work
//
// Follows the same adapter pattern as SelectionAdapter.

#include "scenes/game/ui/components/InfoSlot.h"
#include "scenes/game/world/selection/SelectionTypes.h"

#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <queries/QueryEvaluator.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace world_sim {

/// Callback type for queuing a recipe at a station
using QueueRecipeCallback = std::function<void(const std::string& recipeDefName, uint32_t quantity)>;

/// What a crafting station's work can be sourced from, by defNameId.
struct ObtainableMaterials {
	/// What a colonist could bring to the station.
	std::unordered_set<uint32_t> obtainable;
	/// What the station's own store holds: enough for an input that asks no more.
	std::unordered_map<uint32_t, uint32_t> staged;
	/// Items not obtainable though a colonist knows a harvestable that yields them: the tool type
	/// ("Axe") the colonists who know one would have to carry, by item.
	std::unordered_map<uint32_t, std::string> missingTool;
};

/// Collect every material a colonist could bring to `station` now, and for those none could, the tool
/// the colony lacks: its stock (ecs::collectColonyStock, what the station's own goals fetch from), what
/// its members can cut (ecs::collectColonyHarvest), and what they carry and would bring (ecs::cargoToward),
/// less what is claimed for any other destination. Another station's store is never one. Build this ONCE per
/// UI refresh and reuse it for every availability check, rather than re-scanning the world per recipe input.
[[nodiscard]] ObtainableMaterials collectObtainableMaterials(ecs::World& world, ecs::EntityID station);

/// True iff the colony knows `itemDefName` lying somewhere a colonist would haul it into
/// `destinationContainer` from: a loose pile, or a storage container whose level for it is below the destination's rank,
/// one level higher while that is short of its minimum (ecs::destinationRank).
/// Cutting is not asked about. `looseSources` is ecs::collectLooseSources(world) and `stores`
/// ecs::collectPullableStores(world): a caller asking about several items builds both once.
[[nodiscard]] bool isHaulSourceKnown(
	const ecs::World& world, const std::unordered_set<uint32_t>& looseSources, std::span<const queries::KnownStorageContainer> stores,
	ecs::EntityID destinationContainer, const std::string& itemDefName
);

/// True if the station's store holds `count` of itemDefName, or collectObtainableMaterials found a source for it.
/// A queued recipe whose inputs aren't obtainable will never get worked, because colonists only act on materials
/// they've discovered and can cut - this drives the crafting "missing materials" warnings.
[[nodiscard]] bool isMaterialObtainable(const ObtainableMaterials& materials, const std::string& itemDefName, uint32_t count);

/// An item the colony can't source: a recipe's input, or one a storage container's rule names.
struct UnobtainableItem {
	std::string defName;
	/// The tool type the colonists who know a source of it would have to carry; empty when no source is known.
	std::string missingTool;
};

/// The tool type the colonists who know a source of itemDefName would have to carry; empty when a
/// colonist could bring it, or no source is known.
[[nodiscard]] const std::string& missingToolFor(const ObtainableMaterials& materials, const std::string& itemDefName);

/// The recipe's inputs the colony can't source, in the recipe's order (empty = all sourced).
[[nodiscard]] std::vector<UnobtainableItem> unobtainableInputs(const ObtainableMaterials& materials, const assets::RecipeDef& recipe);

/// Why a recipe with these unobtainable inputs waits, as the station's panel and the dialog's queue
/// say it after "Blocked: ": "no materials found nearby" when an input has no known source, "needs a
/// tool" when a tool is all that is missing; empty when nothing is.
[[nodiscard]] std::string blockedReason(const std::vector<UnobtainableItem>& missing);

/// The heading over materials no colonist knows a source of, on the station's panel and a structure's.
inline constexpr const char* kUnknownSourceHeading = "No known source for";

/// The heading over missingToolText lines, on the station's panel and the storage dialog's toast.
inline constexpr const char* kMissingToolHeading = "Needs a tool";

/// An item and the tool type it waits on: "Wood: Axe".
[[nodiscard]] std::string missingToolText(const UnobtainableItem& item);

/// Adapt crafting station status to panel content
/// Shows: station name, current job, progress, pending work count, and a "Blocked" line when the
/// current job's materials have no known source or need a tool no colonist who knows one carries.
PanelContent adaptCraftingStatus(
	ecs::World& world,
	ecs::EntityID entityId,
	const std::string& stationDefName
);

} // namespace world_sim
