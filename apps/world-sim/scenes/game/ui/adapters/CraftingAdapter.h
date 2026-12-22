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
#include <ecs/components/Inventory.h>
#include <ecs/systems/GoalSystemHelpers.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace world_sim {

/// Callback type for queuing a recipe at a station
using QueueRecipeCallback = std::function<void(const std::string& recipeDefName, uint32_t quantity)>;

/// What the colony can source, by defNameId.
struct ObtainableMaterials {
	std::unordered_set<uint32_t> obtainable;
	/// Items not obtainable though a colonist knows a harvestable that yields them: the tool type
	/// ("Axe") the colonists who know one would have to carry, by item.
	std::unordered_map<uint32_t, std::string> missingTool;
};

/// What the colony's members know a source of: the loose carryables any of them remembers, and the
/// yields they can cut (ecs::collectColonyHarvest: one member both remembers the harvestable and
/// holds its tool). Storage's known-source check reads it, and crafting's adds stock to it.
[[nodiscard]] ObtainableMaterials collectMemorySources(ecs::World& world);

/// Items held in any inventory (storage or colonist backpack, plus non-packaged hands), by
/// defNameId, restricted to inventories for which `accept(entity, inventory)` is true. Crafting
/// admits the colony's stock; storage admits only strictly-lower-priority KNOWN storage containers
/// (the engine pull's source set).
[[nodiscard]] std::unordered_set<uint32_t> collectInventorySources(
	ecs::World& world, const std::function<bool(ecs::EntityID, const ecs::Inventory&)>& accept
);

/// Collect every material the colony can currently source, collectMemorySources and stock (what its
/// members carry and its storage containers and stations hold; not a wild animal's, nor a human's
/// outside the colony), and for those it can't, the tool it lacks. Build this ONCE per UI refresh (one pass
/// over the inventories and each member's per-capability definitions) and reuse it for every
/// availability check, rather than re-scanning the world per recipe input.
[[nodiscard]] ObtainableMaterials collectObtainableMaterials(ecs::World& world);

/// True iff the colony knows a source the engine pull would actually use to fill `destinationContainer` with
/// `itemDefName`: a loose pile or a yield a colonist can cut in Memory, OR a strictly-lower-priority
/// storage container that holds the item and that the colony has seen. Mirrors the pull's
/// source gate (strict-< getPriorityFor on the item's category + ColonyStorageKnowledge) so the
/// affordance never claims a source the pull wouldn't use, or vice versa. When it is false,
/// missingToolFor(memorySources, itemDefName) says whether a tool is all that is missing. `memorySources` is
/// collectMemorySources(world), and `storageKnowledge` a memo invalidated once per refresh: a caller
/// asking about several items builds both once and passes them to every call.
[[nodiscard]] bool isStorageSourceKnown(
	ecs::World& world, const ObtainableMaterials& memorySources, ecs::ColonyStorageKnowledge& storageKnowledge,
	ecs::EntityID destinationContainer, const std::string& itemDefName
);

/// True if collectObtainableMaterials found a source for itemDefName. A queued recipe whose
/// inputs aren't obtainable will never get worked, because colonists only act on materials they've
/// discovered and can cut - this drives the crafting "missing materials" warnings.
[[nodiscard]] bool isMaterialObtainable(const ObtainableMaterials& materials, const std::string& itemDefName);

/// An item the colony can't source: a recipe's input, or one a storage container's rule names.
struct UnobtainableItem {
	std::string defName;
	/// The tool type the colonists who know a source of it would have to carry; empty when no source is known.
	std::string missingTool;
};

/// The tool type the colonists who know a source of itemDefName would have to carry; empty when it
/// is obtainable or no source is known.
[[nodiscard]] const std::string& missingToolFor(const ObtainableMaterials& materials, const std::string& itemDefName);

/// The recipe's inputs the colony can't source, in the recipe's order (empty = all sourced).
[[nodiscard]] std::vector<UnobtainableItem> unobtainableInputs(const ObtainableMaterials& materials, const assets::RecipeDef& recipe);

/// Why a recipe with these unobtainable inputs waits, as the station's panel and the dialog's queue
/// say it after "Blocked: ": "no materials found nearby" when an input has no known source, "needs a
/// tool" when a tool is all that is missing; empty when nothing is.
[[nodiscard]] std::string blockedReason(const std::vector<UnobtainableItem>& missing);

/// The heading over missingToolText lines, on the station's panel and the storage dialog's toast.
inline constexpr const char* kMissingToolHeading = "Needs a tool nobody is carrying";

/// An item and the tool type it waits on: "Wood: Axe".
[[nodiscard]] std::string missingToolText(const UnobtainableItem& item);

/// Adapt crafting station status to panel content
/// Shows: station name, current job, progress, pending work count, and a "Blocked" line when the
/// current job's materials have no known source or need a tool nobody is carrying.
PanelContent adaptCraftingStatus(
	ecs::World& world,
	ecs::EntityID entityId,
	const std::string& stationDefName
);

} // namespace world_sim
