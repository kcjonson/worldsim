#pragma once

// The Demyen-Buro corridor width search, shared by the stored widths (storedWidths, against
// common-knowledge obstacles and against every wall) and a path query's (PathSearch.h, against
// what its belief blocks). One algorithm, its obstacle predicate a template parameter so it
// inlines. Internal to geometry: only the meshes and the path queries include it.
//
// It reads a mesh through a View: triangle(t), and vertex(v) as a point to measure from. A NavView
// gives whole millimetres and every measure is exact. On the round planet readFrom puts a flat
// frame at the apex and vertex(v) gives millimetres in it, as doubles (globe/ApexView.h).
//
// Demyen's search counts on every fixed edge being an obstacle, which a wall the predicate leaves
// out isn't: past one of those a width can come out too wide or too narrow. The round planet's
// acrossBase measures the wedge itself and counts on no such thing.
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
// widthAt also names the blocked face whose obstacle edge or vertex set the width, so a caller
// can tell which obstacle the width was measured to. clearOfObstacles is the same kind of walk
// asking only whether a point is a given distance clear of every obstacle edge; anyAroundVertex
// walks a vertex's fan as obstacleFaceAtVertex does.
//
// The predicate `blocked(t)` answers for a live triangle t whether it is an obstacle; it is
// asked of every triangle the search reads, so a caller can record the reads. `firstVisit(t)`
// marks t for the current search and says whether it was unmarked; the caller starts each
// search with no triangle marked.

#include "../core/Int128.h"
#include "../core/IterationCap.h"
#include "../core/Vec2i64.h"
#include "NavMesh.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

namespace geometry::nav::corridor {

	// No face: what an edge or vertex that is no obstacle's gives, and the face of a width nothing
	// set. Outside the mesh is face -1.
	constexpr std::int32_t kNoFace		= -2;
	constexpr std::int32_t kOutsideMesh = -1;

	// Debug cap on the triangles one walk round a vertex's fan visits, about seventy times the most
	// any case visited on 2026-12-19: 298 in the geometry and sim tests and benchmarks, 260 in the
	// aligned band rows, 33 in a Quick Start chunk patch. A fan whose neighbours don't lead back to
	// where it started would otherwise walk forever.
	inline constexpr std::int64_t kDebugMaxFanTriangles = 20'000;

	struct FanWalk {
		std::int64_t steps = 0;

		void step() {
#ifndef NDEBUG
			if (++steps > kDebugMaxFanTriangles) {
				throw IterationCapExceeded("corridor widths: walking round a vertex's fan", steps, kDebugMaxFanTriangles);
			}
#endif
		}
	};

	// The blocked face of edge e of triangle ti when the edge is an obstacle edge, else kNoFace.
	// An edge is an obstacle edge iff exactly one of the two faces it separates is blocked, and
	// outside the mesh (neighbor == -1) is blocked, so the mesh edge's face is kOutsideMesh.
	template <typename View, typename Blocked>
	std::int32_t obstacleFaceOfEdge(const View& view, Blocked& blocked, std::int32_t ti, int e) {
		const bool		   self		= blocked(ti);
		const std::int32_t neighbor = view.triangle(ti).neighbor[static_cast<std::size_t>(e)];
		const bool		   other	= neighbor < 0 || blocked(neighbor);
		if (self == other) {
			return kNoFace;
		}
		return self ? ti : neighbor;
	}

	template <typename View, typename Blocked>
	bool isObstacleEdge(const View& view, Blocked& blocked, std::int32_t ti, int e) {
		return obstacleFaceOfEdge(view, blocked, ti, e) != kNoFace;
	}

	// The blocked face of the first obstacle edge vertex `vertex` of triangle ti ends, or kNoFace: a
	// walk round its fan, one way and then, when that meets the mesh edge, the other.
	template <typename View, typename Blocked>
	std::int32_t obstacleFaceAtVertex(const View& view, Blocked& blocked, std::int32_t ti, std::uint32_t vertex) {
		auto corner = [&](std::int32_t triangle) {
			const NavTriangle& tri = view.triangle(triangle);
			return tri.v[0] == vertex ? 0 : (tri.v[1] == vertex ? 1 : 2);
		};
		FanWalk		 walk;
		std::int32_t triangle = ti;
		do {
			walk.step();
			const int e = corner(triangle);
			if (const std::int32_t face = obstacleFaceOfEdge(view, blocked, triangle, e); face != kNoFace) {
				return face;
			}
			triangle = view.triangle(triangle).neighbor[static_cast<std::size_t>(e)];
		} while (triangle >= 0 && triangle != ti);
		if (triangle == ti) {
			return kNoFace;
		}
		triangle = ti;
		do {
			walk.step();
			const int e = (corner(triangle) + 2) % 3;
			if (const std::int32_t face = obstacleFaceOfEdge(view, blocked, triangle, e); face != kNoFace) {
				return face;
			}
			triangle = view.triangle(triangle).neighbor[static_cast<std::size_t>(e)];
		} while (triangle >= 0 && triangle != ti);
		return kNoFace;
	}

