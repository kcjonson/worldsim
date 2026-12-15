#pragma once

#include "IntegerDivision.h"
#include "Vec2i64.h"

#include <cassert>
#include <cstdint>

// A plane that wraps in x with a period in millimetres, zero for no wrap
// (world-coordinates.md section 6, nav-mesh-variable-resolution.md 4.13). Stored
// coordinates are reduced into 0 up to the period; a read lifts them to the copy
// nearest a reference.

namespace geometry {

	// d brought into -period/2 up to period/2; d itself when the period is zero.
	inline std::int64_t wrapDelta(std::int64_t d, std::int64_t period) {
		if (period == 0) {
			return d;
		}
		const std::int64_t half = period / 2;
		if (d >= half || d < -half) {
			d -= floorDiv(d + half, period) * period;
		}
		return d;
	}

	// x reduced into 0 up to the period; x itself when the period is zero.
	inline std::int64_t reduceX(std::int64_t x, std::int64_t period) {
		if (period == 0) {
			return x;
		}
		return x - floorDiv(x, period) * period;
	}

	inline Vec2i64 reduce(const Vec2i64& p, std::int64_t period) {
		return {reduceX(p.x, period), p.y};
	}

	// The copy of x nearest the reference.
	inline std::int64_t liftX(std::int64_t x, std::int64_t reference, std::int64_t period) {
		return reference + wrapDelta(x - reference, period);
	}

	inline Vec2i64 lift(const Vec2i64& p, const Vec2i64& reference, std::int64_t period) {
		return {liftX(p.x, reference.x, period), p.y};
	}

	// The whole periods that take x to its copy nearest the reference, as a shift in mm.
	inline std::int64_t liftShift(std::int64_t x, std::int64_t reference, std::int64_t period) {
		return liftX(x, reference, period) - x;
	}

	// p relative to the origin, the short way round.
	inline Vec2i64 relative(const Vec2i64& p, const Vec2i64& origin, std::int64_t period) {
		return {wrapDelta(p.x - origin.x, period), p.y - origin.y};
	}

} // namespace geometry
