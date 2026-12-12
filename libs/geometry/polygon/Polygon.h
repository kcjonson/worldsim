#pragma once

#include "../core/Int128.h"
#include "../core/Vec2d.h"
#include "../core/Vec2i64.h"
#include "../predicates/Predicates.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// Polygon constraint primitives operating on closed rings stored as
// std::vector<Vec2i64> with the closing edge implicit (last vertex != first).
// These are the editor's draw-time validation checks (building-construction
// D4): every one reports both pass/fail and measured data for UI messages.

namespace geometry {

	using Ring = std::vector<Vec2i64>;

	enum class Winding {
		CounterClockwise,
		Clockwise,
		Degenerate, // zero area
	};

	// Exact signed area times two (the integer the shoelace sum produces).
	// Positive for CCW rings, negative for CW. Exact in 128-bit.
	Int128 signedAreaDoubled(const Ring& ring);

	// Signed area in square meters, for UI readouts. Lossy float.
	double signedAreaSquareMeters(const Ring& ring);

	Winding windingOrder(const Ring& ring);

	// Reverse the ring in place if it is clockwise, leaving CCW rings untouched.
	void ensureCounterClockwise(Ring& ring);

	// Result of a constraint check: pass/fail plus enough to build a violation
	// message. `vertexIndex` points at the offending vertex (or the first vertex
	// of the offending edge); `measuredValue` is the measured quantity in the
	// constraint's natural units (degrees, meters), populated on failure.
	struct ConstraintResult {
		bool		pass		 = true;
		std::size_t vertexIndex	 = 0;
		std::size_t otherIndex	 = 0; // second edge/vertex index where the check pairs two
		double		measuredValue = 0.0;
	};

	// No two non-adjacent edges intersect; adjacent edges share only their common
	// vertex. On failure reports the first offending pair in index order.
	// Candidate pairs come from a grid over edge bounds, so shoreline-scale rings
	// (thousands of vertices) cost about O(n log n).
	ConstraintResult isSimple(const Ring& ring);

	// Smallest interior angle (degrees) is at least the threshold. Float angle
	// from integer edge vectors; thresholds are coarse (~30 deg). Degenerate
	// zero-length edges fail with measuredValue 0.
	ConstraintResult minInteriorAngle(const Ring& ring, double thresholdDegrees);

	// Every pair of consecutive vertices is at least thresholdMm apart. Exact
	// squared-distance comparison.
	ConstraintResult minVertexSpacing(const Ring& ring, std::int64_t thresholdMm);

	// Minimum distance between any pair of non-adjacent edges is at least
	// thresholdMm: the anti-sliver clearance constraint. Exact comparison path.
	ConstraintResult minEdgeClearance(const Ring& ring, std::int64_t thresholdMm);

	// A point strictly inside a simple ring with non-zero area, in mm (double).
	// Unlike the area centroid it cannot fall outside a concave ring (a U's
	// notch): the horizontal line half a millimeter off the centroid's y never
	// passes through a vertex, and the midpoint of its widest inside span is
	// returned.
	Vec2d interiorPoint(const Ring& ring);

	// Convex hull by the monotone chain: counter-clockwise from the least point, no collinear vertices. Sorts
	// and dedups points[0, count) in place and writes the hull into `hull`, which has room for 2 * count;
	// returns its vertex count. Fewer than three distinct points are copied as they are. No allocation, for
	// callers on hot paths with fixed storage.
	std::size_t convexHullInto(Vec2i64* points, std::size_t count, Vec2i64* hull);

	// The same, returning the hull.
	Ring convexHull(std::vector<Vec2i64> points);

	// Whether `point` lies within `toleranceMm` of `ring`'s outline. Exact.
	bool vertexTouchesRing(const Vec2i64& point, const Ring& ring, std::int64_t toleranceMm);

	// Whether two rings share a stretch of outline: some edge of one, cut at the other's corners that lie on
	// it (within `toleranceMm`), has a piece longer than twice the tolerance whose two ends and middle all lie
	// on the other's outline (within the tolerance), so the piece runs along the other ring. Rings that meet
	// at one corner only do not touch, and neither does an edge that bridges a notch of the other with only
	// its two ends on it. The same answer either way round.
	bool ringsTouch(const Ring& first, const Ring& second, std::int64_t toleranceMm);

	// Point-in-polygon is provided by Predicates.h (pointInPolygon), which takes
	// the same std::vector<Vec2i64> a Ring aliases; included above.

} // namespace geometry
