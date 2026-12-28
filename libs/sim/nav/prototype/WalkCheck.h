#pragma once

#include "KindMesh.h"

#include <globe/Place.h>

#include <glm/vec2.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace prototype {

	// Where a way goes between two outlines, or two pieces of water's edge, that are nearer to each other than its walker is wide.
	struct Gap {
		geometry::globe::Place one;
		geometry::globe::Place other;
		geometry::globe::Place spot; // where the way crosses the line between them
		double				   meters = 0.0;
		double				   metersFromEnd = 0.0; // of the way, the nearer
		std::size_t			   leg = 0;
		int					   waters = 0; // how many of the two are
		// What they are, the lesser first: a solid's corners, or the ends of one stretch of water's edge.
		std::array<std::vector<geometry::globe::Place>, 2> between;
	};

	struct Walk {
		std::vector<Gap> gaps; // walkOverBoth's alone
		std::string fault;		   // it touches something solid or leaves the ground its walker may use; the first of them
		double		nearestMeters; // to anything solid, or the walker's radius if nothing is nearer
		// The game's search pulls bends in along the edges it crosses, so a way round a corner can come nearer to it than the
		// walker's radius (PathSearch.h, CLEARANCE CAVEAT), by an amount that hangs on how the ground happens to be divided.
		bool isTight = false;
	};

	// Between a line and a ring, or nothing where the line touches it or is inside.
	double metersBetween(const glm::dvec2& from, const glm::dvec2& to, const std::vector<glm::dvec2>& ring);

	// A disc's way over a mesh by plain distances and none of the game's own widths.
	Walk walkOver(
		const geometry::globe::KindMesh& mesh, const std::vector<geometry::globe::Place>& waypoints, std::int64_t radiusMillimeters,
		bool keepsToDetailed
	);

	// Every gap a way goes through, by plain distances alone: nothing is let off by how near an end it is, but for a centimetre. Water
	// is what the triangles of either mesh are blocked by it. Two gaps are the same one if they are `between` the same two things.
	std::vector<Gap> gapsOn(
		const geometry::globe::KindMesh& sparse, const geometry::globe::KindMesh& detailed,
		const std::vector<const geometry::globe::NavOutline*>& solids, const std::vector<geometry::globe::Place>& waypoints,
		std::int64_t radiusMillimeters
	);

	// The same over ground that is in two meshes, for a walker who may use both. `solids` are the outlines near the walk by
	// something other than the variant (KnownSolids.h): nothing in its meshes tells of one that sticks out over the sparse one.
	// Off detailed ground he keeps his whole radius from every one of them, or within his width of an end of his way as much as he
	// has there, if that is less. There is no corner to cut there. A wall counts only there: detailed ground knows itself where its
	// doors are.
	Walk walkOverBoth(
		const geometry::globe::KindMesh& sparse, const geometry::globe::KindMesh& detailed,
		const std::vector<const geometry::globe::NavOutline*>& solids, const std::vector<geometry::globe::Place>& waypoints,
		std::int64_t radiusMillimeters
	);

} // namespace prototype
