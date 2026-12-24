#include "RowLattice.h"

#include <core/Vec2i64.h>
#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace world::globe {

	namespace {

		constexpr std::int64_t kFewestPoints = 3;

	} // namespace

	RowLattice::RowLattice(const geometry::globe::Planet& planet, double spacingMeters, double northShift)
		: radius(static_cast<double>(planet.radiusMillimeters()) / static_cast<double>(geometry::kMillimetersPerMeter)),
		  quarter(radius * std::numbers::pi / 2.0),
		  spacing(spacingMeters),
		  shift(northShift) {
		std::int64_t north = static_cast<std::int64_t>(std::floor(quarter / spacing - shift));
		while (north >= 0 && pointsAt(north) < kFewestPoints) {
			--north;
		}
		std::int64_t south = static_cast<std::int64_t>(std::ceil(-quarter / spacing - shift));
		while (south <= 0 && pointsAt(south) < kFewestPoints) {
			++south;
		}
		if (north < 0 || south > 0) {
			throw std::invalid_argument("RowLattice: the planet is too small for rows this far apart");
		}
		northPoleRow = north + 1;
		southPoleRow = south - 1;
	}

	std::int64_t RowLattice::pointsAt(std::int64_t row) const {
		const double north = (static_cast<double>(row) + shift) * spacing;
		return geometry::roundHalfUp(2.0 * std::numbers::pi * radius * foundation::det_math::cos(north / radius) / spacing);
	}

	double RowLattice::northMeters(std::int64_t row) const {
		if (row >= northPoleRow) {
			return quarter;
		}
		return row <= southPoleRow ? -quarter : (static_cast<double>(row) + shift) * spacing;
	}

	std::int64_t RowLattice::pointsIn(std::int64_t row) const {
		return row >= northPoleRow || row <= southPoleRow ? 1 : pointsAt(row);
	}

	RowLattice::Between RowLattice::rowsRound(double north) const {
		const auto	 row = std::clamp(static_cast<std::int64_t>(std::floor(north / spacing - shift)), southPoleRow, northPoleRow - 1);
		const double from = northMeters(row);
		return {.row = row, .share = std::clamp((north - from) / (northMeters(row + 1) - from), 0.0, 1.0)};
	}

} // namespace world::globe
