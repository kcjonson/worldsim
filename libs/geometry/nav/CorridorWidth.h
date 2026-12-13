#pragma once

// The Demyen-Buro corridor width search, shared by NavMesh.cpp (the stored widths, against
// common-knowledge obstacles) and PathQuery.cpp (a query's widths, against what its belief
// blocks). One algorithm, its obstacle predicate a template parameter so it inlines. Internal
// to geometry/nav: nothing outside those two files includes it.
//
// Grounded in Demyen 2006, "Efficient Triangulation-Based Pathfinding", sec. 4.1 (Algorithms
// 1-3). The width between two edges of a triangle that share apex C is the diameter of the
// largest disc that can pass between them, which equals the distance from C to the nearest
// obstacle in the wedge between the edges.
//
// Two deliberate departures from the paper, both forced by the merged-mesh model (floor and
// obstacle interiors triangulated as one graph, not "every vertex is an obstacle"):
//   1. A triangle vertex is an obstacle ONLY if it ends an obstacle edge, any edge of its fan,
//      not only the triangle's own; a vertex inside floor is not. So the width is seeded
//      UNCONSTRAINED, and a vertex bounds it only when it is an obstacle vertex: a sliver whose
//      vertices touch no obstacle edge is unconstrained, not falsely narrow.
//   2. "Constrained edge" in the paper is "obstacle edge" here: a triangle edge with a blocked
//      face on exactly one side, the mesh edge included, since outside the mesh is blocked.
// All obstacles are filled polygons, so every obstacle vertex has incident obstacle edges (no
// bare point obstacles); the edge-based search captures every obstacle the disc must round.
//
// clearOfObstacles is the same kind of walk asking only whether a point is a given distance clear
// of every obstacle edge; anyAroundVertex walks a vertex's fan as endsObstacleEdge does.
//
// The predicate `blocked(t)` answers for a live triangle t whether it is an obstacle; it is
// asked of every triangle the search reads, so a caller can record the reads. `firstVisit(t)`
// marks t for the current search and says whether it was unmarked; the caller starts each
// search with no triangle marked.

#include "../core/Int128.h"
#include "../core/Vec2i64.h"
#include "NavMesh.h"

#include <cstdint>
#include <vector>

namespace geometry::nav::corridor {

	// Edge e of triangle ti is an obstacle edge iff exactly one of the two faces it separates is
	// blocked. Outside the mesh (neighbor == -1) is blocked.
	template <typename Blocked> bool isObstacleEdge(const NavView& view, Blocked& blocked, std::int32_t ti, int e) {
		const bool		   self	 = blocked(ti);
		const std::int32_t nb	 = view.triangle(ti).neighbor[static_cast<std::size_t>(e)];
		const bool		   other = nb < 0 || blocked(nb);
		return self != other;
	}

	// Whether vertex `vertex` of triangle ti ends an obstacle edge: a walk round its fan, one way
	// and then, when that meets the mesh edge, the other.
	template <typename Blocked> bool endsObstacleEdge(const NavView& view, Blocked& blocked, std::int32_t ti, std::uint32_t vertex) {
		auto corner = [&](std::int32_t t) {
			const NavTriangle& tri = view.triangle(t);
			return tri.v[0] == vertex ? 0 : (tri.v[1] == vertex ? 1 : 2);
		};
		std::int32_t t = ti;
		do {
			const int e = corner(t);
			if (isObstacleEdge(view, blocked, t, e)) {
				return true;
			}
			t = view.triangle(t).neighbor[static_cast<std::size_t>(e)];
		} while (t >= 0 && t != ti);
		if (t == ti) {
			return false;
		}
		t = ti;
		do {
			const int e = (corner(t) + 2) % 3;
			if (isObstacleEdge(view, blocked, t, e)) {
				return true;
			}
			t = view.triangle(t).neighbor[static_cast<std::size_t>(e)];
		} while (t >= 0 && t != ti);
		return false;
	}

