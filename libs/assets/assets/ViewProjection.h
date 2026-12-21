#pragma once

// The view rule every thing with height is drawn by (docs/technical/rendering/rotatable-placed-items.md, section 2):
// the ground plan is undistorted, and a point at height z is drawn heightRatio * z up the screen.

#include "assets/ViewConfig.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace assets {

	/// Where a point (x, y on the ground, z up) is drawn, in view metres.
	[[nodiscard]] inline glm::vec2 projectToView(glm::vec3 point, const ViewConfig& config) {
		return {point.x, point.y - config.heightRatio * point.z};
	}

	/// The direction toward the viewer: a surface is seen when its normal has a positive share along it.
	[[nodiscard]] inline glm::vec3 viewRay(const ViewConfig& config) {
		return {0.0F, config.heightRatio, 1.0F};
	}

	/// How far along the view ray a point is; larger is nearer the viewer.
	[[nodiscard]] inline float viewDepth(glm::vec3 point, const ViewConfig& config) {
		return point.z + config.heightRatio * point.y;
	}

} // namespace assets
