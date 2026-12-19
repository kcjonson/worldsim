#include "GeneratedWorldSampler.h"

#include <worldgen/sampling/GatherFrame.h>

#include <cstdint>

namespace world {

	GeneratedWorldSampler::GeneratedWorldSampler(std::shared_ptr<const worldgen::GeneratedWorld> world,
	                                             double landingLatDeg, double landingLonDeg, WorldGrid sheet)
		: IWorldSampler(sheet),
		  sampler(world, sheet.sheetMapping(world->derived.planetRadiusMeters, landingLatDeg, landingLonDeg)) {
		const worldgen::SheetMapping mapping =
			sheet.sheetMapping(world->derived.planetRadiusMeters, landingLatDeg, landingLonDeg);
		// Build the river network only when the world carries drainage data, so
		// older saves (pre-hydrology) degrade to no rivers rather than asserting.
		// Must match RiverNetwork2D's constructor contract (it reads elevation and
		// flags too), or this guard would let through a world that then asserts.
		constexpr uint32_t kRiverFields =
			static_cast<uint32_t>(worldgen::WorldField::Elevation) |
			static_cast<uint32_t>(worldgen::WorldField::Flags) |
			static_cast<uint32_t>(worldgen::WorldField::FlowAccum) |
			static_cast<uint32_t>(worldgen::WorldField::Downhill);
		if ((world->validFields & kRiverFields) == kRiverFields) {
			riverNetwork.emplace(world, mapping);
		}

		// Ponds additionally need precipitation + biome to weight placement.
		constexpr uint32_t kPondFields =
			kRiverFields |
			static_cast<uint32_t>(worldgen::WorldField::Precipitation) |
			static_cast<uint32_t>(worldgen::WorldField::Biome);
		if ((world->validFields & kPondFields) == kPondFields) {
			pondNetwork.emplace(world, mapping);
		}
	}

	ChunkSampleResult GeneratedWorldSampler::sampleChunk(ChunkCoordinate coord) const {
		ChunkSampleResult result;

		const std::array<ChunkPlace, 4> corners = chunkCornerPlaces(coord);
		for (size_t i = 0; i < corners.size(); ++i) {
			result.cornerBiomes[i] = sampleBiomeAt(corners[i]);
		}
		for (size_t i = 0; i < corners.size(); ++i) {
			result.cornerElevations[i] = sampleElevation(corners[i]);
		}

		fillNeighborhoodCorners(result, coord,
		                         [this](const ChunkPlace& p) { return sampleBiomeAt(p); },
		                         [this](const ChunkPlace& p) { return sampleElevation(p); });

		// Gather any river channels and ponds touching this chunk, padded by
		// kRiverGatherMarginM beyond the chunk square (see its comment). On a sheet
		// that wraps they are gathered in the chunk's own frame; the landing-laid
		// sheet gathers them in its own meters, chunk (0, 0)'s frame, as it always has.
		if (riverNetwork || pondNetwork) {
			result.hydrologyGrid = grid();
			result.hydrologyChunk = grid().wraps() ? coord : ChunkCoordinate{Sheet::Main, 0, 0};
			const worldgen::GatherFrame frame{
				static_cast<int64_t>(result.hydrologyChunk.column()) * kChunkSize,
				static_cast<int64_t>(result.hydrologyChunk.row()) * kChunkSize
			};
			const glm::dvec2 origin = result.hydrologyMeters({coord});
			const double minX = origin.x - kRiverGatherMarginM;
			const double minY = origin.y - kRiverGatherMarginM;
			const double maxX = origin.x +
			                    static_cast<double>(kChunkSize) * static_cast<double>(kTileSize) + kRiverGatherMarginM;
			const double maxY = origin.y +
			                    static_cast<double>(kChunkSize) * static_cast<double>(kTileSize) + kRiverGatherMarginM;
			if (riverNetwork) riverNetwork->gatherSegments(minX, minY, maxX, maxY, result.riverSegments, frame);
			if (pondNetwork) pondNetwork->gatherPonds(minX, minY, maxX, maxY, result.pondBlobs, frame);
		}

		return result;
	}

	float GeneratedWorldSampler::sampleElevation(const ChunkPlace& place) const {
		const glm::dvec2 meters = sheetMeters(place);
		return sampler.elevationAt(meters.x, meters.y);
	}

	BiomeWeights GeneratedWorldSampler::sampleBiomeAt(const ChunkPlace& place) const {
		const glm::dvec2 meters = sheetMeters(place);
		auto sample = sampler.sampleAt(meters.x, meters.y);
		BiomeWeights weights;
		for (uint32_t i = 0; i < sample.weightCount; ++i)
			weights.set(sample.weights[i].biome, sample.weights[i].weight);
		weights.normalize();
		return weights;
	}

} // namespace world