	// A width and the blocked face whose obstacle edge or vertex set it (kOutsideMesh for the mesh
	// edge, kNoFace when nothing did).
	struct Width {
		std::int64_t mm = 0;
		std::int32_t face = kNoFace;
	};

	// Is the angle of triangle (point, vertex, other) at `vertex` strictly obtuse? True iff the foot
	// of the perpendicular from `point` to the line through the other two falls strictly beyond
	// `vertex` (so `vertex` is the segment's closest point to `point`). Exact: the sign of a dot.
	inline bool obtuseAt(const Vec2i64& point, const Vec2i64& vertex, const Vec2i64& other) {
		return dot(point - vertex, other - vertex).sign() < 0;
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

	// Distance (floored to mm) from `point` to the segment [from, to]: the perpendicular distance when
	// the foot lies on the segment, else the nearer endpoint's.
	inline std::int64_t floorDistancePointToSegment(const Vec2i64& point, const Vec2i64& from, const Vec2i64& to) {
		const Vec2i64 edge = to - from;
		const Vec2i64 fromToPoint = point - from;
		if (edge.x == 0 && edge.y == 0) {
			return floorSqrtSquared(dot(fromToPoint, fromToPoint));
		}
		const Int128 along = dot(fromToPoint, edge);
		if (along.sign() <= 0) {
			return floorSqrtSquared(dot(fromToPoint, fromToPoint));
		}
		const Int128 edgeSquared = dot(edge, edge);
		if (along >= edgeSquared) {
			const Vec2i64 toToPoint = point - to;
			return floorSqrtSquared(dot(toToPoint, toToPoint));
		}
		return floorSqrtRational(cross(edge, fromToPoint), edgeSquared);
	}

	// floor(|offset|) < bound, decided on squares: no root is taken.
	inline bool lengthBelow(const Vec2i64& offset, std::int64_t bound) {
		return dot(offset, offset) < Int128::product(bound, bound);
	}

	// floor(distance from `point` to the line through `from` and `to`) < bound, on squares:
	// cross^2 < bound^2 * |edge|^2.
	inline bool lineDistanceBelow(const Vec2i64& point, const Vec2i64& from, const Vec2i64& to, std::int64_t bound) {
		const Vec2i64 edge = to - from;
		return Int128::compareSquareToProduct(cross(edge, point - from), Int128::product(bound, bound), dot(edge, edge)) < 0;
	}

	// floor(distance from `point` to the segment [from, to]) < bound, on squares: the nearer end's
	// distance when the foot of the perpendicular lies off the segment, else the line's.
	inline bool segmentDistanceBelow(const Vec2i64& point, const Vec2i64& from, const Vec2i64& to, std::int64_t bound) {
		if (dot(point - from, to - from).sign() <= 0) {
			return lengthBelow(point - from, bound);
		}
		if (dot(point - to, from - to).sign() <= 0) {
			return lengthBelow(point - to, bound);
		}
		return lineDistanceBelow(point, from, to, bound);
	}

	inline std::int64_t floorLength(const Vec2i64& offset) {
		return floorSqrtSquared(dot(offset, offset));
	}

	// The view a width at vertex `apex` is measured in. On a mesh with a period every read is
	// relative to the apex (nav-mesh-variable-resolution.md 4.13). The arithmetic is exact, so a
	// plane needs no shift.
	inline NavView readFrom(const NavView& view, std::uint32_t apex) {
		return view.periodMm != 0 ? view.from(view.vertices[apex]) : view;
	}

	// The same measures in a frame's millimetres. Near the frame's origin, where a width is, they
	// are good to a millionth of one however long the edges are.
	inline double lineCross(const glm::dvec2& edge, const glm::dvec2& offset) {
		return edge.x * offset.y - edge.y * offset.x;
	}

	inline std::int64_t floorLength(const glm::dvec2& offset) {
		return static_cast<std::int64_t>(std::sqrt(glm::dot(offset, offset)));
	}

	inline bool lengthBelow(const glm::dvec2& offset, std::int64_t bound) {
		return glm::dot(offset, offset) < static_cast<double>(bound) * static_cast<double>(bound);
	}

	inline bool lineDistanceBelow(const glm::dvec2& point, const glm::dvec2& from, const glm::dvec2& to, std::int64_t bound) {
		const glm::dvec2 edge = to - from;
		const double	 cross = lineCross(edge, point - from);
		return cross * cross < static_cast<double>(bound) * static_cast<double>(bound) * glm::dot(edge, edge);
	}

	inline bool segmentDistanceBelow(const glm::dvec2& point, const glm::dvec2& from, const glm::dvec2& to, std::int64_t bound) {
		if (glm::dot(point - from, to - from) <= 0.0) {
			return lengthBelow(point - from, bound);
		}
		if (glm::dot(point - to, from - to) <= 0.0) {
			return lengthBelow(point - to, bound);
		}
		return lineDistanceBelow(point, from, to, bound);
	}

	// Demyen Algorithm 2: SearchWidth. Walk across non-obstacle edges from apex C, bounded above
	// by the closest obstacle found so far (`bound`, a floored mm distance), returning the
	// tightened bound. `ti`/`e` is the edge being entered. The visit marks only guard against a
	// non-Delaunay sliver: Demyen proves (Thm 4.3.4/4.3.6) a CDT width search never revisits a
	// triangle, and an already-visited triangle was fully explored from this apex, so no obstacle
	// is dropped.
	template <typename View, typename Blocked, typename FirstVisit, typename Point>
	Width searchWidth(
		const View&	 view,
		Blocked&	 blocked,
		FirstVisit&	 firstVisit,
		const Point& apexPoint,
		std::int32_t   ti,
		int			   e,
		Width		   bound
	) {
		const NavTriangle& tri = view.triangle(ti);
		const auto		   from = view.vertex(tri.v[static_cast<std::size_t>(e)]);
		const auto		   to = view.vertex(tri.v[static_cast<std::size_t>((e + 1) % 3)]);

		// Prune: if the foot of the perpendicular from the apex to the edge's line is off the edge,
		// nothing across this edge is in the wedge (Demyen Fig. 4.13-4.14) but the nearer end,
		// which bounds the width when it ends an obstacle edge.
		const bool atFrom = obtuseAt(apexPoint, from, to);
		if (atFrom || obtuseAt(apexPoint, to, from)) {
			const std::uint32_t nearEnd = tri.v[static_cast<std::size_t>(atFrom ? e : (e + 1) % 3)];
			const auto			nearPoint = view.vertex(nearEnd);
			if (lengthBelow(nearPoint - apexPoint, bound.mm)) {
				if (const std::int32_t face = obstacleFaceAtVertex(view, blocked, ti, nearEnd); face != kNoFace) {
					return {floorLength(nearPoint - apexPoint), face};
				}
			}
			return bound;
		}
		// The foot is on the segment here, so its distance is the line distance.
		if (!lineDistanceBelow(apexPoint, from, to, bound.mm)) {
			return bound;
		}
		if (const std::int32_t face = obstacleFaceOfEdge(view, blocked, ti, e); face != kNoFace) {
			return {floorDistancePointToSegment(apexPoint, from, to), face};
		}
		const std::int32_t neighbor = tri.neighbor[static_cast<std::size_t>(e)];
		if (neighbor < 0) {
			return bound; // a blocked face's mesh-boundary edge: impassable on both sides
		}
		if (!firstVisit(neighbor)) {
			return bound;
		}
		const NavTriangle& opposite = view.triangle(neighbor);
		int				   back = -1;
		for (int k = 0; k < 3; ++k) {
			if (opposite.neighbor[static_cast<std::size_t>(k)] == ti) {
				back = k;
				break;
			}
		}
		if (back < 0) {
			return bound; // adjacency inconsistency; bail safely
		}
		Width out = bound;
		out = searchWidth(view, blocked, firstVisit, apexPoint, neighbor, (back + 1) % 3, out);
		out = searchWidth(view, blocked, firstVisit, apexPoint, neighbor, (back + 2) % 3, out);
		return out;
	}

	// The rest of widthAt: what lies across the edge opposite the apex, `width` being what the
	// triangle's own corners allow.
	template <typename Blocked, typename FirstVisit>
	Width acrossBase(const NavView& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t ti, int apex, Width width) {
		const NavTriangle& tri			= view.triangle(ti);
		const int		   oppositeEdge = (apex + 1) % 3;
		const Vec2i64	   apexPoint	= view.vertex(tri.v[static_cast<std::size_t>(apex)]);
		const Vec2i64	   baseStart	= view.vertex(tri.v[static_cast<std::size_t>(oppositeEdge)]);
		const Vec2i64	   baseEnd		= view.vertex(tri.v[static_cast<std::size_t>((apex + 2) % 3)]);
		// An obtuse base angle: the nearer base vertex is the closest obstacle in the wedge, and
		// crossing the opposite edge would leave it.
		if (obtuseAt(apexPoint, baseStart, baseEnd) || obtuseAt(apexPoint, baseEnd, baseStart)) {
			return width;
		}
		if (lineDistanceBelow(apexPoint, baseStart, baseEnd, width.mm)) {
			if (const std::int32_t face = obstacleFaceOfEdge(view, blocked, ti, oppositeEdge); face != kNoFace) {
				return {floorDistancePointToSegment(apexPoint, baseStart, baseEnd), face};
			}
		}
		firstVisit(ti);
		return searchWidth(view, blocked, firstVisit, apexPoint, ti, oppositeEdge, width);
	}

	// Demyen Algorithm 3, CalculateWidth, for the edge pair meeting at apex v[apex]: edges apex
	// (C, A) and (apex+2)%3 (B, C), opposite edge (apex+1)%3 (A, B), with C apexPoint, A baseStart
	// and B baseEnd. A base vertex bounds the
	// width only when it ends an obstacle edge, and an edge's or vertex's obstacle status is read
	// only when it is nearer than the bound, which keeps every read to triangles that come within
	// maxClearanceMm of the apex. A width at or above maxClearanceMm reads kUnconstrainedWidth, set by
	// no face. `view` is what readFrom gives for the apex.
	template <typename View, typename Blocked, typename FirstVisit>
	Width widthFrom(const View& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t ti, int apex, std::int64_t maxClearanceMm) {
		const NavTriangle& tri = view.triangle(ti);
		const int		   oppositeEdge = (apex + 1) % 3;
		const int		   closingEdge = (apex + 2) % 3;
		const auto		   apexPoint = view.vertex(tri.v[static_cast<std::size_t>(apex)]);
		const auto		   baseStart = view.vertex(tri.v[static_cast<std::size_t>(oppositeEdge)]);
		const auto		   baseEnd = view.vertex(tri.v[static_cast<std::size_t>(closingEdge)]);
		auto			   capped = [&](Width width) {
			  return width.mm >= maxClearanceMm ? Width{kUnconstrainedWidth, kNoFace} : width;
		};

		Width width{maxClearanceMm, kNoFace};
		if (lengthBelow(baseStart - apexPoint, width.mm)) {
			if (const std::int32_t face = obstacleFaceAtVertex(view, blocked, ti, tri.v[static_cast<std::size_t>(oppositeEdge)]);
				face != kNoFace) {
				width = {floorLength(baseStart - apexPoint), face};
			}
		}
		if (lengthBelow(baseEnd - apexPoint, width.mm)) {
			if (const std::int32_t face = obstacleFaceAtVertex(view, blocked, ti, tri.v[static_cast<std::size_t>(closingEdge)]);
				face != kNoFace) {
				width = {floorLength(baseEnd - apexPoint), face};
			}
		}
		return capped(acrossBase(view, blocked, firstVisit, ti, apex, width));
	}

	// The same through a resolved view of the whole mesh.
	template <typename View, typename Blocked, typename FirstVisit>
	Width widthAt(const View& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t ti, int apex, std::int64_t maxClearanceMm) {
		return widthFrom(readFrom(view, view.triangle(ti).v[static_cast<std::size_t>(apex)]), blocked, firstVisit, ti, apex, maxClearanceMm);
	}

	// Whether `test(triangle)` holds for a triangle of the fan round vertex `vertex` of ti: a walk one
	// way round and then, when that meets the mesh edge, the other.
	template <typename View, typename Test>
	bool anyAroundVertex(const View& view, std::int32_t ti, std::uint32_t vertex, Test&& test) {
		auto corner = [&](std::int32_t triangle) {
			const NavTriangle& tri = view.triangle(triangle);
			return tri.v[0] == vertex ? 0 : (tri.v[1] == vertex ? 1 : 2);
		};
		FanWalk		 walk;
		std::int32_t triangle = ti;
		do {
			walk.step();
			if (test(triangle)) {
				return true;
			}
			triangle = view.triangle(triangle).neighbor[static_cast<std::size_t>(corner(triangle))];
		} while (triangle >= 0 && triangle != ti);
		if (triangle == ti) {
			return false;
		}
		triangle = view.triangle(ti).neighbor[static_cast<std::size_t>((corner(ti) + 2) % 3)];
		while (triangle >= 0 && triangle != ti) {
			walk.step();
			if (test(triangle)) {
				return true;
			}
			triangle = view.triangle(triangle).neighbor[static_cast<std::size_t>((corner(triangle) + 2) % 3)];
		}
		return false;
	}

	// Whether corner `vertex` of unblocked triangle ti is at least `radius` from every obstacle
	// edge: a walk from ti across the non-obstacle edges that come within `radius` of it, every
	// edge it meets tested on squares. `queue` is the caller's scratch.
	template <typename View, typename Blocked, typename FirstVisit>
	bool clearOfObstacles(
		const View&				   viewIn,
		Blocked&				   blocked,
		FirstVisit&				   firstVisit,
		std::int32_t			   ti,
		std::uint32_t			   vertex,
		std::int64_t			   radius,
		std::vector<std::int32_t>& queue
	) {
		const auto view = readFrom(viewIn, vertex);
		const auto point = view.vertex(vertex);
		queue.clear();
		firstVisit(ti);
		queue.push_back(ti);
		for (std::size_t head = 0; head < queue.size(); ++head) {
			const std::int32_t triangle = queue[head];
			const NavTriangle& tri = view.triangle(triangle);
			for (int e = 0; e < 3; ++e) {
				const auto from = view.vertex(tri.v[static_cast<std::size_t>(e)]);
				const auto to = view.vertex(tri.v[static_cast<std::size_t>((e + 1) % 3)]);
				if (!segmentDistanceBelow(point, from, to, radius)) {
					continue;
				}
				if (isObstacleEdge(view, blocked, triangle, e)) {
					return false;
				}
				const std::int32_t neighbor = tri.neighbor[static_cast<std::size_t>(e)];
				if (neighbor >= 0 && firstVisit(neighbor)) {
					queue.push_back(neighbor);
				}
			}
		}
		return true;
	}

	// The stored widths of one apex (corridorWidthMm). `search` marks as many triangles as the mesh
	// has slots.
	template <typename View>
	CorridorWidths storedWidths(const View& view, WidthSearch& search, std::int32_t ti, int apex, std::int64_t maxClearanceMm) {
		auto restamp = [&search] {
			// A wrapped stamp would match marks left by searches long ago.
			if (++search.stamp == 0) {
				search.visited.zero();
				search.stamp = 1;
			}
		};
		auto firstVisit = [&search](std::int32_t t) {
			std::uint32_t& mark  = search.visited[static_cast<std::size_t>(t)];
			const bool	   fresh = mark != search.stamp;
			mark				 = search.stamp;
			return fresh;
		};
		// The two predicates differ only on wall faces: a search that reads none gives both.
		bool readWall  = false;
		auto everyWall = [&view, &readWall](std::int32_t triangle) {
			const NavTriangle& tri = view.triangle(triangle);
			readWall			   = readWall || tri.faceBlocker > 0;
			return tri.faceBlocker != kNoBlocker;
		};
		const auto fromApex = readFrom(view, view.triangle(ti).v[static_cast<std::size_t>(apex)]);
		restamp();
		const Width allWalls = widthFrom(fromApex, everyWall, firstVisit, ti, apex, maxClearanceMm);
		CorridorWidths		  widths;
		widths.allWalls = allWalls.mm;
		if (allWalls.face == kOutsideMesh) {
			widths.allWallsBlocker = kMeshEdgeBlocker;
		} else if (allWalls.face != kNoFace) {
			const NavTriangle& setter = view.triangle(allWalls.face);
			widths.allWallsBlocker	  = setter.faceBlocker;
			widths.allWallsDoor		  = setter.faceOpening != kNoOpening;
		}
		anyAroundVertex(view, ti, view.triangle(ti).v[static_cast<std::size_t>(apex)], [&](std::int32_t triangle) {
			const NavTriangle& face = view.triangle(triangle);
			if (face.faceBlocker <= 0) {
				return false;
			}
			if (face.faceOpening != kNoOpening || (widths.apexWall != kNoBlocker && widths.apexWall != face.faceBlocker)) {
				widths.apexWall = kMixedWallsBlocker;
				return true;
			}
			widths.apexWall = face.faceBlocker;
			return false;
		});
		widths.commonKnowledge = widths.allWalls;
		if (readWall) {
			// Water and placed obstacles. A path query measures the walls its belief holds.
			auto blocked = [&view](std::int32_t triangle) { return isCommonKnowledgeTerrainFace(view.triangle(triangle)); };
			restamp();
			widths.commonKnowledge = widthFrom(fromApex, blocked, firstVisit, ti, apex, maxClearanceMm).mm;
		}
		return widths;
	}

} // namespace geometry::nav::corridor
