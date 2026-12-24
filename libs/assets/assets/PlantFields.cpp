#include "PlantFields.h"

namespace assets {

	namespace {
		constexpr uint64_t kAgeFieldSalt = 0xA6EF1E1D5EEDULL;
	}

	PlantFields::PlantFields(const world::WorldGrid& worldGrid, uint64_t worldSeed)
		: grid(worldGrid),
		  groves(worldGrid, worldSeed),
		  ages(worldGrid.lattice(kAgeFeatureMeters, world::grove::kClosingMultiple)),
		  ageSeed(worldSeed ^ kAgeFieldSalt) {}

	PlantFields::Stand PlantFields::standAt(world::WorldPoint point) const {
		const world::WorldGrid::NoiseSpot spot = grid.noiseSpot(point);
		const float						  grove = groves.groveValue(spot.x, spot.y);
		return {.grove = grove, .spawnScale = groves.spawnScale(grove, spot.x, spot.y)};
	}

	float PlantFields::grove(world::WorldCell cell, world::CellSize cellSize) const {
		const world::WorldGrid::NoiseSpot spot = grid.noiseSpot(cell, cellSize);
		return groves.groveValue(spot.x, spot.y);
	}

	float PlantFields::age(world::WorldCell cell, world::CellSize cellSize) const {
		const world::WorldGrid::NoiseSpot spot = grid.noiseSpot(cell, cellSize);
		return world::grove::warpedNoise(ages, spot.x, spot.y, ageSeed);
	}

} // namespace assets
