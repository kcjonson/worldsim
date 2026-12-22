#pragma once

// Where a point on the planet's main sheet is on the planet (docs/technical/world-coordinates.md section 2.1): a
// shape-preserving cylinder fixed to the planet that wraps every W metres. Sheet metres: +x east, +y south, so
// north is up the screen, which y runs down.

#include "worldgen/data/LatLon.h"
#include "worldgen/grid/SphereGrid.h"
#include "worldgen/sampling/ChunkSize.h"

#include <cstdint>

namespace worldgen {

	// Metres east and south on the main sheet, from longitude 0 on the equator.
	struct WorldPos2d {
		double x{};
		double y{};
	};

	class SheetMapping {
	  public:
		// widthMeters is the sheet's width W, a whole number of metres.
		static SheetMapping mainSheet(double planetRadiusMeters, double widthMeters);

		[[nodiscard]] double widthMeters() const { return width; }

		// The main sheet's rows of 512 m chunks each way of the equator, -M (the northernmost) to M - 1: M = floor(R s j /
		// 512 m), the join lines at their outer edges (docs/technical/world-coordinates.md 2.1).
		[[nodiscard]] std::int32_t rowsEachWay() const;

		// Longitude in [-180, 180).
		[[nodiscard]] LatLon toLatLon(double xMeters, double yMeters) const;

		// x is in [0, W).
		[[nodiscard]] WorldPos2d toSheet(LatLon latLon) const;

		// Matches SphereGrid: x = cos(lat)cos(lon), y = cos(lat)sin(lon), z = sin(lat).
		[[nodiscard]] Vec3d toUnitVector(double xMeters, double yMeters) const;

		// How many times larger a planet feature is on the sheet than on the globe, at y.
		[[nodiscard]] double localScale(double yMeters) const;

		// dx reduced into [-W/2, W/2).
		[[nodiscard]] double wrapEast(double dxMeters) const;

	  private:
		SheetMapping(double planetRadiusMeters, double widthMeters);

		double width = 0.0;
		double sheetScale = 0.0;
		double scaledRadius = 0.0; // R * s
	};

	// The natural logarithm from exact operations only, so it is the same on every platform.
	[[nodiscard]] double naturalLog(double x);

} // namespace worldgen
