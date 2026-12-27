#pragma once

#include <cmath>

// Double-precision 2D point or vector, for points of a frame worked out before they
// are rounded to the millimeter. Committed geometry is Vec2i64.

namespace geometry {

	struct Vec2d {
		double x = 0.0;
		double y = 0.0;

		bool operator==(const Vec2d& rhs) const { return x == rhs.x && y == rhs.y; }
		bool operator!=(const Vec2d& rhs) const { return !(*this == rhs); }

		Vec2d operator+(const Vec2d& rhs) const { return {x + rhs.x, y + rhs.y}; }
		Vec2d operator-(const Vec2d& rhs) const { return {x - rhs.x, y - rhs.y}; }
		Vec2d operator-() const { return {-x, -y}; }
		Vec2d operator*(double s) const { return {x * s, y * s}; }
	};

	inline Vec2d operator*(double s, const Vec2d& v) { return v * s; }

	// Not std::hypot, which is not correctly rounded and differs across standard
	// libraries; sqrt is, so this is bit-identical everywhere.
	// Meters from a frame's origin are nowhere near overflowing the squares.
	inline double length(const Vec2d& v) { return std::sqrt(v.x * v.x + v.y * v.y); }

} // namespace geometry
