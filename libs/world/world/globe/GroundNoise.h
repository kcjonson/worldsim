#pragma once

#include "RowLattice.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace world::globe {

	// 1 up to `from`, 0 past `to`, and smooth between.
	inline float fade(float value, float from, float to) {
		const float along = std::clamp((to - value) / (to - from), 0.0F, 1.0F);
		return along * along * (3.0F - 2.0F * along);
	}

	// One wave of gradient noise on the globe: foundation::gradientNoise2, but on a RowLattice, so it goes a whole number of
	// times round. Each of the two rows beside a place is read along itself, and then the two are mixed, so their cells
	// needn't line up. Where the rows lie and where in its circle each starts are rolled, or every wave there is would have a
	// row on the equator and a corner at longitude 0.
	class GroundNoise {
	  public:
		struct Args {
			const geometry::globe::Planet& planet;
			double						   wavelengthMeters = 1.0;
			std::uint32_t				   seed = 0;
		};
		explicit GroundNoise(const Args& args);

		// Reads places along one circle, cheapest in order.
		class Reader {
		  public:
			// In [-1, 1]. `turn` is the share of a lap from longitude 0, in [0, 1).
			float at(double turn);

			// The same for a run of places, in much less time where a cell has several of them.
			void read(std::span<const double> turns, std::span<float> out);

		  private:
			friend class GroundNoise;

			struct Row {
				std::int64_t row = 0;
				std::int64_t cells = 1;
				double		 start = 0.0;  // of its first cell, in cells
				float		 north = 0.0F; // from the row to the place, in wavelengths
				std::int64_t cell = -1;	   // the one whose corners are below
				float		 west[2]{};
				float		 east[2]{};
			};
			float along(Row& row, double turn) const;
			void  along(Row& row, std::span<const double> turns, float* out) const;
			void  moveTo(Row& row, std::int64_t cell) const;
			void  readCorner(const Row& row, std::int64_t cell, float (&corner)[2]) const;

			std::array<Row, 2> rows;
			float			   blend = 0.0F;
			std::uint32_t	   seed = 0;
		};
		Reader reader(double northMeters) const;

	  private:
		RowLattice	  lattice;
		double		  spacing;
		std::uint32_t seed;
	};

} // namespace world::globe
