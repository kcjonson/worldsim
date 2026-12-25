#pragma once

#include "NavMesh.h"
#include "PathQuery.h"

#include "../core/Vec2i64.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

// A nav mesh on a plane, built whole from its outlines in one go. The game's mesh is on the round planet and grows by
// patches (globe/PatchableMesh.h); this one is for tests, to try the path search where every length can be worked out by
// hand and to compare the planet's with. It is in the library geometry-test-support.
//
// The outlines are arranged, the whole arrangement is triangulated at once with every edge of it fixed, and each face is
// tagged by which outlines hold it. Ground inside a wall or water is kept, so a belief that hasn't seen a wall can cross it.

namespace geometry::nav {

	struct NavMeshInput {
		std::vector<NavInputPolygon> polygons;
		std::vector<DoorPortal>		 doors;
	};

	struct NavMesh {
		std::vector<Vec2i64>	 vertices;
		std::vector<NavTriangle> triangles;
		// Each input ring's NavInputPolygon::blockerGroup, keyed by its provenanceId.
		std::unordered_map<std::int64_t, std::vector<std::int64_t>> blockerGroups;
		// Taken when the mesh is made; a copy carries its source's along with its content.
		// A caller that edits a built mesh in place takes a fresh one.
		std::uint64_t generation = nextMeshGeneration();
	};

	NavMesh buildNavMesh(const NavMeshInput& input);

	// Triangle containing p (edges and corners count as inside), and of several the one whose sorted corners come first;
	// -1 if p is outside every triangle.
	std::int32_t locateTriangle(const NavMesh& mesh, const Vec2i64& p);

	// The mesh as path queries and width searches read it, for as long as it isn't edited.
	struct NavView : TriangleTable {
		using Point = Vec2i64;

		const NavMesh* mesh = nullptr;

		const Vec2i64&		  vertex(std::uint32_t v) const { return mesh->vertices[v]; }
		const NavView&		  resolved() const { return *this; }
		std::int32_t		  locate(const Vec2i64& p) const { return locateTriangle(*mesh, p); }
		const MeshComponents* components() const { return nullptr; }
		bool				  widthsCurrent() const { return true; }
		std::uint64_t		  epoch() const { return mesh->generation; }
		const std::vector<std::int64_t>* blockerGroup(std::int64_t tag) const {
			const auto found = mesh->blockerGroups.find(tag);
			return found != mesh->blockerGroups.end() ? &found->second : nullptr;
		}
	};

	NavView navView(const NavMesh& mesh);

	using PathResult = PathResultOn<Vec2i64>;
	using SearchArgs = SearchArgsOn<Vec2i64>;

	extern template class PathSearch<NavView>;
	using SearchState = PathSearch<NavView>;

	// As globe/PathQuery.h's.
	std::int32_t standingTriangle(const NavView& mesh, const Vec2i64& p, const BeliefFilter& belief = {});
	PathResult pathThrough(const NavView& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief = {}, const PathLimits& limits = {});
	PathResult pathThrough(const NavMesh& mesh, const Vec2i64& start, const Vec2i64& goal, std::int64_t agentRadiusMm,
						   const BeliefFilter& belief = {}, const PathLimits& limits = {});

} // namespace geometry::nav
