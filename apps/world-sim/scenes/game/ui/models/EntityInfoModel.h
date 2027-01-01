#pragma once

// EntityInfoModel - ViewModel for EntityInfoView
//
// Encapsulates:
// - Selection identity tracking (change detection)
// - Content generation via adapters
//
// The panel calls refresh() each frame, which returns what type of update
// is needed (if any). This enables the three-tier update optimization:
// - Visibility: show/hide panel
// - Structure: full relayout (different entity selected)
// - Values: update the rows in place (same entity), adding and removing those that came and went

#include "scenes/game/ui/adapters/StorageAdapter.h"
#include "scenes/game/ui/components/InfoSlot.h"
#include "scenes/game/world/construction/FieldClearing.h"
#include "scenes/game/world/construction/FieldGeometryCache.h"
#include "scenes/game/world/orders/MarkOrder.h"
#include "scenes/game/world/selection/SelectionTypes.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <construction/ConstructionWorld.h>
#include <ecs/World.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <fields/FieldStore.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace worldview {
	class DrawnMovers;
}

namespace world_sim {

/// Cached selection identity for detecting structural vs value-only updates
struct CachedSelection {
	enum class Type {
		None,
		Colonist,
		Animal,
		WorldEntity,
		CraftingStation,
		Furniture,
		ResourcePile,
		GroundThing,
		Item,
		WallSegment,
		Opening,
		Foundation,
		FloorRemoval,
		Field,
		Room
	};

	Type			  type = Type::None;
	ecs::EntityID	  colonistId{0};	 // For Colonist selection
	ecs::EntityID	  stationId{0};		 // For CraftingStation selection
	ecs::EntityID	  furnitureId{0};	 // For Furniture selection
	ecs::EntityID	  pileId{0};		 // For ResourcePile selection
	ecs::EntityID	  groundThingId{0}; // For GroundThing selection
	ecs::EntityID	  itemId{0};		 // For Item selection
	ecs::EntityID	  animalId{0};		 // For Animal selection
	std::string		  worldEntityDef;	 // For WorldEntity selection
	std::string		  stationDefName;	 // For CraftingStation selection
	std::string		  furnitureDefName;	 // For Furniture selection
	world::WorldPoint worldEntityPoint; // For WorldEntity selection
	bool			  furniturePackaged{false}; // For Furniture selection
	construction::FoundationId foundationId{0};	 // For Foundation selection
	construction::SegmentId	   wallSegmentId{0}; // For WallSegment selection
	construction::OpeningId	   openingId{0};	 // For Opening selection
	construction::RemovalId	   removalId{0};	 // For FloorRemoval selection
	fields::FieldId			   fieldId{0};		 // For Field selection
	std::uint64_t					   roomId{0};		 // For Room selection

	/// Check if this cache matches the given selection
	[[nodiscard]] bool matches(const Selection& selection) const;

	/// Update cache to match the given selection
	void update(const Selection& selection);
};

/// ViewModel for EntityInfoView
class EntityInfoModel {
  public:
	/// Type of update needed after refresh()
	enum class UpdateType {
		None,		 // No change, panel can skip update
		Values,		 // Same entity: its rows are updated in place, and may come and go
		Structure,	 // Different entity or tab change, full relayout needed
		Show,		 // Panel was hidden, now needs to show
		Hide,		 // Panel was visible, now needs to hide
	};

	/// Callback to query remaining resource count for a world entity
	/// Returns std::nullopt if entity has no resource pool
	using ResourceQueryCallback = std::function<std::optional<uint32_t>(const std::string& defName, world::WorldPoint point)>;

	/// Callback to open crafting dialog for a station
	using OpenCraftingDialogCallback = std::function<void(ecs::EntityID, const std::string&)>;

	/// Callback to open storage config dialog for a container
	using OpenStorageConfigCallback = std::function<void(ecs::EntityID, const std::string&)>;

	/// Callback to open it on what the container holds, at an item
	using OpenStorageContentsCallback =
		std::function<void(ecs::EntityID container, const std::string& containerDefName, const std::string& itemDefName)>;

