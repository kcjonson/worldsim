#pragma once

#include <globe/Place.h>

#include <cstdint>

namespace world::globe {

	// Points on the planet in rows a fixed distance apart, counted north from the equator, each row cut into a whole number
	// of steps round its circle from longitude 0, about as long as the rows are apart. The mesh is one of these, and noise
	// is read on them too (docs/technical/world-coordinates.md sections 2.1 and 2.3).
	//
	// The rows stop where fewer than three points would be left, 0.4 to 1.5 rows short of a pole, and the pole follows as a
	// row of one point.
	class RowLattice {
	  public:
		// `northShift` moves every row north by that share of the spacing.
		RowLattice(const geometry::globe::Planet& planet, double spacingMeters, double northShift = 0.0);

		std::int64_t southPole() const { return southPoleRow; }
		std::int64_t northPole() const { return northPoleRow; }
		bool		 isPole(std::int64_t row) const { return row == southPoleRow || row == northPoleRow; }

		// Along the ground from the equator.
		double		 northMeters(std::int64_t row) const;
		std::int64_t pointsIn(std::int64_t row) const;

		// The row at or south of a spot, and the share of the way from it to the next. At the north pole the share is 1.
		struct Between {
			std::int64_t row = 0;
			double		 share = 0.0;
		};
		Between rowsRound(double northMeters) const;

		double radiusMeters() const { return radius; }
		double poleMeters() const { return quarter; } // from the equator to a pole

	  private:
		std::int64_t pointsAt(std::int64_t row) const;

		double		 radius;
		double		 quarter;
		double		 spacing;
		double		 shift;
		std::int64_t southPoleRow = 0;
		std::int64_t northPoleRow = 0;
	};

} // namespace world::globe
