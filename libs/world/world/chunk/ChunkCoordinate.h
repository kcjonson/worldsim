#pragma once

#include "world/globe/ChunkName.h"

#include <string>

namespace world {

	using ChunkCoordinate = globe::ChunkName;

	// "4603,3752": the chunk's band and number.
	inline std::string chunkText(ChunkCoordinate chunk) {
		return std::to_string(chunk.band) + "," + std::to_string(chunk.number);
	}

} // namespace world
