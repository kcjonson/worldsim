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
// The predicate `blocked(t)` answers for a live triangle t whether it is an obstacle; it is
// asked of every triangle the search reads, so a caller can record the reads. `firstVisit(t)`
// marks t for the current search and says whether it was unmarked; the caller starts each
// search with no triangle marked.
//
// The paper's apex is always an obstacle vertex. Here it may be free (a vertex in open ground,
// or the corner of a wall a belief does not hold), and the width measured from a free apex is
// only a distance to one obstacle: the walker can pass over the apex. The path query settles a
// free apex with chordHasRoom below; the stored widths keep the measured distance, since their
// refresh relies on a width reading nothing farther than itself.

#include "../core/Int128.h"
#include "../core/Vec2i64.h"
#include "NavMesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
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

	// The obstacle a width search stopped at: a vertex (a == b) or an obstacle edge (a, b).
	struct Nearest {
		Vec2i64 a;
		Vec2i64 b;
	};

	// Demyen Algorithm 2: SearchWidth. Walk across non-obstacle edges from apex C, bounded above
	// by the closest obstacle found so far (`bound`, a floored mm distance), returning the
	// tightened bound. `ti`/`e` is the edge being entered. The visit marks only guard against a
	// non-Delaunay sliver: Demyen proves (Thm 4.3.4/4.3.6) a CDT width search never revisits a
	// triangle, and an already-visited triangle was fully explored from this apex, so no obstacle
	// is dropped.
	template <typename Blocked, typename FirstVisit>
	std::int64_t searchWidth(const NavView& view, Blocked& blocked, FirstVisit& firstVisit, const Vec2i64& c, std::int32_t ti, int e, std::int64_t bound, Nearest* nearest) {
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
				if (nearest != nullptr) {
					*nearest = {p, p};
				}
				return floorSqrtSquared(dot(p - c, p - c));
			}
			return bound;
		}
		// The foot is on the segment here, so its distance is the line distance.
		if (!lineDistanceBelow(c, u, v, bound)) {
			return bound;
		}
		if (isObstacleEdge(view, blocked, ti, e)) {
			if (nearest != nullptr) {
				*nearest = {u, v};
			}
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
		out				 = searchWidth(view, blocked, firstVisit, c, nb, (back + 1) % 3, out, nearest);
		out				 = searchWidth(view, blocked, firstVisit, c, nb, (back + 2) % 3, out, nearest);
		return out;
	}

	// Demyen Algorithm 3, CalculateWidth, for the edge pair meeting at apex v[apex]: edges apex
	// (C, A) and (apex+2)%3 (B, C), opposite edge (apex+1)%3 (A, B). A base vertex bounds the
	// width only when it ends an obstacle edge, and an edge's or vertex's obstacle status is read
	// only when it is nearer than the bound, which keeps every read to triangles that come within
	// maxClearanceMm of the apex. A width at or above maxClearanceMm reads kUnconstrainedWidth.
	// Below it, `nearest` (when given) is set to the obstacle the width was measured to.
	// `view` must be resolved.
	template <typename Blocked, typename FirstVisit>
	std::int64_t widthAt(const NavView& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t ti, int apex, std::int64_t maxClearanceMm,
						 Nearest* nearest = nullptr) {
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
			if (nearest != nullptr) {
				*nearest = {a, a};
			}
		}
		if (lengthBelow(b - c, d) && endsObstacleEdge(view, blocked, ti, tri.v[static_cast<std::size_t>(bEdge)])) {
			d = floorSqrtSquared(dot(b - c, b - c));
			if (nearest != nullptr) {
				*nearest = {b, b};
			}
		}
		// An obtuse base angle: the nearer base vertex is the closest obstacle in the wedge, and
		// crossing the opposite edge would leave it.
		if (obtuseAt(c, a, b) || obtuseAt(c, b, a)) {
			return capped(d);
		}
		if (lineDistanceBelow(c, a, b, d) && isObstacleEdge(view, blocked, ti, cEdge)) {
			if (nearest != nullptr) {
				*nearest = {a, b};
			}
			return capped(floorDistancePointToSegment(c, a, b));
		}
		firstVisit(ti);
		return capped(searchWidth(view, blocked, firstVisit, c, ti, cEdge, d, nearest));
	}

	// From apex c toward the obstacle a width was measured to: the vertex itself, or the
	// perpendicular onto the obstacle edge (the search only measures an edge whose foot from c
	// lies on it). The line through c this way is the pair's neck.
	inline Vec2i64 towardNearest(const Vec2i64& c, const Nearest& nearest) {
		if (nearest.a == nearest.b) {
			return nearest.a - c;
		}
		const Vec2i64 along = nearest.b - nearest.a;
		const Vec2i64 normal{-along.y, along.x};
		return dot(normal, nearest.a - c).sign() < 0 ? Vec2i64{-normal.x, -normal.y} : normal;
	}

	// An obstacle edge, as a segment.
	struct Segment {
		Vec2i64 a;
		Vec2i64 b;
	};

	// The obstacle edges nearer than `reach` to p, into `out`: a flood from triangle ti, which
	// must be one blocked() says is not an obstacle and must hold p or touch it, across edges
	// nearer than reach that are not obstacle edges. `seen` is scratch.
	template <typename Blocked>
	void obstacleEdgesNear(const NavView& view, Blocked& blocked, std::int32_t ti, const Vec2i64& p, std::int64_t reach, std::vector<std::int32_t>& seen,
						   std::vector<Segment>& out) {
		seen.assign(1, ti);
		out.clear();
		for (std::size_t head = 0; head < seen.size(); ++head) {
			const std::int32_t t   = seen[head];
			const NavTriangle& tri = view.triangle(t);
			for (int e = 0; e < 3; ++e) {
				const Vec2i64& u = view.vertex(tri.v[static_cast<std::size_t>(e)]);
				const Vec2i64& v = view.vertex(tri.v[static_cast<std::size_t>((e + 1) % 3)]);
				if (floorDistancePointToSegment(p, u, v) >= reach) {
					continue;
				}
				if (isObstacleEdge(view, blocked, t, e)) {
					out.push_back({u, v});
					continue;
				}
				const std::int32_t nb = tri.neighbor[static_cast<std::size_t>(e)];
				if (nb >= 0 && std::find(seen.begin(), seen.end(), nb) == seen.end()) {
					seen.push_back(nb);
				}
			}
		}
	}

	// Whether some point of the chord from c, `length` along the unit direction (dx, dy), lies at
	// least `radius` from every segment in `near`. A segment's points nearer than radius are a
	// capsule, whose crossing with the chord's line is one open interval; the chord has room
	// unless those intervals cover it. In doubles relative to c, which keeps full precision
	// anywhere on the planet; only a point at exactly the radius can read either way.
	inline bool chordHasRoom(const std::vector<Segment>& near, const Vec2i64& c, double dx, double dy, double length, double radius) {
		std::vector<std::pair<double, double>> cover;
		auto widen = [](std::pair<double, double>& hull, bool& any, double lo, double hi) {
			if (lo >= hi) {
				return;
			}
			hull = any ? std::pair{std::min(hull.first, lo), std::max(hull.second, hi)} : std::pair{lo, hi};
			any	 = true;
		};
		auto inside = [](double offset, double slope, double lo, double hi, double& from, double& to) {
			// lo < offset + slope t < hi, as an interval of t.
			if (slope == 0.0) {
				if (offset <= lo || offset >= hi) {
					from = 1.0;
					to	 = 0.0;
				}
				return;
			}
			double a = (lo - offset) / slope;
			double b = (hi - offset) / slope;
			if (a > b) {
				std::swap(a, b);
			}
			from = std::max(from, a);
			to	 = std::min(to, b);
		};
		const double radius2 = radius * radius;
		for (const Segment& s : near) {
			const double ax = static_cast<double>(s.a.x - c.x);
			const double ay = static_cast<double>(s.a.y - c.y);
			const double bx = static_cast<double>(s.b.x - c.x);
			const double by = static_cast<double>(s.b.y - c.y);
			std::pair<double, double> hull;
			bool					  any = false;
			for (const auto& [px, py] : {std::pair{ax, ay}, std::pair{bx, by}}) {
				const double along = px * dx + py * dy;
				const double off2  = px * px + py * py - along * along;
				if (off2 < radius2) {
					const double half = std::sqrt(radius2 - off2);
					widen(hull, any, along - half, along + half);
				}
			}
			const double ex	  = bx - ax;
			const double ey	  = by - ay;
			const double span = std::sqrt(ex * ex + ey * ey);
			if (span > 0.0) {
				const double ux	  = ex / span;
				const double uy	  = ey / span;
				double		 from = -std::numeric_limits<double>::infinity();
				double		 to	  = std::numeric_limits<double>::infinity();
				inside(-(ax * -uy + ay * ux), dx * -uy + dy * ux, -radius, radius, from, to);
				inside(-(ax * ux + ay * uy), dx * ux + dy * uy, 0.0, span, from, to);
				widen(hull, any, from, to);
			}
			if (any) {
				cover.push_back(hull);
			}
		}
		std::sort(cover.begin(), cover.end());
		double reached = 0.0; // every point before it is covered; it is, when some interval holds it
		for (bool moved = true; moved;) {
			moved = false;
			for (const auto& [lo, hi] : cover) {
				if (lo < reached && reached < hi) {
					reached = hi;
					moved	= true;
				}
			}
			if (reached > length) {
				return false;
			}
		}
		return true;
	}

	// For a free apex v[apex] of ti whose measured width is below `diameterMm`, measured to
	// `nearest`: whether the walker can still cross the chord from the apex toward it, inside ti,
	// at some point clear of every obstacle by the radius. Every walk between the pair's two
	// edges crosses that chord, so no room there means no way between them.
	template <typename Blocked>
	bool freeApexHasRoom(const NavView& view, Blocked& blocked, std::int32_t ti, int apex, const Nearest& nearest, std::int64_t diameterMm,
						 std::vector<std::int32_t>& seen, std::vector<Segment>& near) {
		const NavTriangle& tri	  = view.triangle(ti);
		const Vec2i64&	   c	  = view.vertex(tri.v[static_cast<std::size_t>(apex)]);
		const Vec2i64&	   a	  = view.vertex(tri.v[static_cast<std::size_t>((apex + 1) % 3)]);
		const Vec2i64&	   b	  = view.vertex(tri.v[static_cast<std::size_t>((apex + 2) % 3)]);
		const Vec2i64	   toward = towardNearest(c, nearest);
		const double	   tx	  = static_cast<double>(toward.x);
		const double	   ty	  = static_cast<double>(toward.y);
		const double	   norm	  = std::sqrt(tx * tx + ty * ty);
		if (norm == 0.0) {
			return false;
		}
		const double dx = tx / norm;
		const double dy = ty / norm;
		// Where the chord leaves ti, through the opposite edge a-b.
		const double ax	   = static_cast<double>(a.x - c.x);
		const double ay	   = static_cast<double>(a.y - c.y);
		const double ex	   = static_cast<double>(b.x - a.x);
		const double ey	   = static_cast<double>(b.y - a.y);
		const double denom = dx * ey - dy * ex;
		double		 length = norm;
		if (denom != 0.0) {
			length = std::min(length, (ax * ey - ay * ex) / denom);
		}
		const double radius = static_cast<double>(diameterMm) / 2.0;
		obstacleEdgesNear(view, blocked, ti, c, static_cast<std::int64_t>(std::ceil(length + radius)) + 1, seen, near);
		return chordHasRoom(near, c, dx, dy, length, radius);
	}

} // namespace geometry::nav::corridor
