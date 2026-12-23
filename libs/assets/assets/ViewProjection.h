#pragma once

// Where a point in the world is drawn, and which of two is nearer the viewer. Everything with height in the game is
// drawn by the game's view (docs/technical/rendering/rotatable-placed-items.md, section 2): the ground plan is
// undistorted, and a point at height z is drawn heightRatio * z up the screen. A skeleton figure can also be looked at
// from the front (skeleton-figures.md, section 3): level, from eye height, a metre of height a metre of screen.

#include "assets/ViewConfig.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstdint>

namespace assets {

	enum class Viewpoint : uint8_t {
		Game,  ///< the steep view from above the world is drawn in
		Front, ///< level with the ground, looking at the side a figure at turn 0 faces with
	};

	/// A view of the world with no perspective, as numbers: what differs from one viewpoint to another is all here.
	struct ViewProjection {
		float	  groundShare; ///< view metres down the screen for a metre over the ground toward the viewer
		float	  heightShare; ///< view metres up the screen for a metre of height
		/// How much of what a figure does only to read from above it does, 0 to 1 (skeleton-figures.md, 5.17): the reach
		/// rule, the head's tip, the face's lift, and the hair edge's raise. What it does only to read at eye level is
		/// the rest: 1 less this.
		float	  steepCheats;
		glm::vec3 light; ///< toward the light a shine is placed under: up and to the left on the screen
	};

	[[nodiscard]] inline ViewProjection viewProjection(Viewpoint viewpoint, const ViewConfig& config) {
		switch (viewpoint) {
			case Viewpoint::Front:
				return {.groundShare = 0.0F, .heightShare = 1.0F, .steepCheats = 0.0F, .light = {-0.28F, 0.45F, 0.85F}};
			case Viewpoint::Game:
				break;
		}
		return {.groundShare = 1.0F, .heightShare = config.heightRatio, .steepCheats = 1.0F, .light = {-0.3F, -0.22F, 0.93F}};
	}

	/// The view items and walls are drawn by.
	[[nodiscard]] inline ViewProjection gameProjection(const ViewConfig& config) {
		return viewProjection(Viewpoint::Game, config);
	}

	/// Where a point (x, y on the ground, z up) is drawn, in view metres.
	[[nodiscard]] inline glm::vec2 projectToView(glm::vec3 point, const ViewProjection& view) {
		return {point.x, view.groundShare * point.y - view.heightShare * point.z};
	}

	/// The direction toward the viewer: a surface is seen when its normal has a positive share along it.
	[[nodiscard]] inline glm::vec3 viewRay(const ViewProjection& view) {
		return {0.0F, view.heightShare, view.groundShare};
	}

	/// How far along the view ray a point is; larger is nearer the viewer.
	[[nodiscard]] inline float viewDepth(glm::vec3 point, const ViewProjection& view) {
		return view.groundShare * point.z + view.heightShare * point.y;
	}

} // namespace assets
