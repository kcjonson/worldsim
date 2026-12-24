#pragma once

// A world point as log text: its chunk's band and number, then the metres in the chunk's own frame.

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdio>
#include <string>

namespace ecs {

	[[nodiscard]] inline std::string pointText(world::WorldPoint point) {
		const glm::dvec2 inChunk = world::Frame::at(point).metersExact(point);
		char			 text[96];
		std::snprintf(text, sizeof(text), "chunk %s + (%.2f, %.2f)", world::chunkText(point.chunk()).c_str(), inChunk.x, inChunk.y);
		return text;
	}

} // namespace ecs
