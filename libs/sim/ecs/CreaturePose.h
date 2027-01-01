#pragma once

// How a creature is drawn for what it is doing: the motion clip its action names, and where an item it uses puts it
// (a parts def's <usePose>; skeleton-figures.md, section 4.12). The renderer takes it after each update and keeps the
// last few (worldview::DrawnMovers); the sim holds none of it.

#include "EntityID.h"

#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace assets {
	struct UseCover;
}

namespace ecs {

	class World;

	/// How a creature is drawn for what it is doing this frame. Everything unset: stand (or walk) where it is.
	struct CreaturePose {
		/// The clip's name; empty for none. Views the action's values, which live as long as the behavior library, or the
		/// item's definition, which lives until the asset registry is cleared or loads again (AssetRegistry::generation).
		std::string_view motion;
		/// Drawn here and not at its Location: a lying clip's head, otherwise where it stands.
		std::optional<world::WorldPoint> point;
		/// Drawn at this turn and not its heading: clockwise on the screen, 0 facing the viewer, as a placed item's
		/// turn is, so an item's turn faces its front.
		std::optional<float> turnRadians;
		/// The installed item it rests on, for its depth, and the top of the part it lies on.
		struct RestsOn {
			uint32_t		  defNameId = 0;
			world::WorldPoint position;
			float			  turnRadians = 0.0F;
			float			  topMeters = 0.0F;
			/// The cloth of that part, drawn over it while it lies there; null for none. The item's definition holds it,
			/// as long as it does `motion`.
			const assets::UseCover* cover = nullptr;
		};
		std::optional<RestsOn> restsOn;
		/// The top of the part its hands rest on, metres above the ground.
		std::optional<float> handSurfaceMeters;
		/// How far ahead of it the hands may go: 0.05 m short of the part's far edge, and no further than
		/// kHandReachMeters.
		float handForwardMeters = 0.0F;
	};

	/// The furthest ahead a hand rests on a surface.
	inline constexpr float kHandReachMeters = 0.46F;

	/// How far ahead hands rest on the surface `outline` for someone at `standing` facing along `ahead` (unit), both
	/// in the item's frame: a little short of its far edge, and no further than kHandReachMeters.
	[[nodiscard]] float handForwardMeters(const std::vector<glm::vec2>& outline, glm::vec2 standing, glm::vec2 ahead);

	/// The pose of `entity`: none unless it runs an action where its task's walk ended. At an installed item whose
	/// definition has a <usePose>, the item's; otherwise the action's motion, turned toward what it works on, or along the row it tills.
	[[nodiscard]] CreaturePose creaturePose(const World& world, EntityID entity);

	/// The pose `entity`, whose walk to where it will sleep has ended, takes once it sleeps: creaturePose's, before the sleep
	/// begins. With no item there, no more than that it lies where it stands.
	[[nodiscard]] CreaturePose poseToSleepIn(const World& world, EntityID entity);

	/// The turn that faces along `direction` (metres, +y down the screen).
	[[nodiscard]] float turnToward(glm::vec2 direction);

} // namespace ecs
