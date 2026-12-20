#pragma once

// What drawing holds for one chunk, for the chunks view (ChunkMemoryJson.h).

#include <cstddef>

namespace world_sim {

	/// Its textures and baked mesh on the GPU, and on the CPU the baked mesh waiting for its upload, its groundcover
	/// instance lists, and the depth gather's sorted statics; and whether the last frame shaded its ground.
	struct ChunkDrawMemory {
		size_t textureGpu = 0;
		size_t bakedGpu = 0;
		size_t bakedPending = 0;
		size_t groundcover = 0;
		size_t depthStatics = 0;
		bool   drawn = false;

		[[nodiscard]] size_t cpu() const { return bakedPending + groundcover + depthStatics; }
		[[nodiscard]] size_t gpu() const { return textureGpu + bakedGpu; }
	};

} // namespace world_sim
