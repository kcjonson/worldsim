#pragma once

// Where a sheet point is on the planet (docs/technical/world-coordinates.md section 2.1). It has two forms
// while the game moves to the planet's main sheet:
// - the landing-laid sheet, which is the landing projection's arithmetic to the bit
// - the main sheet, a shape-preserving cylinder fixed to the planet that wraps every W metres
// Step 17 deletes the first. Sheet metres: +x east, +y north.

#include "worldgen/data/LatLon.h"
#include "worldgen/grid/SphereGrid.h"
#include "worldgen/sampling/SphericalProjection.h"

#include <cstdint>
#include <optional>

namespace worldgen {

	class SheetMapping {
	  public:
		// A sheet's chunks are this many metres square, its rows and columns this tall and wide.
		static constexpr double kChunkMeters = 512.0;

		static SheetMapping landingLaid(double planetRadiusMeters, double landingLatDeg, double landingLonDeg);

		// widthMeters is the sheet's width W, a whole number of metres.
		static SheetMapping mainSheet(double planetRadiusMeters, double widthMeters);

		[[nodiscard]] bool	 wraps() const { return width > 0.0; }
		[[nodiscard]] double widthMeters() const { return width; }

		// The main sheet's rows of 512 m chunks each way of the equator, -M to M - 1: M = floor(R s j / 512 m), the
		// join lines at their outer edges (docs/technical/world-coordinates.md 2.1). Only on a sheet that wraps.
		[[nodiscard]] std::int32_t rowsEachWay() const;

		// Longitude in [-180, 180).
		[[nodiscard]] LatLon toLatLon(double xMeters, double yMeters) const;

		// On the main sheet x is in [0, W).
		[[nodiscard]] WorldPos2d toSheet(LatLon latLon) const;

		// Matches SphereGrid: x = cos(lat)cos(lon), y = cos(lat)sin(lon), z = sin(lat).
		[[nodiscard]] Vec3d toUnitVector(double xMeters, double yMeters) const;

		// How many times larger a planet feature is on the sheet than on the globe, north y. The
		// landing-laid sheet takes globe lengths as they are, so it answers 1.
		[[nodiscard]] double localScale(double yMeters) const;

		// dx reduced into [-W/2, W/2) where the sheet wraps; dx where it does not.
		[[nodiscard]] double wrapEast(double dxMeters) const;

	  private:
		SheetMapping(std::optional<SphericalProjection> landingProjection, double planetRadiusMeters, double widthMeters);

		std::optional<SphericalProjection> landing;
		double							   width = 0.0;
		double							   sheetScale = 0.0;
		double							   scaledRadius = 0.0; // R * s
	};

	// The natural logarithm from exact operations only, so it is the same on every platform.
	[[nodiscard]] double naturalLog(double x);

} // namespace worldgen
