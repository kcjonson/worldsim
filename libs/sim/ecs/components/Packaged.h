#pragma once

// Packaged Component
//
// Marks entities in a "packaged" state - meaning they haven't been placed yet.
// When an item is crafted (e.g., Shelf, StorageBox), it spawns with this
// component. The player uses ghost preview placement to choose a location.
//
// State progression:
// - targetPosition = nullopt → Waiting for player to choose location ([Place] button)
// - targetPosition = value   → Awaiting colonist delivery to target location
// - Component removed        → Item is placed and functional
//
// Visual: Packaged items render with a crate outline. When targetPosition is set,
//         a ghost is rendered at the target location.
// UI: When selected and no target, shows "[Place]" button
// Carrying: Packaged items are typically 2-handed

#include <world/coordinates/WorldPoint.h>

#include <optional>

namespace ecs {

/// Component for entities in packaged (unplaced) state.
/// Entities with this component:
/// - Render with crate outline visual
/// - Show "[Place]" button in selection UI (when no target set)
/// - Can be picked up and carried by colonists (2-handed)
/// - Are delivered to targetPosition by colonists when set
/// - Component is removed when the item is finally placed
struct Packaged {
	/// Target position for placement.
	/// - nullopt: Player hasn't chosen a location yet (shows [Place] button)
	/// - has value: Colonist should pick up and deliver to this position
	std::optional<world::WorldPoint> targetPosition;

	/// True when a colonist is currently carrying this entity.
	/// For the simulation: nobody else lifts it, and it isn't at its Location, which stays where it was lifted until it is
	/// set down or installed. The picture asks worldview::DrawnMovers::carries instead.
	bool beingCarried = false;

	/// The turn it is installed at (ecs::Rotation's meaning, a whole number of turn quanta), set with targetPosition.
	/// Unset, the item is installed at the turn it has.
	std::optional<float> targetRotation;

	/// Lying at `at` it is where it goes, to the millimetre: it is set up with no lift. One any way off is picked up first.
	[[nodiscard]] bool isAtTarget(const world::WorldPoint& at) const { return targetPosition == at; }
};

} // namespace ecs
