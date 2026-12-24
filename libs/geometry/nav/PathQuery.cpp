#include "PathQuery.h"

#include "../core/Vec2i64.h"
#include "../predicates/Predicates.h"
#include "NavMesh.h"
#include "PathSearch.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>

namespace geometry::nav::search {

	struct Vec2d {
		double x = 0.0;
		double y = 0.0;
	};

	inline Vec2d toD(const Vec2i64& p) {
		return {static_cast<double>(p.x), static_cast<double>(p.y)};
	}

	inline Vec2d operator+(const Vec2d& a, const Vec2d& b) {
		return {a.x + b.x, a.y + b.y};
	}
	inline Vec2d operator-(const Vec2d& a, const Vec2d& b) {
		return {a.x - b.x, a.y - b.y};
	}
	inline Vec2d operator*(const Vec2d& a, double s) {
		return {a.x * s, a.y * s};
	}

	inline double lengthD(const Vec2d& a) {
		return std::sqrt(a.x * a.x + a.y * a.y);
	}

	inline double distanceD(const Vec2d& a, const Vec2d& b) {
		return lengthD(b - a);
	}

	// Signed doubled area of triangle (a, b, c); >0 when CCW. Matches the
	// orientation predicate's sign convention but in double for the funnel's
	// shape math only.
	inline double area2(const Vec2d& a, const Vec2d& b, const Vec2d& c) {
		return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
	}

	// The point of segment [a, b] where the walk p -> point -> target is shortest: the
	// straight line's crossing when it crosses, else the nearer end. The walk's length
	// is convex along the segment, so this is its minimum; reflecting the target across
	// the segment's line covers a target on p's side.
	inline Vec2d shortestCrossing(const Vec2d& a, const Vec2d& b, const Vec2d& p, const Vec2d& target) {
		const Vec2d	 d	  = b - a;
		const double len2 = d.x * d.x + d.y * d.y;
		if (len2 <= 0.0) {
			return a;
		}
		const double sideP = area2(a, b, p);
		if (sideP == 0.0) {
			// p on the line: the nearest point of the segment to p is best.
			return a + d * std::clamp(((p.x - a.x) * d.x + (p.y - a.y) * d.y) / len2, 0.0, 1.0);
		}
		Vec2d aim = target;
		if ((sideP > 0.0) == (area2(a, b, target) > 0.0)) {
			const double k = 2.0 * ((target.x - a.x) * d.x + (target.y - a.y) * d.y) / len2;
			aim			   = a + d * k - (target - a);
		}
		const Vec2d	 w	   = aim - p;
		const double denom = d.x * w.y - d.y * w.x;
		double		 u	   = 0.5;
		if (denom != 0.0) {
			u = ((p.x - a.x) * w.y - (p.y - a.y) * w.x) / denom;
		}
		return a + d * std::clamp(u, 0.0, 1.0);
	}

	// Flat ground. Points are read relative to the start, reduced into the mesh's period
	// (nav-mesh-variable-resolution.md 4.13).
	template <> struct PathSurface<NavView> {
		using Point = Vec2i64;
		using Spot	= Vec2d;

		static constexpr bool		  kDoorCornersAreFree = false;
		static constexpr std::int64_t kFreeCornerSlackMm  = 0;

		std::int64_t period;
		Vec2i64		 origin;

		PathSurface(const NavView& mesh, const Vec2i64& start) : period(mesh.periodMm), origin(reduce(start, mesh.periodMm)) {}

		NavView		 reading(const NavView& mesh) const { return mesh.from(origin); }
		Vec2i64		 local(const Vec2i64& p) const { return relative(p, origin, period); }
		Vec2i64		 global(const Vec2i64& p) const { return p + origin; }
		std::int32_t locate(const NavView& mesh, const Vec2i64& p) const { return mesh.locate(reduce(p, period)); }

		double costCap(double maxCost) const { return period != 0 ? std::min(maxCost, static_cast<double>(period / 4 - 1)) : maxCost; }
		bool   capsReach() const { return period != 0; }

		static Vec2d   spot(const Vec2i64& p) { return toD(p); }
		static Vec2i64 rounded(const Vec2d& p) {
			return {static_cast<std::int64_t>(std::llround(p.x)), static_cast<std::int64_t>(std::llround(p.y))};
		}
		static bool	  same(const Vec2d& a, const Vec2d& b) { return a.x == b.x && a.y == b.y; }
		static double distance(const Vec2d& a, const Vec2d& b) { return distanceD(a, b); }
		static double turn(const Vec2d& a, const Vec2d& b, const Vec2d& c) { return area2(a, b, c); }
		static double lean(const Vec2d& a, const Vec2d& b, const Vec2d& c) { return area2(a, b, c); }
		// `offset` from `from` toward `to`, and no further than `to`, or than the middle with `half`.
		static Vec2d pulledIn(const Vec2d& from, const Vec2d& to, double offset, bool half) {
			const double length = distance(from, to);
			if (length <= 0.0) {
				return from;
			}
			return from + ((to - from) * (1.0 / length)) * std::min(offset, half ? length * 0.5 : length);
		}
		static Vec2d shortestCrossing(const Vec2d& a, const Vec2d& b, const Vec2d& from, const Vec2d& target) {
			return search::shortestCrossing(a, b, from, target);
		}
		static constexpr bool pastSight(const Vec2d&, const Vec2d&, const Vec2d&, const Vec2d&) { return false; }
		static bool			  onLine(const Vec2i64& a, const Vec2i64& b, const Vec2i64& p) { return orientation(a, b, p) == Orientation::Collinear; }
		// True of a walk that turns straight back at b as well: it loses b, though its cost counts the way there.
		static bool			  runsOn(const Vec2i64& a, const Vec2i64& b, const Vec2i64& p) { return onLine(a, b, p); }

		static std::uint64_t tieKey(const std::array<Vec2i64, 3>& corners, const std::array<Vec2i64, 2>& entry, const Vec2d& apex) {
			const Vec2i64 cornerSum = corners[0] + corners[1] + corners[2];
			const Vec2i64 entrySum	= entry[0] + entry[1];
			std::uint64_t key		= mixKey(static_cast<std::uint64_t>(cornerSum.x), static_cast<std::uint64_t>(cornerSum.y));
			key						= mixKey(mixKey(key, static_cast<std::uint64_t>(entrySum.x)), static_cast<std::uint64_t>(entrySum.y));
			return mixKey(mixKey(key, std::bit_cast<std::uint64_t>(apex.x)), std::bit_cast<std::uint64_t>(apex.y));
		}
	};

} // namespace geometry::nav::search

