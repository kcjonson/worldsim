#pragma once

// How a creature is drawn for what it is doing: the motion clip its action names, and where an item it uses puts it
// (a parts def's <usePose>). Read by the renderer each frame; the sim holds none of it.

#include "EntityID.h"
#include "components/FacingDirection.h"

#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>
#include <string_view>

namespace ecs {

	class World;

	/// How a creature is drawn for what it is doing this frame. Everything unset: stand (or walk) where it is.
	struct CreaturePose {
		/// The clip's name; empty for none. Views the action's values or the item's definition, which outlive the frame.
		std::string_view motion;
		/// Drawn here and not at its Location (a mattress).
		std::optional<world::WorldPoint> point;
		/// Drawn facing this and not its FacingDirection: an item's front, or down for a sleeper.
		std::optional<CardinalDirection> facing;
		/// Metres above the ground it rests at (a mattress top); the view draws height up the screen.
		float height = 0.0F;
		/// The installed item it rests on, for its depth: what lies on an item is nearer the viewer than the item.
		struct RestsOn {
			uint32_t		  defNameId = 0;
			world::WorldPoint position;
			float			  turnRadians = 0.0F;
		};
		std::optional<RestsOn> restsOn;
		/// Radians the sprite is turned by (a bed's turn), as ecs::Rotation turns.
		float rotation = 0.0F;
	};

	/// The pose of `entity`: none unless it runs an action where its task's walk ended. At an installed item whose
	/// definition has a <usePose>, the item's; otherwise the action's motion alone.
	[[nodiscard]] CreaturePose creaturePose(const World& world, EntityID entity);

	/// The direction nearest an item's front, its local +y, at `turnRadians`; an exact diagonal reads up or down.
	[[nodiscard]] CardinalDirection facingOfFront(float turnRadians);

} // namespace ecs
