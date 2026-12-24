#pragma once

#include "GroundChunks.h"

#include <globe/Place.h>

#include <glm/vec2.hpp>

#include <span>
#include <vector>

namespace world::globe {

	struct ChunkNear {
		ChunkName name;
		double	  meters = 0.0;			  // from the outline, 0 for a chunk that has any of its inside
		double	  metersFromMiddle = 0.0; // of the outline
		bool	  isAhead = false;		  // within reach of where it is going
	};

	// Where an outline goes from here, x east and y south at its middle, and how far to each side of all it passes over.
	struct GroundAhead {
		glm::dvec2 meters{0.0};
		double	   marginMeters = 0.0;
	};

	// Every chunk with ground within `meters` of an outline or inside it, or ahead of it, the nearest to its middle first. The
	// outline is one place, the two ends of a line, or the corners of a shape that doesn't cross itself, all within a
	// sixteenth of the way round the planet of each other. Distances are never too long, so none that belongs is left out.
	// They are up to kChunksNearSlackMeters short, and those from a wide outline a little more: by a hundredth for one that
	// reaches a sixtieth of the way round to each side of its middle. So a chunk that barely misses may be there.
	//
	// It goes from chunk to neighbour, so a pole, longitude 0, and a chunk with many neighbours are nothing special to it.
	inline constexpr double kChunksNearSlackMeters = 2.0;
	std::vector<ChunkNear>
	chunksNear(const GroundChunks& chunks, std::span<const geometry::globe::Place> outline, double meters, const GroundAhead& ahead = {});

} // namespace world::globe
