#pragma once

// The Demyen-Buro corridor width search, shared by the stored widths (storedWidths, against
// common-knowledge obstacles and against every wall) and a path query's (PathSearch.h, against
// what its belief blocks). One algorithm, its obstacle predicate a template parameter so it
// inlines. Internal to geometry: only the meshes and the path queries include it.
//
// It reads a mesh through a View: triangle(t), and vertex(v) as a point to measure from. On the planet readFrom puts a flat
// frame at the apex and vertex(v) gives millimetres in it, as doubles (globe/ApexView.h). acrossBase, the way on past the
// triangle's own corners, and the measures come with the view too, and are found by the type of it and of its points.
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

#include "../core/IterationCap.h"
#include "NavMesh.h"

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

	// Whether a width through a view is the nearest obstacle in the wedge whatever the predicate leaves out, which Demyen's
	// search doesn't promise.
	template <typename View>
	inline constexpr bool kFindsNearest = false;

	// The stored widths of one apex. `search` marks as many triangles as the mesh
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
		// On open ground every way into a wall crosses its edge. So where the nearest of all is no wall, it is the nearest
		// without the walls too. From inside something blocked, a wall can hide the edge of what it stands on.
		const bool nearestIsShared = kFindsNearest<View> && view.triangle(ti).faceBlocker == kNoBlocker &&
									 (allWalls.face < 0 || view.triangle(allWalls.face).faceBlocker < 0);
		if (readWall && !nearestIsShared) {
			// Water and placed obstacles. A path query measures the walls its belief holds.
			auto blocked = [&view](std::int32_t triangle) { return isCommonKnowledgeTerrainFace(view.triangle(triangle)); };
			restamp();
			widths.commonKnowledge = widthFrom(fromApex, blocked, firstVisit, ti, apex, maxClearanceMm).mm;
		}
		return widths;
	}

} // namespace geometry::nav::corridor