	// Is the angle of triangle (C, U, V) at vertex U strictly obtuse? True iff the foot of the
	// perpendicular from C to line UV falls strictly beyond U (so U is the closest point of
	// segment UV to C). Exact: sign of dot(U->C, U->V).
	inline bool obtuseAt(const Vec2i64& c, const Vec2i64& u, const Vec2i64& v) {
		return dot(c - u, v - u).sign() < 0;
	}

	// floor(sqrt(S)) for an exact non-negative squared length S (mm^2). Binary search on k with
	// k*k <= S, all in Int128; no floating point. The inputs are squared distances between mesh
	// vertices, coordinate DELTAS bounded by the meshed span, so k stays under
	// floor(sqrt(INT64_MAX)) for a mesh spanning less than about 2,000 km; coordinates themselves
	// are world-absolute.
	inline std::int64_t floorSqrtSquared(const Int128& s) {
		if (s.sign() <= 0) {
			return 0;
		}
		std::int64_t lo = 0;
		std::int64_t hi = 3037000499;
		while (lo < hi) {
			const std::int64_t mid = lo + (hi - lo + 1) / 2;
			if (Int128::product(mid, mid) <= s) {
				lo = mid;
			} else {
				hi = mid - 1;
			}
		}
		return lo;
	}

	// floor(sqrt(crossVal^2 / den)) for the perpendicular distance from a point to a line: the
	// squared distance is the rational crossVal^2 / den (den = |edge|^2 > 0). Largest k with
	// k*k*den <= crossVal^2, decided exactly by compareSquareToProduct. No division, no floating
	// point.
	inline std::int64_t floorSqrtRational(const Int128& crossVal, const Int128& den) {
		if (crossVal.sign() == 0 || den.sign() <= 0) {
			return 0;
		}
		std::int64_t lo = 0;
		std::int64_t hi = 3037000499;
		while (lo < hi) {
			const std::int64_t mid = lo + (hi - lo + 1) / 2;
			const Int128	   kSq = Int128::product(mid, mid);
			if (Int128::compareSquareToProduct(crossVal, kSq, den) >= 0) {
				lo = mid;
			} else {
				hi = mid - 1;
			}
		}
		return lo;
	}

	// Distance (floored to mm) from point c to the segment [u,v]: the perpendicular distance when
	// the foot lies on the segment, else the nearer endpoint's.
	inline std::int64_t floorDistancePointToSegment(const Vec2i64& c, const Vec2i64& u, const Vec2i64& v) {
		const Vec2i64 uv = v - u;
		const Vec2i64 uc = c - u;
		if (uv.x == 0 && uv.y == 0) {
			return floorSqrtSquared(dot(uc, uc));
		}
		const Int128 t = dot(uc, uv);
		if (t.sign() <= 0) {
			return floorSqrtSquared(dot(uc, uc));
		}
		const Int128 den = dot(uv, uv);
		if (t >= den) {
			const Vec2i64 vc = c - v;
			return floorSqrtSquared(dot(vc, vc));
		}
		return floorSqrtRational(cross(uv, uc), den);
	}

	// floor(|d|) < bound, decided on squares: no root is taken.
	inline bool lengthBelow(const Vec2i64& d, std::int64_t bound) {
		return dot(d, d) < Int128::product(bound, bound);
	}

	// floor(distance from c to the line through u and v) < bound, on squares:
	// cross^2 < bound^2 * |uv|^2.
	inline bool lineDistanceBelow(const Vec2i64& c, const Vec2i64& u, const Vec2i64& v, std::int64_t bound) {
		const Vec2i64 uv = v - u;
		return Int128::compareSquareToProduct(cross(uv, c - u), Int128::product(bound, bound), dot(uv, uv)) < 0;
	}

	// floor(distance from c to the segment [u,v]) < bound, on squares: the nearer end's
	// distance when the foot of the perpendicular lies off the segment, else the line's.
	inline bool segmentDistanceBelow(const Vec2i64& c, const Vec2i64& u, const Vec2i64& v, std::int64_t bound) {
		if (dot(c - u, v - u).sign() <= 0) {
			return lengthBelow(c - u, bound);
		}
		if (dot(c - v, u - v).sign() <= 0) {
			return lengthBelow(c - v, bound);
		}
		return lineDistanceBelow(c, u, v, bound);
	}

