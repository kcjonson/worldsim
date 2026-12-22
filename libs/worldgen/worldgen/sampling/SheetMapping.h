#pragma once

// Where a point on one of the planet's sheets is on the planet (docs/technical/world-coordinates.md sections 2.1 and
// 2.3). The main sheet is a shape-preserving cylinder fixed to the planet that wraps every W metres: +x east, +y south,
// so north is up the screen, which y runs down. A cap is the main sheet carried on past its last row, a shape-preserving
// disc about its pole, with longitude 0 toward +y on the north cap and toward -y on the south. Every formula holds past
// the join line too, for a point in home form.

#include "worldgen/data/LatLon.h"
#include "worldgen/grid/SphereGrid.h"
#include "worldgen/sampling/ChunkSize.h"

#include <cstdint>

namespace worldgen {

	// Metres along a sheet's axes from its zero: longitude 0 on the equator on the main sheet, the pole on a cap.
	struct WorldPos2d {
		double x{};
		double y{};
	};

	class SheetMapping {
	  public:
		// widthMeters is the sheet's width W, a whole number of metres.
		static SheetMapping mainSheet(double planetRadiusMeters, double widthMeters);

		// The caps that carry this main sheet on past its join lines.
		[[nodiscard]] SheetMapping northCap() const { return onto(Sheet::NorthCap); }
		[[nodiscard]] SheetMapping southCap() const { return onto(Sheet::SouthCap); }

		// The main sheet's, which is the length of a join line on a cap.
		[[nodiscard]] double widthMeters() const { return width; }

		// The main sheet's rows of 512 m chunks each way of the equator, -M (the northernmost) to M - 1: M = floor(R s j /
		// 512 m), the join lines at their outer edges (docs/technical/world-coordinates.md 2.1).
		[[nodiscard]] std::int32_t rowsEachWay() const;

		// Longitude in [-180, 180).
		[[nodiscard]] LatLon toLatLon(double xMeters, double yMeters) const;

		// On the main sheet x is in [0, W).
		[[nodiscard]] WorldPos2d toSheet(LatLon latLon) const;

		// Matches SphereGrid: x = cos(lat)cos(lon), y = cos(lat)sin(lon), z = sin(lat).
		[[nodiscard]] Vec3d toUnitVector(double xMeters, double yMeters) const;

		// How many times larger a planet feature is on the sheet than on the globe, there.
		[[nodiscard]] double localScale(double xMeters, double yMeters) const;
		// The same at a latitude, by its sine, on whichever sheet has it.
		[[nodiscard]] double localScaleAtSine(double sineOfLatitude) const;

		// dx reduced into [-W/2, W/2) on the main sheet, and as it is on a cap, which doesn't wrap.
		[[nodiscard]] double wrapEast(double dxMeters) const;

	  private:
		enum class Sheet : std::uint8_t { Main, NorthCap, SouthCap };

		SheetMapping(double planetRadiusMeters, double widthMeters);
		[[nodiscard]] SheetMapping onto(Sheet cap) const;

		double width = 0.0;
		double sheetScale = 0.0;
		double scaledRadius = 0.0; // R * s
		double poleReach = 0.0;	   // R * s * e^(Y / (R * s)): a cap's metres from its pole are this times tan(half the angle from it)
		Sheet  sheet = Sheet::Main;
	};

	// The natural logarithm from exact operations only, so it is the same on every platform.
	[[nodiscard]] double naturalLog(double x);

} // namespace worldgen