	/// Callbacks needed for content generation. Colonist actions (Draft, Go to,
	/// details) live on the view; the model only wires entity-action buttons.
	struct Callbacks {
		OpenCraftingDialogCallback onOpenCraftingDialog; // Open crafting dialog for station
		std::function<void()> onPlace;			// Place packaged furniture
		std::function<void()> onCancelInstall;	// Take back the spot packaged furniture was to be installed at
		std::function<void()> onMoveFurniture;	// Move (re-package + relocate) a placed item, a station included
		OpenStorageConfigCallback onOpenStorageConfig;	// Open storage config dialog for containers
		OpenStorageContentsCallback onOpenStorageContents; // Open it on its contents, at an item
		ResourceQueryCallback queryResources;	// Query remaining resource count for harvestable entities
		std::function<void()>	   onDemolishFoundation;  // Demolish just the (clear) foundation
		std::function<void()>	   onDemolishBuilding;	  // Demolish the whole building (walls + openings + foundation)
		std::function<void()>	   onModifyFoundation;	  // Activate Modify on the selected foundation
		std::function<void()> onDemolishWallSegment; // Demolish the selected wall segment
		std::function<void()>	   onDemolishOpening;	  // Demolish the selected opening
		std::function<void(construction::OpeningId, construction::DoorSetting)> onDoorSetting; // Set what a door does
		std::function<void()>	   onCancelRemoval;	  // Cancel the selected floor removal
		std::function<void()>	   onTakeApart;		  // Order the selected placed item taken apart, or remove it
		std::function<void()>	   onCancelTakeApart; // Take that order back
		std::function<void(fields::FieldId field, std::uint32_t crop)>			onCropChosen; // Grow that plant in a field, or nothing (0)
		std::function<void(fields::FieldId)> onTurnFieldRows; // Put the handle that turns its rows on a field, or take it off
		std::function<void(fields::FieldId field, const std::string& name)> onRenameField; // Ask for another name than the one it has
		std::function<void(fields::FieldId)> onRemoveField; // Remove a field, once its button is pressed again
		MarkOrderCallbacks		   markOrders;		  // A world thing's order button and its press
		std::function<void(ecs::EntityID item, ecs::EntityID colonist)> onOwnerChosen; // Give an item to a colonist, or share it
		std::function<void(ecs::EntityID item, ecs::EntityID colonist)> onWearerChosen; // Tell a colonist to wear a garment, or nobody
		std::function<void(ecs::EntityID bed)> onCommunalChosen; // Set a bed communal
		std::function<void(const Selection&)> onSelected; // Select something else: the container an item was opened from
	};

	/// Refresh model with current selection state
	/// @param selection A live one (liveSelection): NoSelection once its thing is gone
	/// @param nowMs The ui clock's time, which paces what is not worked out every frame
	/// @param constructionWorld Topology store for FoundationSelection (nullable)
	/// @param roomDetection Room records for RoomSelection (nullable)
	/// @param fieldStore The fields, for FieldSelection (nullable)
	/// @param fieldRowTurn The rows being turned by their handle, shown before they are set
	/// @return Type of update the panel should perform
	[[nodiscard]] UpdateType refresh(
		const Selection&							   selection,
		ecs::World&									   world,
		const worldview::DrawnMovers&				   movers,
		const assets::AssetRegistry&		   assetRegistry,
		const assets::RecipeRegistry&		   recipeRegistry,
		const Callbacks&							   callbacks,
		double										   nowMs,
		const construction::ConstructionWorld* constructionWorld = nullptr,
		const ecs::RoomDetectionSystem*				   roomDetection = nullptr,
		const fields::FieldStore*					   fieldStore = nullptr,
		const std::optional<FieldRowTurn>& fieldRowTurn = std::nullopt
	);

	/// Get the current panel content (valid after refresh())
	[[nodiscard]] const PanelContent& content() const { return contentData; }

	/// Check if panel should be visible
	[[nodiscard]] bool isVisible() const { return visible; }

  private:
	/// Generate content for crafting station (status + "Open Crafting Menu", "Move" and "Deconstruct" buttons, or how the order to
	/// take it apart stands)
	[[nodiscard]] PanelContent getCraftingStationContent(
		ecs::World& world,
		ecs::EntityID entityId,
		const std::string& stationDefName,
		const Callbacks& callbacks
	) const;

	// State
	CachedSelection cachedSelection;
	bool isColonistFlag = false;
	bool visible = false;
	// The selected field's Remove field has been pressed once.
	bool fieldRemovalAsked = false;
	KeptLook fieldLook; // over a field the clearing hasn't polled yet

	// Cached content (generated by refresh())
	PanelContent contentData;

	adapters::StorageSummaryModel storageSummary;

	/// Whether the selected wall has no ground to build from, asked of the mesh only when one of what it
	/// depends on moves (the wall, the walls round it, the mesh, its Build goal), not every frame.
	[[nodiscard]] bool wallHasNoGround(ecs::World& world, const construction::ConstructionWorld& constructionWorld, ecs::EntityID wallEntity);
	struct WallGroundKey {
		ecs::EntityID wallEntity = ecs::kInvalidEntity;
		std::uint64_t constructionVersion = 0;
		std::uint64_t navigationGeneration = 0;
		std::uint64_t navigationConnectivity = 0; // moves when a placed obstacle or collider comes or goes
		std::uint64_t goalId = 0;
		int			  goalStatus = -1;
		bool		  operator==(const WallGroundKey&) const = default;
	};
	WallGroundKey wallGroundKey;
	bool		  wallNoGround = false;
};

} // namespace world_sim
