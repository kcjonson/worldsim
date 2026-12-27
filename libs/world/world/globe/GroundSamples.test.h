#pragma once

#include "ChunkGround.h"
#include "GroundChunks.h"

#include <globe/PlaceSamples.test.h>

#include <utility>
#include <vector>

// Planets and chunks for the ground's tests.

namespace world::globe::testing {

	inline std::vector<geometry::globe::Planet> planets() {
		return {
			geometry::globe::Planet(geometry::globe::testing::kEarthRadiusMillimeters / 10),
			geometry::globe::Planet(geometry::globe::testing::kEarthRadiusMillimeters),
			geometry::globe::Planet(geometry::globe::kLargestPlanetRadiusMillimeters),
		};
	}

	// One at the equator, 60 and 80 degrees, 51 km from a pole, and each pole, longitude 180 among them.
	inline std::vector<ChunkName> chunkSamples(const GroundChunks& chunks) {
		const RowLattice& rows = chunks.mesh().rows();
		const auto		  at = [&](double northMeters, double turn) {
			   const auto band = static_cast<std::int32_t>(std::floor(northMeters / static_cast<double>(kBandRows)));
			   return ChunkName{.band = band, .number = static_cast<std::int32_t>(turn * chunks.chunksIn(band))};
		};
		return {
			at(1.0, 0.5),
			at(-1.0, 0.0),
			at(rows.poleMeters() * 2.0 / 3.0, 0.3),
			at(-rows.poleMeters() * 8.0 / 9.0, 0.5),
			at(rows.poleMeters() - 51'000.0, 0.7),
			{.band = chunks.lastBand(), .number = 2},
			{.band = chunks.firstBand(), .number = 0},
		};
	}

	// The water of a chunk's ground, and its biomes where it has a sea, a lake, or a wetland, without the rest of it, which takes
	// most of the time. PlanetWaterChunks.TheWaterAloneIsWhatTheGroundHas has them the same as the whole ground's.
	inline ChunkGround waterAsGround(const GroundChunks& chunks, ChunkName name, ChunkWater water) {
		const MeshWindow  points = chunks.window(name);
		const PointBiomes land(points, points, {Biome::TemperateGrassland});
		return {
			.name = name,
			.points = points,
			.amounts = {},
			.biomes = std::move(water.biomes).value_or(land),
			.edges = {},
			.water = std::move(water.outline),
			.deepWater = {},
			.wadedWater = {}
		};
	}

} // namespace world::globe::testing
