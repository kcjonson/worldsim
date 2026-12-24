#pragma once

#include "GroundAmounts.h"
#include "GroundChunks.h"

#include <globe/Place.h>

#include <span>
#include <vector>

namespace world::globe {

	// How far past its chunk a window has to go for the edges inside the chunk to be right: the crossings either side that a
	// curve bends to, and the slopes at the points those lie between.
	inline constexpr std::int64_t kGroundEdgeMeters = 6;

	// A line between two grounds. `left` and `right` are their numbers in kGroundSurfaces, the higher on the left, seen from
	// above.
	struct GroundEdge {
		geometry::globe::Place from{0, 0, 0};
		geometry::globe::Place to{0, 0, 0};
		std::uint8_t		   left = 0;
		std::uint8_t		   right = 0;

		auto operator<=>(const GroundEdge&) const = default;
	};

	// The edges inside a chunk, smoothed and thinned, sorted. A line always has a corner where it goes on into another chunk,
	// and that corner is the other's too. Thinning can't drop it, as each chunk thins only its own part, where the line ends
	// there. So nothing of a neighbour's is needed.
	struct GroundEdgesArgs {
		const GroundChunks& chunks;
		ChunkName			name;
		const MeshWindow&	window;
		const GroundCover&	cover; // of the same window
	};
	std::vector<GroundEdge> groundEdges(const GroundEdgesArgs& args);

} // namespace world::globe
