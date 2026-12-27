#pragma once

#include "KindMesh.h"

#include <globe/ApexView.h>

// Room to pass in a mesh with two kinds of ground: globe/ApexView.h for KindView, and nav/CorridorWidth.h's storedWidths with
// the kinds in it.

namespace geometry::globe {

	class KindApex {
	  public:
		KindApex(const KindView& mesh, std::uint32_t apex)
			: mesh(mesh),
			  frame(mesh.mesh->globe(), mesh.vertex(apex)) {}

		const nav::NavTriangle& triangle(std::int32_t id) const { return mesh.triangle(id); }
		bool					isDetailed(std::int32_t id) const { return mesh.isDetailed(id); }

		PlainVector2 vertex(std::uint32_t id) const {
			Known& known = met[id % met.size()];
			if (known.id != id) {
				known = {id, PlainVector2(frame.toMeters(mesh.vertex(id))) * static_cast<double>(kMillimetersPerMeter)};
			}
			return known.at;
		}

	  private:
		struct Known {
			std::uint32_t id = std::numeric_limits<std::uint32_t>::max();
			PlainVector2  at{};
		};

		const KindView&				  mesh;
		Frame						  frame;
		mutable std::array<Known, 32> met; // a search asks for the same few corners again and again
	};

	// An KindApex that is already there, for measuring every width at one corner in the same frame.
	struct KindAtApex {
		const KindApex& apex;

		const nav::NavTriangle& triangle(std::int32_t id) const { return apex.triangle(id); }
		bool					isDetailed(std::int32_t id) const { return apex.isDetailed(id); }
		PlainVector2			vertex(std::uint32_t id) const { return apex.vertex(id); }
	};

	template <typename View, typename Blocked, typename FirstVisit>
		requires(std::same_as<View, KindApex> || std::same_as<View, KindAtApex>)
	nav::corridor::Width
	acrossBase(const View& view, Blocked& blocked, FirstVisit& firstVisit, std::int32_t triangle, int apex, nav::corridor::Width width) {
		const auto vertexOf = [&view](std::int32_t of, int at) {
			return view.triangle(of).v[static_cast<std::size_t>(at % 3)];
		};
		const std::uint32_t own = vertexOf(triangle, apex);
		const PlainVector2	right = unitOf(view.vertex(vertexOf(triangle, apex + 1)));
		const PlainVector2	left = unitOf(view.vertex(vertexOf(triangle, apex + 2)));
		auto				nearest = static_cast<double>(width.mm);

		// Obstacles that share a corner are equally near, and which is met first is chance: the one with the lowest blocker.
		const auto faceAtCorner = [&](std::int32_t from, std::uint32_t corner) {
			std::int32_t found = nav::corridor::kOutsideMesh;
			const auto	 name = [&view](std::int32_t face) {
				  return std::pair(view.triangle(face).faceBlocker, view.triangle(face).faceOpening);
			};
			nav::corridor::anyAroundVertex(view, from, corner, [&](std::int32_t face) {
				if (blocked(face) && (found < 0 || name(face) < name(found))) {
					found = face;
				}
				return false;
			});
			return found;
		};
		const auto enter = [&](const auto& self, std::int32_t from, int edge) -> void {
			const NearestOnLine at =
				nearestBetweenSides(right, left, view.vertex(vertexOf(from, edge)), view.vertex(vertexOf(from, edge + 1)));
			if (at.distance >= nearest) {
				return;
			}
			if (const std::int32_t face = nav::corridor::obstacleFaceOfEdge(view, blocked, from, edge); face != nav::corridor::kNoFace) {
				nearest = at.distance;
				width = {static_cast<std::int64_t>(nearest), at.end < 0 ? face : faceAtCorner(from, vertexOf(from, edge + at.end))};
				return;
			}
			const std::int32_t next = view.triangle(from).neighbor[static_cast<std::size_t>(edge)];
			if (next < 0 || !firstVisit(next)) {
				return;
			}
			for (int other = 0; other < 3; ++other) {
				// Round a corner of open ground the way leads back to the apex, whose own edges are no gap.
				const bool atApex = vertexOf(next, other) == own || vertexOf(next, other + 1) == own;
				if (!atApex && view.triangle(next).neighbor[static_cast<std::size_t>(other)] != from) {
					self(self, next, other);
				}
			}
		};
		firstVisit(triangle);
		enter(enter, triangle, (apex + 1) % 3);
		return width;
	}

	// corridor's searches find this by the type of their view.
	inline KindApex readFrom(const KindView& mesh, std::uint32_t apex) {
		return {mesh, apex};
	}
	inline KindAtApex readFrom(const KindAtApex& view, std::uint32_t /*apex*/) {
		return view;
	}

	// nav::corridor::storedWidths.
	inline nav::CorridorWidths
	kindWidths(const KindAtApex& view, nav::WidthSearch& search, std::int32_t ti, int apex, std::int64_t maxClearanceMm) {
		using namespace nav;
		using namespace nav::corridor;
		// Sparse ground is in the way of whoever is on detailed ground and may not leave it.
		const bool kindsMatter = view.isDetailed(ti);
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
		auto everyWall = [&view, &readWall, kindsMatter](std::int32_t triangle) {
			const NavTriangle& tri = view.triangle(triangle);
			const bool		   isSparse = kindsMatter && !view.isDetailed(triangle);
			readWall = readWall || tri.faceBlocker > 0 || isSparse;
			return tri.faceBlocker != kNoBlocker || isSparse;
		};
		restamp();
		const Width allWalls = widthFrom(view, everyWall, firstVisit, ti, apex, maxClearanceMm);
		CorridorWidths		  widths;
		widths.allWalls = allWalls.mm;
		if (allWalls.face == kOutsideMesh) {
			widths.allWallsBlocker = kMeshEdgeBlocker;
		} else if (allWalls.face != kNoFace) {
			const NavTriangle& setter = view.triangle(allWalls.face);
			const bool isSparse = kindsMatter && !view.isDetailed(allWalls.face);
			widths.allWallsBlocker	  = isSparse ? kSparseGroundBlocker : setter.faceBlocker;
			widths.allWallsDoor		  = !isSparse && setter.faceOpening != kNoOpening;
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
		const bool nearestIsShared = view.triangle(ti).faceBlocker == kNoBlocker &&
									 (allWalls.face < 0 || widths.allWallsBlocker < 0);
		if (readWall && !nearestIsShared) {
			// Water and placed obstacles. A path query measures the walls its belief holds.
			auto blocked = [&view](std::int32_t triangle) { return isCommonKnowledgeTerrainFace(view.triangle(triangle)); };
			restamp();
			widths.commonKnowledge = widthFrom(view, blocked, firstVisit, ti, apex, maxClearanceMm).mm;
		}
		return widths;
	}

} // namespace geometry::globe
