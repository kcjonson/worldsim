#pragma once

#include "GroundAmounts.h"
#include "GroundChunks.h"
#include "GroundEdges.h"

#include <globe/WaterOutline.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// The ground of one chunk, from the planet and the place alone (docs/technical/world-coordinates.md section 2). A chunk needs
// nothing of its neighbours, and where the two meet they hold the same points, amounts, and corners, to the last bit.

namespace world::globe {

	// Rivers and ponds with any ground this near a chunk have to be there when it is made.
	inline constexpr double kChunkWaterMeters = 20.0;

	struct ChunkGround {
		ChunkName  name;
		MeshWindow points; // the chunk's own, its borders and corners included

		// kGroundSurfaces.size() bytes for each point, in the order of `points`. See amountOf.
		std::vector<std::uint8_t> amounts;

		// Under water too.
		GroundEdges edges;

		// Its `shoresBeyond` is empty: for those, a chunk would have to look 20 m further.
		geometry::globe::WaterOutline water;

		std::int64_t noiseSamples = 0;

		std::size_t bytes() const;
	};

	struct ChunkGroundArgs {
		const GroundChunks&							  chunks;
		const worldgen::globe::PlanetBiomes&		  planet;
		std::span<const geometry::globe::GroundPatch> water; // rivers and ponds, whole, in any order; more changes nothing
		ChunkName									  name;
	};
	ChunkGround makeChunkGround(const ChunkGroundArgs& args);

	// The same, worked out over any window with the chunk and kGroundEdgeMeters round it. A larger one changes nothing.
	ChunkGround makeChunkGround(const ChunkGroundArgs& args, const MeshWindow& window);

} // namespace world::globe
