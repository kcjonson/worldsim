#include "world/planet/PlanetLocator.h"

#include "world/chunk/ChunkCoordinate.h"

#include <cmath>
#include <cstdint>
#include <utility>

namespace world {

	PlanetLocator::PlanetLocator(worldgen::SheetMapping sheetMapping)
		: mapping(std::move(sheetMapping)) {}

	worldgen::LatLon PlanetLocator::latLonAt(WorldPoint point) const {
		// The short way round from the sheet's zero; the mapping takes longitude past the seam back into range.
		const glm::dvec2 fromZero = offsetExact(WorldPoint::fromMillimeters(Sheet::Main, {0, 0}), point);
		return mapping.toLatLon(fromZero.x, fromZero.y);
	}

	WorldPoint pointAt(const WorldGrid& grid, double planetRadiusMeters, worldgen::LatLon place) {
		const worldgen::WorldPos2d at = grid.sheetMapping(planetRadiusMeters).toSheet(place);
		const double			   column = std::floor(at.x / kChunkSize);
		const double			   row = std::floor(at.y / kChunkSize);
		const ChunkCoordinate	   chunk(Sheet::Main, static_cast<std::int32_t>(column), static_cast<std::int32_t>(row));
		return WorldPoint::fromCorner(grid, chunk, {at.x - column * kChunkSize, at.y - row * kChunkSize});
	}

} // namespace world
