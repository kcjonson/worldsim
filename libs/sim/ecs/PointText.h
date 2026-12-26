#pragma once

// A world point as log text: its chunk's band and number, then the metres from its middle.

#include <world/coordinates/WorldPoint.h>

#include <cstdio>
#include <string>

namespace ecs {

	[[nodiscard]] inline std::string pointText(world::WorldPoint point) {
		if (!point.isSomewhere()) {
			return "nowhere";
		}
		const glm::dvec2 inChunk = point.metersFromMiddle();
		char			 text[96];
		std::snprintf(text, sizeof(text), "chunk %s + (%.2f, %.2f)", world::chunkText(point.chunk()).c_str(), inChunk.x, inChunk.y);
		return text;
	}

} // namespace ecs
