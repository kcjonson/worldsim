#include "world/planet/PlanetLocator.h"

#include "world/chunk/ChunkCoordinate.h"

#include <cmath>
#include <cstdint>
#include <utility>

namespace world {

	PlanetLocator::PlanetLocator(worldgen::SheetMapping mainSheet)
		: main(mainSheet),
		  northCap(mainSheet.northCap()),
		  southCap(mainSheet.southCap()) {}

	worldgen::LatLon PlanetLocator::latLonAt(WorldPoint point) const {
		// The short way round from the sheet's zero; the mapping takes longitude past the seam back into range.
		const glm::dvec2			  fromZero = offsetExact(WorldPoint(ChunkCoordinate(point.sheet(), 0, 0), glm::dvec2(0.0)), point);
		const worldgen::SheetMapping& mapping = point.sheet() == Sheet::Main ? main : point.sheet() == Sheet::North ? northCap : southCap;
		return mapping.toLatLon(fromZero.x, fromZero.y);
	}

	WorldPoint pointAt(const WorldGrid& grid, double planetRadiusMeters, worldgen::LatLon place) {
		const auto onSheet = [&](Sheet sheet) {
			const worldgen::WorldPos2d at = grid.sheetMapping(planetRadiusMeters, sheet).toSheet(place);
			const double			   column = std::floor(at.x / kChunkSize);
			const double			   row = std::floor(at.y / kChunkSize);
			const ChunkCoordinate	   chunk(sheet, static_cast<std::int32_t>(column), static_cast<std::int32_t>(row));
			return std::pair(chunk, glm::dvec2(at.x - column * kChunkSize, at.y - row * kChunkSize));
		};
		// The main sheet's rows decide which sheet the place is on (section 2.4).
		const auto [chunk, metersInChunk] = onSheet(Sheet::Main);
		if (chunk.row() >= -grid.rowsEachWay() && chunk.row() < grid.rowsEachWay()) {
			return WorldPoint(grid, chunk, metersInChunk);
		}
		const auto [capChunk, metersInCapChunk] = onSheet(place.latDeg > 0.0 ? Sheet::North : Sheet::South);
		return grid.native(WorldPoint(grid, capChunk, metersInCapChunk));
	}

} // namespace world