	// Demyen Algorithm 2: SearchWidth. Walk across non-obstacle edges from apex C, bounded above
	// by the closest obstacle found so far (`bound`, a floored mm distance), returning the
	// tightened bound. `ti`/`e` is the edge being entered. The visit marks only guard against a
	// non-Delaunay sliver: Demyen proves (Thm 4.3.4/4.3.6) a CDT width search never revisits a
	// triangle, and an already-visited triangle was fully explored from this apex, so no obstacle
	// is dropped.
	template <typename Blocked, typename FirstVisit>
	std::int64_t searchWidth(const NavView& view, Blocked& blocked, FirstVisit& firstVisit, const Vec2i64& c, std::int32_t ti, int e, std::int64_t bound) {
		const NavTriangle& tri = view.triangle(ti);
		const Vec2i64&	   u   = view.vertex(tri.v[static_cast<std::size_t>(e)]);
		const Vec2i64&	   v   = view.vertex(tri.v[static_cast<std::size_t>((e + 1) % 3)]);

		// Prune: if the foot of the perpendicular from C to line UV is outside the segment,
		// nothing across this edge is in the wedge (Demyen Fig. 4.13-4.14) but the nearer end,
		// which bounds the width when it ends an obstacle edge.
		const bool atU = obtuseAt(c, u, v);
		if (atU || obtuseAt(c, v, u)) {
			const std::uint32_t nearEnd = tri.v[static_cast<std::size_t>(atU ? e : (e + 1) % 3)];
			const Vec2i64&		p		= view.vertex(nearEnd);
			if (lengthBelow(p - c, bound) && endsObstacleEdge(view, blocked, ti, nearEnd)) {
				return floorSqrtSquared(dot(p - c, p - c));
			}
			return bound;
		}
		// The foot is on the segment here, so its distance is the line distance.
		if (!lineDistanceBelow(c, u, v, bound)) {
			return bound;
		}
		if (isObstacleEdge(view, blocked, ti, e)) {
			return floorDistancePointToSegment(c, u, v);
		}
		const std::int32_t nb = tri.neighbor[static_cast<std::size_t>(e)];
		if (nb < 0) {
			return bound; // a blocked face's mesh-boundary edge: impassable on both sides
		}
		if (!firstVisit(nb)) {
			return bound;
		}
		const NavTriangle& opp	= view.triangle(nb);
		int				   back = -1;
		for (int k = 0; k < 3; ++k) {
			if (opp.neighbor[static_cast<std::size_t>(k)] == ti) {
				back = k;
				break;
			}
		}
		if (back < 0) {
			return bound; // adjacency inconsistency; bail safely
		}
		std::int64_t out = bound;
		out				 = searchWidth(view, blocked, firstVisit, c, nb, (back + 1) % 3, out);
		out				 = searchWidth(view, blocked, firstVisit, c, nb, (back + 2) % 3, out);
		return out;
	}

