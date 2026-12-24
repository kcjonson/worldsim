#pragma once

// A world point as log text: its chunk, then the metres east and south of the chunk's north-west corner.

#include <world/coordinates/WorldPoint.h>

#include <cstdio>
#include <string>

namespace ecs {

	[[nodiscard]] inline std::string pointText(world::WorldPoint point) {
		const world::ChunkCoordinate chunk = point.chunk();
		const glm::dvec2			 inChunk = point.metersInChunk();
		char						 text[96];
		std::snprintf(text, sizeof(text), "chunk (%d, %d) + (%.2f, %.2f)", chunk.column(), chunk.row(), inChunk.x, inChunk.y);
		return text;
	}

} // namespace ecs
