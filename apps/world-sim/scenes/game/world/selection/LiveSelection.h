#pragma once

// What a selection has become since it was made: the one place that knows its thing is gone (felled, eaten, hauled off,
// demolished, killed, unloaded), whatever took it. GameScene asks it each frame, after the systems have run.

#include "SelectionTypes.h"

#include <assets/placement/PlacementExecutor.h>
#include <construction/ConstructionWorld.h>
#include <ecs/World.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <fields/FieldStore.h>

#include <optional>
#include <span>
#include <string>

namespace world_sim {

	/// Everything that can be selected, where it is kept.
	struct SelectableWorld {
		const ecs::World&									  entities;
		const assets::PlacementExecutor&					  placement;
		const construction::ConstructionWorld&				  construction;
		const fields::FieldStore&							  fields;
		std::span<const ecs::RoomDetectionSystem::RoomRecord> rooms;
	};

	/// `selection` as it stands now: NoSelection once its thing is gone, and for a thing that is still there but reads
	/// otherwise, what it is now (a crate installed is its furniture or its station, furniture packed up is a crate). A
	/// wall another wall split is gone: its id is. An item that has left the container it was opened from has none.
	[[nodiscard]] Selection liveSelection(const Selection& selection, const SelectableWorld& world);

	/// `selection` once `merged` has made foundations one: the foundation that stayed, and for a wall that was split or
	/// gave way, the one standing where its middle was.
	[[nodiscard]] Selection selectionAfterMerge(Selection selection, const construction::Merged& merged);

	/// The selection of the furniture or station `item` as it stands; NoSelection when it is gone.
	[[nodiscard]] Selection furnitureSelection(const ecs::World& entities, ecs::EntityID item);

	/// What a piece of furniture or a station is now: one entity, in its crate or out of it, until it is gone.
	enum class ItemState { Gone, Crated, Furniture, Station };

	/// The rule liveSelection goes by for one, and so does a dialog open on it: it closes when this stops being what it
	/// was opened on.
	[[nodiscard]] ItemState itemState(const ecs::World& entities, ecs::EntityID item);

	/// The selected furniture or station, installed or in its crate; kInvalidEntity when it is gone, or for any other selection.
	[[nodiscard]] ecs::EntityID placedItem(const ecs::World& entities, const Selection& selection);

	struct MovableItem {
		ecs::EntityID entityId;
		std::string	  defName;
	};

	/// The selected furniture or station when the player can move it, which the panel's Move and its press both ask: it
	/// stands installed, isn't ordered taken apart, and is neither a site nor a thing made at one, which can't be lifted out
	/// of the ground. None for any other selection.
	[[nodiscard]] std::optional<MovableItem> movableItem(const ecs::World& entities, const Selection& selection);

} // namespace world_sim