	// Demyen Algorithm 3, CalculateWidth, for the edge pair meeting at apex v[apex]: edges apex
	// (C, A) and (apex+2)%3 (B, C), opposite edge (apex+1)%3 (A, B). A base vertex bounds the
	// width only when it ends an obstacle edge, and an edge's or vertex's obstacle status is read
	// only when it is nearer than the bound, which keeps every read to triangles that come within
	// maxClearanceMm of the apex. A width at or above maxClearanceMm reads kUnconstrainedWidth.
	// `view` must be resolved.
	template <typename Blocked, typename FirstVisit>
	std::int64_t widthAt(const NavView& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t ti, int apex, std::int64_t maxClearanceMm) {
		const NavTriangle& tri	  = view.triangle(ti);
		const int		   cEdge  = (apex + 1) % 3;
		const int		   bEdge  = (apex + 2) % 3;
		const Vec2i64&	   c	  = view.vertex(tri.v[static_cast<std::size_t>(apex)]);
		const Vec2i64&	   a	  = view.vertex(tri.v[static_cast<std::size_t>(cEdge)]);
		const Vec2i64&	   b	  = view.vertex(tri.v[static_cast<std::size_t>(bEdge)]);
		auto			   capped = [&](std::int64_t d) { return d >= maxClearanceMm ? kUnconstrainedWidth : d; };

		std::int64_t d = maxClearanceMm;
		if (lengthBelow(a - c, d) && endsObstacleEdge(view, blocked, ti, tri.v[static_cast<std::size_t>(cEdge)])) {
			d = floorSqrtSquared(dot(a - c, a - c));
		}
		if (lengthBelow(b - c, d) && endsObstacleEdge(view, blocked, ti, tri.v[static_cast<std::size_t>(bEdge)])) {
			d = floorSqrtSquared(dot(b - c, b - c));
		}
		// An obtuse base angle: the nearer base vertex is the closest obstacle in the wedge, and
		// crossing the opposite edge would leave it.
		if (obtuseAt(c, a, b) || obtuseAt(c, b, a)) {
			return capped(d);
		}
		if (lineDistanceBelow(c, a, b, d) && isObstacleEdge(view, blocked, ti, cEdge)) {
			return capped(floorDistancePointToSegment(c, a, b));
		}
		firstVisit(ti);
		return capped(searchWidth(view, blocked, firstVisit, c, ti, cEdge, d));
	}

	// Whether `test(t)` holds for a triangle of the fan round vertex `vertex` of ti: a walk one
	// way round and then, when that meets the mesh edge, the other.
	template <typename Test> bool anyAroundVertex(const NavView& view, std::int32_t ti, std::uint32_t vertex, Test&& test) {
		auto corner = [&](std::int32_t t) {
			const NavTriangle& tri = view.triangle(t);
			return tri.v[0] == vertex ? 0 : (tri.v[1] == vertex ? 1 : 2);
		};
		std::int32_t t = ti;
		do {
			if (test(t)) {
				return true;
			}
			t = view.triangle(t).neighbor[static_cast<std::size_t>(corner(t))];
		} while (t >= 0 && t != ti);
		if (t == ti) {
			return false;
		}
		t = view.triangle(ti).neighbor[static_cast<std::size_t>((corner(ti) + 2) % 3)];
		while (t >= 0 && t != ti) {
			if (test(t)) {
				return true;
			}
			t = view.triangle(t).neighbor[static_cast<std::size_t>((corner(t) + 2) % 3)];
		}
		return false;
	}

	// Whether point c, in or on unblocked triangle ti, is at least `radius` from every obstacle
	// edge: a walk from ti across the non-obstacle edges that come within `radius` of c, every
	// edge it meets tested on squares. `queue` is the caller's scratch.
	template <typename Blocked, typename FirstVisit>
	bool clearOfObstacles(const NavView& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t ti, const Vec2i64& c, std::int64_t radius,
						  std::vector<std::int32_t>& queue) {
		queue.clear();
		firstVisit(ti);
		queue.push_back(ti);
		for (std::size_t head = 0; head < queue.size(); ++head) {
			const std::int32_t t   = queue[head];
			const NavTriangle& tri = view.triangle(t);
			for (int e = 0; e < 3; ++e) {
				const Vec2i64& u = view.vertex(tri.v[static_cast<std::size_t>(e)]);
				const Vec2i64& v = view.vertex(tri.v[static_cast<std::size_t>((e + 1) % 3)]);
				if (!segmentDistanceBelow(c, u, v, radius)) {
					continue;
				}
				if (isObstacleEdge(view, blocked, t, e)) {
					return false;
				}
				const std::int32_t nb = tri.neighbor[static_cast<std::size_t>(e)];
				if (nb >= 0 && firstVisit(nb)) {
					queue.push_back(nb);
				}
			}
		}
		return true;
	}

} // namespace geometry::nav::corridor
