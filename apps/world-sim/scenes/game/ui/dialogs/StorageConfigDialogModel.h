#pragma once

// StorageConfigDialogModel - ViewModel for StorageConfigDialog
//
// Encapsulates:
// - Available items list (grouped by category)
// - Selected item for rule editing
// - Current rules for the storage container
// - Inventory counts (current stock in container)
//
// Supports per-frame refresh with change detection for live updates.

#include "scenes/game/ui/adapters/CraftingAdapter.h"
#include "scenes/game/ui/adapters/ItemLabel.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <ecs/components/StorageConfiguration.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace world_sim {

/// An item category in the left column tree
struct ItemCategoryGroup {
	assets::ItemCategory category;
	std::string					 label;		 // Display name (e.g., "Raw Materials")
	bool						 expanded{true};
	std::vector<size_t>			 itemIndices; // Indices into availableItems
};

/// An available item in the left column
struct AvailableItem {
	std::string					 defName;	// Asset defName
	std::string					 label;		// Display name
	assets::ItemCategory category;
	uint32_t					 currentCount;	  // Units in this container, somebody's included, which its minimum and maximum count
	uint32_t					 requestedCount;  // The most its governing rule lets in (0 = unlimited)
	bool						 hasRules;		  // True if any rules exist for this item
};

/// Somebody's things in the container, listed under their definition, whose count they are part of.
struct OwnedItem {
	std::string defName;
	ItemName	name; // "Primitive Axe", "(Ana's)"
	uint32_t	count = 0;

	bool operator==(const OwnedItem&) const = default;
};

/// Where a rule's item, or any item of a category with a minimum, can come from, for a container that takes more of it.
/// Each is told by its own minimum: an item short of none reads so though its category is short. Colonists cut for a rule
/// only while its minimum is unmet; past that, and for a rule with no minimum, they haul in what they know of and nothing
/// is wanting.
enum class SourceState : uint8_t {
	Known,		// Some to haul in, or, short of the minimum, to cut
	NoneToHaul, // None to haul in, and nobody will cut any: the rule has no minimum, or it is met
	NeedsTool,	// Short of the minimum, and all anyone knows of has to be cut with a tool they could not have
	Owned,		// Short of the minimum, and every one anyone knows of is somebody's, with none to haul in
	Unknown,	// Short of the minimum, and nobody knows of any it can come from
	NoRoom,		// The container takes no more: it is full, holds the rule's maximum, or is packaged
};

struct ItemSource {
	SourceState state = SourceState::Known;
	std::string missingTool; // NeedsTool's tool type
	std::string owned;		 // ownedText's clause: Owned's items, or NeedsTool's tools when every one is somebody's

	bool operator==(const ItemSource&) const = default;
};

/// A storage rule for display in the right column
struct DisplayRule {
	size_t						   ruleIndex;  // Index in StorageConfiguration::rules
	std::string					   defName;	   // Item defName or "*"
	std::string					   label;	   // Display label
	ecs::StoragePriority		   priority;
	uint32_t					   minAmount;  // StorageRule::keptMinimum
	uint32_t					   maxAmount;  // 0 = unlimited
	bool						   isWildcard; // defName == "*"
	assets::ItemCategory category;
	ItemSource source;
	bool	   hasSourceLine = false; // Not for a category with no minimum, nor in a container somebody owns

	bool operator==(const DisplayRule&) const = default;
};

/// A rule's source line: "Source known [OK]", "None to haul yet", "Needs a tool [no Axe]", "The only Axe is Ana's" for an owned
/// item or tool,
/// "No known source [X]", or "No room for more".
[[nodiscard]] std::string sourceLineText(const ItemSource& source);

/// ViewModel for StorageConfigDialog
class StorageConfigDialogModel {
  public:
	/// Type of update needed after refresh()
	enum class UpdateType {
		None,		// No change
		Inventory,	// Item counts changed
		Rules,		// Rules changed
		Selection,	// Selected item changed
		Full,		// Container changed or initial load
	};

	/// Set the storage container to configure
	/// @param containerId ECS entity ID of the storage container
	/// @param containerDefName Asset defName (e.g., "Shelf")
	void setContainer(ecs::EntityID containerId, const std::string& containerDefName);

	/// Clear selection (when dialog closes)
	void clear();

	/// Refresh model from ECS world
	/// @return Type of update the dialog should perform
	/// World is non-const: the known-source check resolves storage sources via World::view, which
	/// has no const overload.
	[[nodiscard]] UpdateType refresh(ecs::World& world,
									 const assets::AssetRegistry& registry);

	/// Select an item by defName (for rule editing)
	void selectItem(const std::string& defName);

	/// Deselect current item
	void clearSelection();

	// --- Rule editing (center column) ---

	/// Set priority for new rule
	void setPriority(ecs::StoragePriority priority) { pendingPriority = priority; }

	/// Set min amount for new rule
	void setMinAmount(uint32_t amount) { pendingMinAmount = amount; }

	/// Set max amount for new rule
	void setMaxAmount(uint32_t amount) { pendingMaxAmount = amount; }

	/// Set unlimited flag for new rule
	void setUnlimited(bool unlimited) { pendingUnlimited = unlimited; }

