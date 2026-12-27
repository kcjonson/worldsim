#pragma once

#include "KindMesh.h"

#include <globe/Place.h>

#include <cstdint>
#include <string>
#include <vector>

namespace prototype {

	struct Walk {
		std::string fault;		   // it touches something solid or leaves the ground its walker may use; the first of them
		double		nearestMeters; // to anything solid, or the walker's radius if nothing is nearer
		// The game's search pulls bends in along the edges it crosses, so a way round a corner can come nearer to it than the
		// walker's radius (PathSearch.h, CLEARANCE CAVEAT), by an amount that hangs on how the ground happens to be divided.
		bool isTight = false;
	};

	// A disc's way over a mesh by plain distances and none of the game's own widths.
	Walk walkOver(
		const geometry::globe::KindMesh& mesh, const std::vector<geometry::globe::Place>& waypoints, std::int64_t radiusMillimeters,
		bool keepsToDetailed
	);

} // namespace prototype