namespace geometry::nav {

	template class PathSearch<NavView>;

	std::int32_t locateTriangle(const NavMesh& mesh, const Vec2i64& p) {
		const NavGrid& g = mesh.grid;
		// Empty mesh or grid not built (no triangles): off-mesh.
		if (g.cols == 0 || g.rows == 0) {
			return -1;
		}
		// Reject p outside the mesh AABB immediately.
		if (p.x < g.minPt.x || p.y < g.minPt.y || p.x > g.maxPt.x || p.y > g.maxPt.y) {
			return -1;
		}
		// Map p to its grid cell (safe: p is within [minPt, maxPt]).
		const std::int32_t col = static_cast<std::int32_t>((p.x - g.minPt.x) / g.cellSize);
		const std::int32_t row = static_cast<std::int32_t>((p.y - g.minPt.y) / g.cellSize);
		// Clamp to valid cell range (can happen when p == maxPt exactly).
		const std::int32_t c	   = col < g.cols ? col : g.cols - 1;
		const std::int32_t r	   = row < g.rows ? row : g.rows - 1;
		const std::int32_t cellIdx = r * g.cols + c;
		const std::int32_t begin   = g.cellStart[static_cast<std::size_t>(cellIdx)];
		const std::int32_t end	   = g.cellStart[static_cast<std::size_t>(cellIdx) + 1];
		// A point on an edge or vertex is in several triangles: the one whose sorted
		// corners come first answers, so the answer is the geometry's, as
		// PatchableMesh::locate's is.
		std::int32_t		   best = -1;
		std::array<Vec2i64, 3> bestCorners;
		for (std::int32_t i = begin; i < end; ++i) {
			const std::int32_t ti = g.candidates[static_cast<std::size_t>(i)];
			const NavTriangle& t  = mesh.triangles[static_cast<std::size_t>(ti)];
			const Vec2i64&	   v0 = mesh.vertices[t.v[0]];
			const Vec2i64&	   v1 = mesh.vertices[t.v[1]];
			const Vec2i64&	   v2 = mesh.vertices[t.v[2]];
			const Orientation  o0 = orientation(v0, v1, p);
			const Orientation  o1 = orientation(v1, v2, p);
			const Orientation  o2 = orientation(v2, v0, p);
			if (o0 == Orientation::Clockwise || o1 == Orientation::Clockwise || o2 == Orientation::Clockwise) {
				continue;
			}
			if (o0 == Orientation::CounterClockwise && o1 == Orientation::CounterClockwise && o2 == Orientation::CounterClockwise) {
				return ti;
			}
			std::array<Vec2i64, 3> corners{v0, v1, v2};
			std::sort(corners.begin(), corners.end());
			if (best < 0 || corners < bestCorners) {
				best		= ti;
				bestCorners = corners;
			}
		}
		return best;
	}

	std::int32_t standingTriangle(const NavView& mesh, const Vec2i64& p, const BeliefFilter& belief) {
		return search::standingOn(mesh.resolved(), p, belief);
	}

	SearchBelief copyBelief(const BeliefFilter& belief) {
		SearchBelief out;
		out.truth = belief.knownSegments == nullptr;
		if (!out.truth) {
			out.knownSegments.assign(belief.knownSegments->begin(), belief.knownSegments->end());
			std::sort(out.knownSegments.begin(), out.knownSegments.end());
			if (belief.knownOpenings != nullptr) {
				out.knownOpenings.assign(belief.knownOpenings->begin(), belief.knownOpenings->end());
				std::sort(out.knownOpenings.begin(), out.knownOpenings.end());
			}
		}
		return out;
	}

	PathResult pathThrough(const NavView& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief, const PathLimits& limits) {
		return search::pathOver(mesh.resolved(), start, goal, agentRadiusMm, belief, limits);
	}
	PathResult pathThrough(const NavMesh& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief, const PathLimits& limits) {
		return pathThrough(navView(mesh), start, goal, agentRadiusMm, belief, limits);
	}

} // namespace geometry::nav