	/// Set the currently selected item's rule from the pending settings, in place of any it has
	/// @return true if the rule was set
	bool addRule(ecs::World& world);

	/// Set the currently selected category's wildcard rule, in place of any it has
	/// @return true if the rule was set
	bool addCategoryWildcard(ecs::World& world);

	/// Remove a rule by index
	void removeRule(ecs::World& world, size_t ruleIndex);

	// --- Bulk actions ---

	/// Set every accepted category's wildcard rule (Select All)
	void addAllCategories(ecs::World& world);

	/// Remove all rules (Select None)
	void removeAllRules(ecs::World& world);

	// --- Getters ---

	[[nodiscard]] bool isValid() const { return valid; }
	/// The container's label, with its owner's name when it has one: "Shelf (Bo's)".
	[[nodiscard]] const std::string& containerName() const { return containerLabel; }
	[[nodiscard]] ecs::EntityID containerId() const { return currentContainerId; }
	[[nodiscard]] const std::string& containerDefName() const { return currentContainerDefName; }

	[[nodiscard]] const std::vector<ItemCategoryGroup>& categoryGroups() const { return groups; }
	[[nodiscard]] const std::vector<AvailableItem>& availableItems() const { return items; }

	/// What in the container is somebody's, one entry a name, by definition and then name.
	[[nodiscard]] const std::vector<OwnedItem>& ownedItems() const { return owned; }

	[[nodiscard]] const std::string& selectedItemDefName() const { return selectedItem; }
	[[nodiscard]] const AvailableItem* selectedItemData() const;

	[[nodiscard]] const std::vector<DisplayRule>& rulesForSelectedItem() const {
		return selectedItemRules;
	}

	/// The items and categories short of their own minimum that the last refresh() found without a
	/// source, or waiting on another tool than before, and that have not yet been toasted. The view drains this to
	/// fire one warning toast per (container, item or category, reason); one that recovers a source, meets its
	/// minimum, or has no room left is erased so a future loss re-toasts once, and setContainer forgets them all.
	/// An item without a source speaks for its category too, and for a category any tool is the same reason.
	[[nodiscard]] const std::vector<UnobtainableItem>& newlyUnobtainableItems() const {
		return newlyUnobtainable;
	}

	// Pending rule settings (for center column form)
	[[nodiscard]] ecs::StoragePriority pendingRulePriority() const { return pendingPriority; }
	[[nodiscard]] uint32_t pendingRuleMinAmount() const { return pendingMinAmount; }
	[[nodiscard]] uint32_t pendingRuleMaxAmount() const { return pendingMaxAmount; }
	[[nodiscard]] bool pendingRuleUnlimited() const { return pendingUnlimited; }

	// Get accepted categories for this container (from asset definition)
	[[nodiscard]] const std::vector<assets::ItemCategory>& acceptedCategories() const {
		return containerCategories;
	}

  private:
	/// Build available items list from registry
	void extractAvailableItems(const assets::AssetRegistry& registry);

	/// Update inventory counts from container
	void updateInventoryCounts(const ecs::World& world);

	/// Name the container, with its owner
	void updateContainerName(const ecs::World& world);

	/// Gather what in the container is somebody's
	void updateOwnedItems(const ecs::World& world, const assets::AssetRegistry& registry);

	/// Compute the ItemSource of each item a rule names and each category with a minimum; drive the toast de-dup from it.
	void updateKnownSources(ecs::World& world);

	/// Update rules for selected item
	void updateSelectedItemRules(const ecs::World& world);

	// State
	ecs::EntityID currentContainerId{0};
	std::string	  currentContainerDefName;
	std::string	  containerLabel;
	bool		  valid = false;

	// Container capabilities
	std::vector<assets::ItemCategory> containerCategories;

	// Available items (left column)
	std::vector<ItemCategoryGroup> groups;
	std::vector<AvailableItem>	   items;
	std::vector<OwnedItem>		   owned;

	// Selection
	std::string				 selectedItem;
	std::vector<DisplayRule> selectedItemRules;

	// Toast de-dup. Items and categories that are short and have no source, with the reason each waits (so
	// a toast already fired and shouldn't repeat). `newlyUnobtainable` is the subset that lost its source,
	// or changed reason, on the last refresh; the view drains it. Both reset on container change.
	std::unordered_map<std::string, std::string> toastedReasons;
	std::vector<UnobtainableItem>				 newlyUnobtainable;

	// Per-refresh cache of source by an item's defName or a category's key, so the right-column DisplayRule
	// build reuses the world scan refresh() already paid for.
	std::unordered_map<std::string, ItemSource> sourceByKey;

	// Pending rule settings (center column form state)
	ecs::StoragePriority pendingPriority = ecs::StoragePriority::Medium;
	uint32_t			 pendingMinAmount = 0;
	uint32_t			 pendingMaxAmount = 0;
	bool				 pendingUnlimited = true;

	// Change detection
	size_t	 prevRuleCount = 0;
	std::vector<uint32_t>  prevCounts; // each available item's
	std::vector<OwnedItem> prevOwned;
};

} // namespace world_sim
