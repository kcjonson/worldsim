#pragma once

// SelectionAdapter - Converts selection data into InfoSlots for display
//
// Adapters transform domain-specific data (colonist components, world entities)
// into generic slot descriptions that EntityInfoView can render.
// This decouples the panel from specific data sources.

#include "scenes/game/ui/adapters/FieldCropRows.h"
#include "scenes/game/ui/adapters/OwnerChoice.h"
#include "scenes/game/ui/adapters/WornByChoice.h"
#include "scenes/game/ui/components/InfoSlot.h"
#include "scenes/game/world/orders/MarkOrder.h"
#include "scenes/game/world/selection/SelectionTypes.h"

#include <assets/AssetRegistry.h>
#include <construction/ConstructionWorld.h>
#include <ecs/World.h>
#include <ecs/systems/RegionClearing.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <fields/FieldStore.h>

#include <functional>
#include <optional>
#include <span>

namespace world_sim::adapters {
	class StorageSummaryModel;
}

namespace world_sim {

/// Callback to query remaining resource count for a world entity
using ResourceQueryCallback = std::function<std::optional<uint32_t>(const std::string& defName, world::WorldPoint point)>;

/// Convert colonist data into tabbed panel content (ColonistPanelData):
/// header (name/mood/current task), needs bars, gear (hands/belt/backpack/carry),
/// and the controlled flag for the Draft/Release button.
/// @note Non-const world: task progress goes through adapters::getColonistActivity.
[[nodiscard]] PanelContent adaptColonistStatus(ecs::World& world, ecs::EntityID entityId);

/// What a world entity's panel shows besides the entity: what is left on it, and its order button.
struct WorldEntityPanelArgs {
	/// What is left on it (null: not shown).
	ResourceQueryCallback queryResources;
	/// Its order button (Chop, or Cancel chop while the player's mark is on it); none for no button.
	std::optional<MarkButton> markButton;
	/// The button's press.
	std::function<void()> onMarkButton;
};

/// Convert world entity data into panel content
[[nodiscard]] PanelContent adaptWorldEntity(const assets::AssetRegistry& registry, const WorldEntitySelection& selection, const WorldEntityPanelArgs& args);

/// The two presses of a placed item's Deconstruct: the order, and its Cancel.
struct TakeApartActions {
	std::function<void()> onTakeApart;
	std::function<void()> onCancel;
};

/// Adds a placed item's Deconstruct button, or Remove for one made of nothing; none for one no recipe makes or that is being
/// carried. Once ordered, in its place: how the order stands, its work, what it returns, and Cancel until the work begins.
void pushTakeApart(PanelContent& content, const ecs::World& world, ecs::EntityID item, const TakeApartActions& actions);

/// Convert furniture entity data into panel content
/// Shows [Place] button for packaged furniture, [Move] button for placed furniture
/// Shows [Cancel] button for packaged furniture waiting to be installed at a chosen spot
/// Shows [Configure] button for storage containers
/// A placed storage container shows how full it is, what is in it, and what it is short of (StorageSlot); its title has its
/// owner's name.
/// A bed or a storage container, in its crate or out of it, has an Owner choice: Shared, one of the colony's colonists, or,
/// for a bed, Communal.
/// @param storageSummary Asked at `nowMs` for a placed storage container's summary
/// @param onPlace Callback for placing packaged furniture
/// @param onMoveFurniture Callback for moving (re-packaging + relocating) placed furniture
/// @param onConfigure Callback for opening storage configuration dialog
/// @param onCancelInstall Callback for taking back the spot packaged furniture was to be installed at (nullable: no button)
/// @param onOpenItem Callback for a press on an item a storage container holds, with its defName
/// @param takeApart Its Deconstruct (pushTakeApart); ordered, the other buttons are gone
[[nodiscard]] PanelContent adaptFurniture(
	ecs::World& world,
	const assets::AssetRegistry& registry,
	adapters::StorageSummaryModel& storageSummary,
	double nowMs,
	const FurnitureSelection& selection,
	const std::function<void()>& onPlace = {},
	const std::function<void()>& onMoveFurniture = {},
	const std::function<void()>& onConfigure = {},
	const OwnerChosenCallback& onOwnerChosen = {},
	const CommunalChosenCallback& onCommunalChosen = {},
	const std::function<void()>& onCancelInstall = {},
	const StorageSlot::OpenItemCallback& onOpenItem = {},
	const TakeApartActions& takeApart = {}
);

/// Convert a loose ground pile into panel content: the item's label with what it is made of, its live quantity,
/// and total mass when the item has itemProperties. Read live from the entity's
/// ResourceStack so the panel tracks a colonist hauling from it. A garment or a tool that
/// is its own thing has an Owner choice too: Shared, or one of the colony's colonists. A garment has a Worn by choice too.
[[nodiscard]] PanelContent adaptResourcePile(
	const ecs::World& world,
	const assets::AssetRegistry& registry,
	const ResourcePileSelection& selection,
	const OwnerChosenCallback& onOwnerChosen = {},
	const WearerChosenCallback& onWearerChosen = {}
);

/// Convert one garment or tool into the panel it has as a pile on the ground, wherever it is.
[[nodiscard]] PanelContent adaptItem(
	const ecs::World& world,
	const assets::AssetRegistry& registry,
	const ItemSelection& selection,
	const OwnerChosenCallback& onOwnerChosen = {},
	const WearerChosenCallback& onWearerChosen = {}
);

/// Convert a loose ground thing into panel content: its label.
[[nodiscard]] PanelContent adaptGroundThing(const assets::AssetRegistry& registry, const GroundThingSelection& selection);

/// A wild animal's panel: its creature's label, that it is wild, what it is doing while `inSight` and "Out of sight"
/// while not (a hunted one is selected by its held badge, and the panel must not tell what it does where it has gone),
/// and its order button (Hunt, or Cancel hunt while the player's mark is on it) when it has one.
[[nodiscard]] PanelContent adaptAnimal(
	const ecs::World& world, const assets::AssetRegistry& registry, const AnimalSelection& selection, bool inSight,
	const std::optional<MarkButton>& markButton, const std::function<void()>& onMarkButton
);

/// Foundation panel action callbacks, each nullable.
struct FoundationActions {
	std::function<void()> onDemolish;		  ///< Demolish foundation, or Cancel on a blueprint
	std::function<void()> onDemolishBuilding; ///< Cascade Demolish building
	std::function<void()> onModify;			  ///< Activate Modify on the foundation
};

/// Convert a selected construction foundation into panel content.
/// Pulls material/area/state from the ConstructionWorld and build progress from
/// the ECS StructureBlueprint on the foundation's mirror entity; a built one reads its
/// hit points, its material's beauty, the walls and openings on it, and the rooms over its
/// floor. Buttons are conditional (ActionButtonSlot has no disabled flag, so a
/// button that doesn't apply is left out or swapped): Modify on a blueprint or a Built
/// foundation, but not on one being demolished or on a pending extension, and
/// "Demolish building" (the cascade) in place of "Demolish foundation" while walls stand
/// on it or its pending extension; either reads "Cancel" on a blueprint no build work has
/// gone into (orderDownCancels). An extension blueprint names the foundation it merges into.
/// @param world ECS world (for the blueprint, health, and room components).
/// @param constructionWorld Topology store (geometry, material, state, hosted walls).
/// @param selection The selected foundation.
/// @param actions Button callbacks (null callbacks drop their button).
/// @param rooms The room records, for the count of rooms whose area shares area with its floor.
[[nodiscard]] PanelContent adaptFoundation(
	ecs::World&							   world,
	const construction::ConstructionWorld& constructionWorld,
	const FoundationSelection&					   selection,
	const FoundationActions&					   actions,
	std::span<const ecs::RoomDetectionSystem::RoomRecord> rooms
);

/// What a field's panel can do with it; a null callback drops its button.
struct FieldActions {
	CropChosenCallback	  onCropChosen;
	std::function<void()> onTurnRows;
	std::function<void()> onRename;
	std::function<void()> onRemove;
	/// Remove field has been pressed once, and its button asks for the press that removes it.
	bool removalAsked = false;
};

/// `left` is what is still to be cleared off it, its State row; with none known there is no such row. `percentTilled` is the
/// row under it, left out while that isn't known. What seed there is for its crop is read from `world`.
[[nodiscard]] PanelContent adaptField(
	ecs::World&			  world,
	const fields::Field&  field,
	const ecs::FieldLeft& left,
	std::optional<int>	  percentTilled,
	std::int32_t		  rowMillidegrees,
	const FieldActions&	  actions
);

/// Convert a selected wall segment into panel content.
/// Pulls material, thickness preset (name + meters), and length (from the
/// segment's vertex positions) from the ConstructionWorld, and build state +
/// progress + delivered/required materials from the ECS StructureBlueprint on the
/// segment's mirror entity; a built one reads its hit points, its preset's insulation, and
/// its material's flammability. Emits an ActionButtonSlot wired to onDemolish, "Cancel" on
/// a blueprint no build work has gone into and "Demolish segment" otherwise. Mirrors
/// adaptFoundation; the segment (not the chain) is the demolition unit.
/// @param world ECS world (for the blueprint component).
/// @param constructionWorld Topology store (geometry, material, thickness, state).
/// @param selection The selected wall segment.
/// @param onDemolish Callback for the Demolish button (nullable).
/// @param noGroundToBuildFrom No side its builders may use can be stood on (ecs::noGroundToBuildFrom, worked
///        out by the caller): its state reads "No ground to build from" while it is under construction.
[[nodiscard]] PanelContent adaptWallSegment(
	const ecs::World& world,
	const construction::ConstructionWorld& constructionWorld,
	const WallSegmentSelection& selection,
	const std::function<void()>& onDemolish = {},
	bool noGroundToBuildFrom = false
);

/// What an opening's panel shows besides the store's record of it, and its callbacks.
struct OpeningPanelArgs {
	bool				  showsOpen = false; ///< Whether a door is shown open: as the player last saw it, never DoorSystem's state
	std::function<void()> onDemolish;		 ///< Demolish the opening, or Cancel on a blueprint
	std::function<void(construction::OpeningId, construction::DoorSetting)> onDoorSetting; ///< Set what a door does
};

/// Convert a selected opening (door/window) into panel content.
/// Pulls type (Door/Window), material, the wall it is in, and build state +
/// progress + delivered/required materials (from the ECS StructureBlueprint on the
/// opening's mirror entity) from the ConstructionWorld; a built one reads its hit points
/// and its material's flammability. A door has the choice of its setting, built or not, and
/// a built one whether it is open or closed. Emits an ActionButtonSlot wired to onDemolish,
/// "Cancel" on a blueprint no build work has gone into and "Demolish" otherwise. Mirrors
/// adaptWallSegment; the opening is the demolition unit.
/// @param world ECS world (for the blueprint component).
/// @param constructionWorld Topology store (opening type, material, state).
/// @param selection The selected opening.
[[nodiscard]] PanelContent adaptOpening(
	const ecs::World&							   world,
	const construction::ConstructionWorld& constructionWorld,
	const OpeningSelection&						   selection,
	const OpeningPanelArgs&						   args = {}
);

/// Convert a selected floor removal into panel content: the area it takes off, the foundation it comes
/// off, its state (waiting on the walls and openings still over the part, or removing the floor with its
/// work bar), what comes back when it finishes (the part's share of the floor's salvage), and Cancel while
/// no teardown work has gone into the floor.
/// @param world ECS world (for the order's blueprint and the floor's).
/// @param constructionWorld Topology store (the removal record, its target, the walls over the part).
/// @param selection The selected removal.
/// @param onCancel Callback for the Cancel button (nullable: no button).
[[nodiscard]] PanelContent adaptFloorRemoval(
	const ecs::World&					   world,
	const construction::ConstructionWorld& constructionWorld,
	const FloorRemovalSelection&		   selection,
	const std::function<void()>&		   onCancel = {}
);

/// Convert a selected room into read-only panel content. Name + area come from the
/// RoomDetectionSystem record (the source of truth for room geometry; the Room ECS
/// component carries no polygon); the enclosing walls, their material, and the built
/// openings in them come from the Room component's boundingSegmentIds on the record's
/// mirror entity, and the floor material from the built foundations under the room's
/// area (left out when none lies under it). Rooms have NO
/// demolish action -- only their walls do -- so there are no action callbacks.
/// @param world ECS world (for the Room component).
/// @param constructionWorld Topology store (the walls, their openings, and the foundations).
/// @param record The room record resolved by roomId by the caller.
[[nodiscard]] PanelContent adaptRoom(
	const ecs::World&							 world,
	const construction::ConstructionWorld&		 constructionWorld,
	const ecs::RoomDetectionSystem::RoomRecord& record
);

} // namespace world_sim
