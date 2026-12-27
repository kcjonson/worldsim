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
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/CraftMaterials.h>
#include <queries/QueryEvaluator.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace world_sim {

/// Queue `quantity` of a recipe at a station, made of the item `onlyMaterial` and no other; 0 for whichever will do.
using QueueRecipeCallback = std::function<void(const std::string& recipeDefName, uint32_t quantity, uint32_t onlyMaterial)>;

/// Cancel a station's job for a recipe ordered in `onlyMaterial`, 0 for one ordered in any.
using CancelJobCallback = std::function<void(const std::string& recipeDefName, uint32_t onlyMaterial)>;

/// What a crafting station's work can be sourced from, by defNameId.
struct ObtainableMaterials {
	/// What a colonist could bring to the station.
	std::unordered_set<uint32_t> obtainable;
	/// What the station's own store holds: enough for an input that asks no more.
	std::unordered_map<uint32_t, uint32_t> staged;
	/// Items not obtainable though a colonist knows a harvestable that yields them: the tool type
	/// ("Axe") none of the colonists who know one holds or could get, by item.
	std::unordered_map<uint32_t, std::string> missingTool;
	/// The station it is for, and whether there is enough of one material for a recipe there with a choice of them.
	ecs::EntityID station;
	ecs::CraftMaterials choices;
	/// Where toolOwnedText is asked, and what it has answered by tool type: asked only for a tool an input waits on.
	ecs::World* world = nullptr;
	std::unordered_map<std::string, std::string> toolOwned{};
};

/// Collect every material a colonist could bring to `station` now, and for those none could, the tool
/// the colony lacks: its stock (ecs::collectColonyStock, what the station's own goals fetch from, less the
/// piles a colonist knows are gone), what its members can cut (ecs::collectColonyHarvest), and what they carry
/// and would bring (ecs::cargoToward),
/// less what is claimed for any other destination. Another station's store is never one. Build this ONCE per
/// UI refresh and reuse it for every availability check, rather than re-scanning the world per recipe input.
[[nodiscard]] ObtainableMaterials collectObtainableMaterials(ecs::World& world, ecs::EntityID station);

/// True iff the colony knows `itemDefName` lying somewhere a colonist would haul it into
/// `destinationContainer` from: a loose pile, or another storage container it may be pulled out of (ecs::mayPull), one of a
/// lower level, or of any level while the destination is short of its minimum (ecs::destinationRank), or one that is somebody's.
/// Cutting is not asked about. `looseSources` is ecs::collectLooseSources(world, ecs::collectKnownGone(world)) and
/// `stores` ecs::collectPullableStores(world): a caller asking about several items builds both once.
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
	std::string label;
	/// The tool type none of the colonists who know a source of it could have; empty when no source is known.
	std::string missingTool;
	/// The item group ("cloth") an input takes any one item of, when some is known and no one item is enough.
	std::string tooFewOfOne;
	/// toolOwnedText's answer for missingTool: empty unless every tool of the type is somebody's.
	std::string toolOwned{};
};

/// Whose every item of the kind `label` is: "the only Axe is Ana's", "every Axe is Ana's", or "every Axe is somebody's".
/// `owners` is ecs::ownersOfEveryKnown's and not empty.
[[nodiscard]] std::string ownedText(const ecs::World& world, const std::string& label, const std::vector<ecs::EntityID>& owners);

/// ownedText for the tool type `toolType` ("Axe"), over every definition of it, when every one the colony knows of is
/// somebody's; empty when it knows of none or one is shared.
[[nodiscard]] std::string toolOwnedText(ecs::World& world, const assets::AssetRegistry& registry, const std::string& toolType);

/// toolOwnedText, asked once for each tool type of `answered`, which lasts one refresh.
[[nodiscard]] const std::string&
toolOwnedOnce(ecs::World& world, std::unordered_map<std::string, std::string>& answered, const std::string& toolType);

/// The tool type none of the colonists who know a source of itemDefName could have; empty when a
/// colonist could bring it, or no source is known.
[[nodiscard]] const std::string& missingToolFor(const ObtainableMaterials& materials, const std::string& itemDefName);

/// What the player reads for `input` of a recipe ordered in `onlyMaterial`: "Any Cloth", or "Reed Cloth" when it is
/// ordered in that.
[[nodiscard]] std::string inputLabel(const assets::RecipeInput& input, uint32_t onlyMaterial);

/// Why the colony can't source `input` of `recipe` ordered in `onlyMaterial` (0 for any); nullopt when it can. An input
/// with a choice is sourced when there is enough of one item, by the rule the station waits on (ecs::CraftMaterials).
[[nodiscard]] std::optional<UnobtainableItem>
unobtainable(ObtainableMaterials& materials, const assets::RecipeDef& recipe, const assets::RecipeInput& input, uint32_t onlyMaterial);

/// The recipe's inputs the colony can't source, in the recipe's order (empty = all sourced).
[[nodiscard]] std::vector<UnobtainableItem>
unobtainableInputs(ObtainableMaterials& materials, const assets::RecipeDef& recipe, uint32_t onlyMaterial);

/// Why a recipe with these unobtainable inputs waits, as the station's panel and the dialog's queue
/// say it after "Blocked: ": "no materials found nearby" when an input has no known source, "not enough of one
/// cloth" when there is some and too little of each, and when tools are all that is missing, "the only Axe is Ana's"
/// for each that is all somebody's and "needs a tool" for any that isn't, both when both wait; empty when nothing is.
[[nodiscard]] std::string blockedReason(const std::vector<UnobtainableItem>& missing);

/// Why an input that takes any one item of `group` waits with some known: "not enough of one cloth".
[[nodiscard]] std::string tooFewOfOneText(const std::string& group);

/// An order's name: its recipe's, and the material it is limited to ("Shirt in Reed Cloth").
[[nodiscard]] std::string orderLabel(const ecs::CraftingJob& job);

/// The heading over materials no colonist knows a source of, on the station's panel and a structure's.
inline constexpr const char* kUnknownSourceHeading = "No known source for";

/// The heading over missingToolText lines, on the station's panel and the storage dialog's toast.
inline constexpr const char* kMissingToolHeading = "Needs a tool";

/// An item and the tool type it waits on, or whose every such tool is: "Wood: Axe", "Wood: the only Axe is Ana's".
[[nodiscard]] std::string missingToolText(const UnobtainableItem& item);

/// Adapt crafting station status to panel content
/// Shows: station name, current job, progress, pending work count, and a "Blocked" line when the
/// current job's materials have no known source or need a tool no colonist who knows one could have.
PanelContent adaptCraftingStatus(
	ecs::World& world,
	ecs::EntityID entityId,
	const std::string& stationDefName
);

} // namespace world_sim
