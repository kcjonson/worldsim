#pragma once

#include "GroundAmounts.h"
#include "GroundChunks.h"
#include "GroundEdges.h"
#include "PointBiomes.h"

#include <globe/WaterOutline.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The ground of one chunk, from the planet and the place alone (docs/technical/world-coordinates.md section 2). A chunk needs
// nothing of its neighbours, and where the two meet they hold the same points, amounts, and corners, to the last bit.

namespace world::globe {

	// Rivers and ponds with any ground this near a chunk have to be there when it is made.
	inline constexpr double kChunkWaterMeters = 20.0;

	inline constexpr std::int64_t kShoresBeyondMeters = 7;

	// How far past a chunk's border it knows the biomes. The next chunk's plants are chosen by them, and those that a
	// relationship or a spacing reaches have a say in what grows here: the farthest is 18 m, from one BigRock to another. Where
	// it reaches a plant that clumps, the clump's own biome is read up to sqrt(2) times its radius further, and that comes to
	// 7.2 m at most. PlantPlacement works out by itself the biomes that lie further.
	inline constexpr std::int64_t kBiomesBeyondMeters = 20;

	// Past those, as how far a point is from the sea goes by the points round it.
	inline constexpr std::int64_t kSlopeBeyondMeters = 2;

	struct ChunkGround {
		ChunkName  name;
		MeshWindow points; // the chunk's own, its borders and corners included

		// kGroundSurfaces.size() bytes for each point, in the order of `points`. See amountOf.
		std::vector<std::uint8_t> amounts;

		// The biome at each of its points, and at those within kBiomesBeyondMeters past the border, where it is what the
		// neighbour has. See BiomeRegions::biomes.
		PointBiomes biomes;

		// Under water too.
		GroundEdges edges;

		// Its `shoresBeyond` are the shores within kShoresBeyondMeters past the border, for the distance to them. They may be
		// kShoreToleranceMeters off what the neighbour has, as the chunk doesn't look the 20 m further that thinning them does.
		geometry::globe::WaterOutline water;

		// The same water told apart, for who walks there, where some of the chunk's can be waded. Where none can, both are
		// empty and all of `water` is in the way.
		geometry::globe::WaterOutline deepWater;
		geometry::globe::WaterOutline wadedWater;

		std::int64_t noiseSamples = 0;

		std::size_t bytes() const;
	};

	struct ChunkGroundArgs {
		const GroundChunks&							  chunks;
		const worldgen::globe::PlanetBiomes&		  planet;
		std::span<const geometry::globe::GroundPatch> water; // rivers and ponds, whole, in any order; more changes nothing
		ChunkName									  name;
		std::span<const geometry::globe::GroundPatch> wadedWater{}; // more of the same, that a walker gets through
	};
	ChunkGround makeChunkGround(const ChunkGroundArgs& args);

	// The water a chunk's ground has, for who needs nothing else of it. It takes a tenth of the time or less where there is no
	// sea, lake, or wetland.
	struct ChunkWater {
		geometry::globe::WaterOutline outline; // as ChunkGround::water

		// Those of the ground, up to kGroundEdgeMeters past its border. Empty where the chunk has no sea, lake, or wetland.
		std::optional<PointBiomes> biomes;
	};
	ChunkWater makeChunkWater(const ChunkGroundArgs& args);

	// The same ground, worked out over any window with the chunk, kBiomesBeyondMeters, and kSlopeBeyondMeters round it. A larger one
	// changes nothing.
	ChunkGround makeChunkGround(const ChunkGroundArgs& args, const MeshWindow& window);

} // namespace world::globe
