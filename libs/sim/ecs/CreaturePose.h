#pragma once

// How a creature is drawn for what it is doing: the motion clip its action names, and where an item it uses puts it
// (a parts def's <usePose>). Read by the renderer each frame; the sim holds none of it.

#include "EntityID.h"
#include "components/FacingDirection.h"

#include <world/coordinates/WorldPoint.h>

#include <optional>
#include <string_view>

namespace ecs {

	class World;

	/// How a creature is drawn for what it is doing this frame. Everything unset: stand (or walk) where it is.
	struct CreaturePose {
		/// The clip's name; empty for none. Views the action's values or the item's definition, which outlive the frame.
		std::string_view motion;
		/// Drawn here and not at its Location (a seat, a mattress).
		std::optional<world::WorldPoint> point;
		/// Drawn facing this and not its FacingDirection: an item's front, or down for a sleeper.
		std::optional<CardinalDirection> facing;
		/// Metres up the screen it is drawn from that point (a seat's height); its depth stays the point's.
		float lift = 0.0F;
		/// Radians the sprite is turned by (a bed's turn), as ecs::Rotation turns.
		float rotation = 0.0F;

		/// Seated with its back to the camera, its legs are beyond the seat: it sorts at the point it sits, behind the
		/// item's near side (a chair's back rail), and not at its feet.
		[[nodiscard]] bool sortsAtPoint() const { return point.has_value() && facing == CardinalDirection::Up; }
	};

	/// The pose of `entity`: none unless it runs an action where its task's walk ended. At an installed item whose
	/// definition has a <usePose>, the item's; otherwise the action's motion alone.
	[[nodiscard]] CreaturePose creaturePose(const World& world, EntityID entity);

	/// The direction nearest an item's front, its local +y, at `turnRadians`; an exact diagonal reads up or down.
	[[nodiscard]] CardinalDirection facingOfFront(float turnRadians);

} // namespace ecs
