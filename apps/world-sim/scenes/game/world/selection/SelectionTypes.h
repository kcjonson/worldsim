#pragma once

// Selection - Polymorphic type for entity selection in the game
//
// Uses std::variant to represent different selection states:
// - NoSelection: Nothing selected (panel hidden)
// - ColonistSelection: An ECS colonist entity
// - AnimalSelection: A wild animal (ECS entity with WildAnimal)
// - WorldEntitySelection: A placed world entity (bush, tree, etc.)
// - CraftingStationSelection / FurnitureSelection: ECS stations and storage furniture
// - ResourcePileSelection: A loose ground pile (ECS entity with a ResourceStack)
// - GroundThingSelection: A loose ECS thing that is not a pile, furniture or station (a bio pile)
// - ItemSelection: One garment or tool, opened from a storage container's contents, wherever it has gone since
// - WallSegmentSelection: A construction wall segment (ConstructionWorld topology)
// - FoundationSelection: A construction foundation (ConstructionWorld topology)
// - FloorRemovalSelection: A pending floor removal on a built foundation (ConstructionWorld topology)
// - FieldSelection: A field (FieldStore)

#include <construction/ConstructionWorld.h>
#include <ecs/EntityID.h>
#include <fields/FieldStore.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <string>
#include <variant>

namespace world_sim {

/// No entity selected - panel should be hidden
struct NoSelection {
	bool operator==(const NoSelection&) const = default;
};

/// A colonist (ECS entity) is selected
struct ColonistSelection {
	ecs::EntityID entityId;

	bool operator==(const ColonistSelection&) const = default;
};

/// A wild animal (ECS entity with WildAnimal) is selected
struct AnimalSelection {
	ecs::EntityID entityId;

	bool operator==(const AnimalSelection&) const = default;
};

/// A world entity (placed asset) is selected
struct WorldEntitySelection {
	std::string		  defName; // Asset definition name
	world::WorldPoint point;   // Where it stands

	bool operator==(const WorldEntitySelection&) const = default;
};

/// A crafting station (ECS entity with WorkQueue) is selected
struct CraftingStationSelection {
	ecs::EntityID	 entityId; // ECS entity ID
	std::string		 defName;  // Asset definition name (e.g., "CraftingArea")
	world::WorldPoint point; // Where it stands

	bool operator==(const CraftingStationSelection&) const = default;
};

/// A furniture item (a storage container, a station, etc.) is selected
/// Furniture can be packaged (needs placement) or placed (can be re-packaged)
struct FurnitureSelection {
	ecs::EntityID	 entityId;	  // ECS entity ID
	std::string		 defName;	  // Asset definition name (e.g., "Shelf")
	world::WorldPoint point;	  // Where it stands
	bool			 isPackaged;  // True if has Packaged component

	bool operator==(const FurnitureSelection&) const = default;
};

/// A loose ground pile (ECS entity with a ResourceStack) is selected. Quantity is read
/// live from the entity, so the panel tracks a colonist hauling from it.
struct ResourcePileSelection {
	ecs::EntityID	 entityId; // ECS entity ID
	std::string		 defName;  // Item definition name (e.g., "Wood")
	world::WorldPoint point; // Where it stands

	bool operator==(const ResourcePileSelection&) const = default;
};

/// A loose ECS thing with a capability and no ResourceStack (a bio pile) is selected. Selectable for the
/// same reason a placed world entity is: its definition has capabilities.
struct GroundThingSelection {
	ecs::EntityID	 entityId; // ECS entity ID
	std::string		 defName;  // Asset definition name (e.g., "Misc_BioPile")
	world::WorldPoint point; // Where it stands

	bool operator==(const GroundThingSelection&) const = default;
};

/// One garment or tool (ecs::UniqueItem), selected by what it is and not by where it lies, so it stays selected as it is
/// carried, worn, stored, or set down.
struct ItemSelection {
	ecs::EntityID entityId;							   // the item itself, which has no Location
	ecs::EntityID container = ecs::kInvalidEntity; // the one it was opened from, until it leaves it

	bool operator==(const ItemSelection&) const = default;
};

/// A construction foundation is selected. Geometry, material, and state are
/// queried from the ConstructionWorld by id (topology is the source of truth,
/// not a snapshot here); the ECS mirror entity is reached via the foundation's
/// `entity` handle for blueprint/progress info.
struct FoundationSelection {
	construction::FoundationId id = construction::kInvalidFoundation;

	bool operator==(const FoundationSelection&) const = default;
};

/// A field is selected. All of it is read from the FieldStore by id.
struct FieldSelection {
	fields::FieldId id = fields::kInvalidField;

	bool operator==(const FieldSelection&) const = default;
};

/// A construction wall segment is selected. Like FoundationSelection, geometry,
/// material, thickness, and state are queried from the ConstructionWorld by id
/// (topology is the source of truth); the ECS mirror entity is reached via the
/// segment's `entity` handle for blueprint/progress info. The segment is the
/// design's unit of selection and demolition (D4/D6), not the chain.
struct WallSegmentSelection {
	construction::SegmentId id = construction::kInvalidSegment;

	bool operator==(const WallSegmentSelection&) const = default;
};

/// A construction opening (door/window) is selected. Like WallSegmentSelection,
/// geometry/type/material/state are queried from the ConstructionWorld by id; the
/// ECS mirror entity (via the opening's `entity` handle) carries blueprint/progress
/// info. The opening is the unit of selection and demolition, independent of the
/// wall it sits on.
struct OpeningSelection {
	construction::OpeningId id = construction::kInvalidOpening;

	bool operator==(const OpeningSelection&) const = default;
};

/// A pending floor removal is selected: the part of a built foundation a cut is taking off. Its part,
/// target, and recorded orders are queried from the ConstructionWorld by id; the order entity (via the
/// record's `entity`) carries its share and its work.
struct FloorRemovalSelection {
	construction::RemovalId id = construction::kInvalidRemoval;

	bool operator==(const FloorRemovalSelection&) const = default;
};

/// A detected room is selected. Overlay-gated: only reachable while the room
/// overlay owns the click (rooms are not in SelectionSystem's normal ladder).
/// Geometry/name/area are queried from RoomDetectionSystem by roomId (its records
/// are the source of truth; the Room ECS component carries no polygon). roomId is
/// monotonic, so 0 never aliases a live room.
struct RoomSelection {
	std::uint64_t roomId = 0;

	bool operator==(const RoomSelection&) const = default;
};

/// Selection variant - represents current selection state
using Selection = std::variant<
	NoSelection,
	ColonistSelection,
	AnimalSelection,
	WorldEntitySelection,
	CraftingStationSelection,
	FurnitureSelection,
	ResourcePileSelection,
	GroundThingSelection,
	ItemSelection,
	WallSegmentSelection,
	OpeningSelection,
	FoundationSelection,
	FloorRemovalSelection,
	FieldSelection,
	RoomSelection>;

/// Helper to check if selection is empty
[[nodiscard]] inline bool hasSelection(const Selection& sel) {
	return !std::holds_alternative<NoSelection>(sel);
}

} // namespace world_sim
