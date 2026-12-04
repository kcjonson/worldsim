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

/// Memory-only contribution: known loose carryables + yields of known harvestables, by defNameId,
/// unioned across the colony's members (ecs::colonyMemories; knowledge is per-colonist). What the
/// colony has discovered, whatever tool a cut needs: storage's known-source check reads it.
[[nodiscard]] std::unordered_set<uint32_t> collectMemorySources(ecs::World& world);

/// Items held in any inventory (storage or colonist backpack, plus non-packaged hands), by
/// defNameId, restricted to inventories for which `accept(entity, inventory)` is true. The
/// always-true predicate yields the unconditional stock scan crafting depends on; storage passes a
/// predicate that admits only strictly-lower-priority KNOWN storage containers (the engine pull's source set).
[[nodiscard]] std::unordered_set<uint32_t> collectInventorySources(
	ecs::World& world, const std::function<bool(ecs::EntityID, const ecs::Inventory&)>& accept
);

/// What the colony can source for a craft, by defNameId.
struct ObtainableMaterials {
	/// Items in any inventory (storage or colonist), loose carryables a colonist knows, and the yield
	/// of a harvestable some colonist both knows and holds the tool to cut.
	std::unordered_set<uint32_t> obtainable;
	/// Items none of that offers, though a colonist knows a harvestable that yields them: the tool
	/// type ("Axe") the colonists who know one would have to carry, by item.
	std::unordered_map<uint32_t, std::string> missingTool;
};

/// Collect every material the colony can currently source, and for those it can't, the tool it
/// lacks. A harvestable offers its yield only through a colony member who remembers it and whose
/// own hands, belt, or pack hold the tool its cut needs (inventoryHoldsToolType): the memory and
/// inventory WorkSources reads for the colonist deciding a cut, so one colonist's tree and
/// another's axe are no source. Not asked: whether the yield fits what he can carry, whether he can
/// reach the thing, and whether it is regrowing or claimed, which change from one decision to the
/// next. Loose piles and stock are unioned across the colony. Build this ONCE per UI refresh (one
/// pass over the inventories and each member's per-capability definitions) and reuse it for every
/// availability check, rather than re-scanning the world per recipe input.
[[nodiscard]] ObtainableMaterials collectObtainableMaterials(ecs::World& world);

/// True iff the colony knows a source the engine pull would actually use to fill `destinationContainer` with
/// `itemDefName`: a loose pile or known harvestable yield in Memory, OR a strictly-lower-priority
/// storage container that holds the item and that the colony has seen. Mirrors evaluateHaulOptions'
/// source gate (strict-< getPriorityFor on the item's category + ColonyStorageKnowledge) so the
/// affordance never claims a source the pull wouldn't use, or vice versa. `memorySources` is
/// collectMemorySources(world), and `storageKnowledge` a memo invalidated once per refresh: a caller
/// asking about several items builds both once and passes them to every call.
[[nodiscard]] bool isStorageSourceKnown(
	ecs::World& world, const std::unordered_set<uint32_t>& memorySources, ecs::ColonyStorageKnowledge& storageKnowledge,
	ecs::EntityID destinationContainer, const std::string& itemDefName
);

/// True if collectObtainableMaterials found a source for itemDefName. A queued recipe whose
/// inputs aren't obtainable will never get worked, because colonists only act on materials they've
/// discovered and can cut - this drives the crafting "missing materials" warnings.
[[nodiscard]] bool isMaterialObtainable(const ObtainableMaterials& materials, const std::string& itemDefName);

/// A recipe input the colony can't source.
struct UnobtainableInput {
	std::string defName;
	/// The tool type the colonists who know a source of it would have to carry; empty when no source is known.
	std::string missingTool;
};

/// The tool type the colonists who know a source of itemDefName would have to carry; empty when it
/// is obtainable or no source is known.
[[nodiscard]] const std::string& missingToolFor(const ObtainableMaterials& materials, const std::string& itemDefName);

/// The recipe's inputs the colony can't source, in the recipe's order (empty = all sourced).
[[nodiscard]] std::vector<UnobtainableInput> unobtainableInputs(const ObtainableMaterials& materials, const assets::RecipeDef& recipe);

/// Why a recipe with these unobtainable inputs waits, as the station's panel and the dialog's queue
/// say it after "Blocked: ": "no materials found nearby" when an input has no known source, "needs a
/// tool" when a tool is all that is missing; empty when nothing is.
[[nodiscard]] std::string blockedReason(const std::vector<UnobtainableInput>& missing);

/// Adapt crafting station status to panel content
/// Shows: station name, current job, progress, pending work count, and a "Blocked" line when the
/// current job's materials have no known source or need a tool nobody is carrying.
PanelContent adaptCraftingStatus(
	ecs::World& world,
	ecs::EntityID entityId,
	const std::string& stationDefName
);

} // namespace world_sim
