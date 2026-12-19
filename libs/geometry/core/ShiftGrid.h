#pragma once

#include "Vec2d.h"

#include <cmath>

// The grid a place in metres is kept on when it must read the same in two frames a whole number of
// metres apart (docs/technical/world-coordinates.md sections 4 and 8): 2^-30 m, under a nanometre. A
// double holds 53 bits, so a length on the grid plus a whole number of metres is exact while it stays
// under 2^23 m (8,388 km), and a point on the grid plus a length on it is exact under the same bound.
// A position worked out in a frame is a point on the grid plus offsets snapped to it, never a double
// sum rounded at the frame's magnitude, so two frames hold it a whole number of metres apart to the bit.

namespace geometry {

	[[nodiscard]] inline double onShiftGrid(double meters) {
		constexpr double kSteps = 1073741824.0; // 2^30
		return std::round(meters * kSteps) / kSteps;
	}

	[[nodiscard]] inline Vec2d onShiftGrid(const Vec2d& meters) {
		return {onShiftGrid(meters.x), onShiftGrid(meters.y)};
	}

} // namespace geometry
