#pragma once

// StorageConfigDialogModel - the Configuration tab's rows, read from the container's rules and the world every frame, and
// what the player changes in them (docs/design/ui/screens/storage-container.md, Configuration). A change takes effect at
// once; the rows show it after the next refresh().

#include "scenes/game/ui/adapters/CraftingAdapter.h"
#include "scenes/game/ui/adapters/StorageAdapter.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <ecs/components/StorageConfiguration.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace world_sim {

/// What a row is for: an item, or a category as a whole.
struct ConfigurationKey {
	assets::ItemCategory category = assets::ItemCategory::None;
	std::string			 defName; // empty for the category itself

	[[nodiscard]] bool isCategory() const { return defName.empty(); }
	bool			   operator==(const ConfigurationKey&) const = default;
};

/// How much of what is under a row the container takes.
enum class Taken : uint8_t { None, Some, All };

/// Where an item, or any item of a category, can come from, for a container that takes more of it. Each is told by its own
/// minimum: an item short of none reads so though its category is short. Colonists cut for a rule only while its minimum is
/// unmet; past that, and for a rule with no minimum, they haul in what they know of and nothing is wanting.
enum class SourceState : uint8_t {
	Known,		// Some to haul in, or, short of the minimum, to cut
	NoneToHaul, // None to haul in, and nothing is wrong: the minimum is met, or there is none, or no more may be brought
	NeedsTool,	// Short of the minimum, and all anyone knows of has to be cut with a tool they could not have
	Owned,		// Short of the minimum, and every one anyone knows of is somebody's, with none to haul in
	Unknown,	// Short of the minimum, and nobody knows of any it can come from
	NoRoom,		// Short of the minimum, and the container is full
};

struct ItemSource {
	SourceState state = SourceState::NoneToHaul;
	std::string missingTool; // NeedsTool's tool type
	std::string owned;		 // ownedText's clause: Owned's items, or NeedsTool's tools when every one is somebody's

	bool operator==(const ItemSource&) const = default;
};

/// What keeps the colony from bringing more, as the player reads it: "Needs an Axe", "The only Axe is Ana's", "No known
/// source", or "No room for more". Empty when nothing is wrong.
[[nodiscard]] std::string problemText(const ItemSource& source);

struct ConfigurationRow {
	ConfigurationKey	 key;
	std::string			 label;
	Taken				 taken = Taken::None; // never Some for an item
	uint32_t			 current = 0;		  // somebody's own included, and for a category everything under it
	uint32_t			 onTheWay = 0;
	bool				 isShort = false; // of its own minimum: what the panel lists under Calling for
	ItemSource			 source;
	ecs::StoragePriority priority = ecs::StoragePriority::Medium;
	uint32_t			 minimum = 0; // StorageRule::keptMinimum
	uint32_t			 maximum = 0; // 0 for no limit

	bool operator==(const ConfigurationRow&) const = default;
};

class StorageConfigDialogModel {
  public:
	/// Set the storage container to configure
	void setContainer(ecs::EntityID containerId, const std::string& containerDefName);

	/// Forget it (when the dialog closes)
	void clear();

	/// Reads the container again, at `nowMs` on the ui's clock. True when what the rows or the title show has changed.
	/// World is non-const: what is on its way and where things can come from are read through World::view.
	[[nodiscard]] bool refresh(ecs::World& world, const assets::AssetRegistry& registry, double nowMs);

	/// Each category the container can hold, in its own order, and right after each its items by name.
	[[nodiscard]] const std::vector<ConfigurationRow>& rows() const { return shownRows; }
	/// How much of the whole table is taken.
	[[nodiscard]] Taken takenOfAll() const;
	/// Nobody brings shared things to a container somebody owns, so it has no minimums.
	[[nodiscard]] bool isOwned() const { return owned; }

	/// The container's label, with its owner's name when it has one: "Shelf (Bo's)".
	[[nodiscard]] const std::string& containerName() const { return containerLabel; }
	[[nodiscard]] ecs::EntityID		 containerId() const { return currentContainerId; }
	[[nodiscard]] const std::string& containerDefName() const { return currentContainerDefName; }

	void take(ecs::World& world, const ConfigurationKey& key, bool takes);
	void takeEverything(ecs::World& world, bool takes);
	/// The three leave a row that isn't ticked as it is.
	void setPriority(ecs::World& world, const ConfigurationKey& key, ecs::StoragePriority priority);
	void setMinimum(ecs::World& world, const ConfigurationKey& key, uint32_t minimum);
	void setMaximum(ecs::World& world, const ConfigurationKey& key, uint32_t maximum); // 0 for no limit

	/// The items and categories short of their own minimum that the last refresh() found without a
	/// source, or waiting on another tool than before, and that have not yet been toasted. The view drains this to
	/// fire one warning toast per (container, item or category, reason); one that recovers a source, meets its
	/// minimum, or has no room left is erased so a future loss re-toasts once, and setContainer forgets them all.
	/// An item without a source speaks for its category too, and for a category any tool is the same reason.
	[[nodiscard]] const std::vector<UnobtainableItem>& newlyUnobtainableItems() const { return newlyUnobtainable; }

  private:
	struct ListedItem {
		std::string defName;
		std::string label;
	};
	struct ListedCategory {
		assets::ItemCategory	category = assets::ItemCategory::None;
		std::vector<ListedItem> items; // by name
	};
	/// What an item or a category is short of and can come from.
	struct Need {
		bool	   isShort = false;
		ItemSource source;
	};

	/// The categories the container's definition holds and every item that can be stored under them.
	void listItems(const assets::AssetRegistry& registry);
	/// Fills `needs` for each item a rule names and each category with a minimum, and drives the toasts from it.
	void updateNeeds(ecs::World& world, const assets::AssetRegistry& registry);
	[[nodiscard]] std::vector<ConfigurationRow> readRows(const ecs::World& world, const assets::AssetRegistry& registry) const;
	void change(ecs::World& world, const ConfigurationKey& key, const std::function<void(ecs::StorageRule&)>& edit);

	ecs::EntityID currentContainerId = ecs::kInvalidEntity;
	std::string	  currentContainerDefName;
	std::string	  containerLabel;
	bool		  owned = false;

	std::vector<ListedCategory>	  listed;
	uint64_t					  listedGeneration = 0; // the registry's
	std::vector<ConfigurationRow> shownRows;
	adapters::StorageArrivals	  arrivals;

	// By an item's defName or a category's key.
	std::unordered_map<std::string, Need> needs;

	// Toast de-dup. Items and categories that are short and have no source, with the reason each waits (so
	// a toast already fired and shouldn't repeat). `newlyUnobtainable` is the subset that lost its source,
	// or changed reason, on the last refresh; the view drains it. Both reset on container change.
	std::unordered_map<std::string, std::string> toastedReasons;
	std::vector<UnobtainableItem>				 newlyUnobtainable;
};

} // namespace world_sim
