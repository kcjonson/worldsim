#include "PlaceLatLon.h"

#include <math/DeterministicMath.h>

#include <cmath>
#include <numbers>

namespace worldgen::globe {

	LatLon latLonOf(const geometry::globe::Place& place) {
		constexpr double kDegrees = 180.0 / std::numbers::pi;
		const glm::dvec3 way(directionOf(place));
		return {
			.latDeg = foundation::det_math::atan2(way.z, std::sqrt(way.x * way.x + way.y * way.y)) * kDegrees,
			.lonDeg = foundation::det_math::atan2(way.y, way.x) * kDegrees
		};
	}

} // namespace worldgen::globe
