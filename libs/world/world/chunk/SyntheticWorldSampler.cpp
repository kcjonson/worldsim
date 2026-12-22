#include "world/chunk/SyntheticWorldSampler.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace world {

	namespace {
		constexpr float kGroundElevationM = 1.0F;
	} // namespace

	SyntheticWorldSampler::SyntheticWorldSampler(uint64_t worldSeed, SyntheticMap syntheticMap)
		: IWorldSampler(WorldGrid::active()),
		  seed(worldSeed),
		  map(std::move(syntheticMap)) {
		if (map.pond.has_value()) {
			constexpr int kRimSamples = 720;
			double		  widestRim = 0.0;
			for (int i = 0; i < kRimSamples; ++i) {
				const double theta = 2.0 * std::numbers::pi * i / kRimSamples;
				widestRim = std::max(widestRim, worldgen::PondNetwork2D::rimRadiusAt(*map.pond, theta));
			}
			// The gather margin every world sampler uses (ChunkSampleResult.h), widened by the pond's
			// footprint; one more meter covers the rim between samples.
			pondReachM = kRiverGatherMarginM + widestRim + 1.0;
		}
	}

	ChunkSampleResult SyntheticWorldSampler::sampleChunk(ChunkCoordinate coord) const {
		ChunkSampleResult result = makeUniformChunkSampleResult(BiomeWeights::single(map.biome), kGroundElevationM);
		result.hydrologyChunk = coord;
		if (map.pond.has_value()) {
			const auto		 chunkMeters = static_cast<double>(kChunkSize);
			const double	 widthMeters = static_cast<double>(grid().columnsAround()) * chunkMeters;
			const glm::dvec2 origin = sheetMeters({coord});
			// The pond's centre from the chunk's corner, east the short way round.
			double east = std::fmod(map.pond->cx - origin.x, widthMeters);
			if (east < -widthMeters / 2.0) {
				east += widthMeters;
			} else if (east >= widthMeters / 2.0) {
				east -= widthMeters;
			}
			const double south = map.pond->cy - origin.y;
			const double dx = east - std::clamp(east, 0.0, chunkMeters);
			const double dy = south - std::clamp(south, 0.0, chunkMeters);
			if (dx * dx + dy * dy <= pondReachM * pondReachM) {
				worldgen::PondNetwork2D::Pond inChunk = *map.pond;
				inChunk.cx = east;
				inChunk.cy = south;
				result.pondBlobs.push_back(inChunk);
			}
		}
		return result;
	}

} // namespace world
