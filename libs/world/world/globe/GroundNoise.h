#pragma once

#include "RowLattice.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace world::globe {

	// 1 up to `from`, 0 past `to`, and smooth between.
	inline float fade(float value, float from, float to) {
		const float along = std::clamp((to - value) / (to - from), 0.0F, 1.0F);
		return along * along * (3.0F - 2.0F * along);
	}

	// One smooth wave on the globe. Each point of a RowLattice of half its length slopes some way, and fades out all round
	// itself within a wavelength, where a dozen such meet. So what is cut from it at some height is round, with no straight side
	// and no point, and nothing of the lattice shows: gradient noise mixed between the corners of a square has both. Where the
	// rows lie and where in its circle each starts are rolled, or every wave there is would have a row on the equator and a
	// point at longitude 0.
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
			// In [-1, 1], and a quarter from 0 as a rule. `turn` is the share of a lap from longitude 0, in [0, 1).
			float at(double turn);

			// The same for a run of places, in much less time where a cell has several of them.
			void read(std::span<const double> turns, std::span<float> out);

		  private:
			friend class GroundNoise;

			struct Slope {
				float east = 0.0F;
				float north = 0.0F;
			};
			// The points of a row that reach a place are the two on either side of it.
			struct Row {
				std::int64_t		 row = 0;
				std::int64_t		 cells = 1;
				double				 start = 0.0;  // of its first cell, in cells
				float				 north = 0.0F; // from the row to the place, in cells
				std::int64_t		 cell = -1;	   // the one between the middle two of the slopes
				std::array<Slope, 4> slopes;
				// Those worked out so far, from one point of the row on.
				std::int64_t	   knownFrom = 0;
				std::vector<Slope> known;
			};
			// A point of a row so near a pole that its circle is no straight line, and its slope, over flat ground round the pole.
			struct PolePoint {
				float x = 0.0F;
				float y = 0.0F;
				Slope slope;
			};
			static constexpr std::size_t kAtOnce = 32;
			using Sums = std::array<float, kAtOnce>; // for a few places at a time
			void  addRow(Row& row, std::span<const double> turns, Sums& sums) const;
			void  addPolePoints(std::span<const double> turns, Sums& sums) const;
			void  moveTo(Row& row, std::int64_t cell) const;
			Slope slopeAt(Row& row, std::int64_t point) const;

			static constexpr std::size_t kMostRows = 5;
			std::array<Row, kMostRows>	 rows;
			std::size_t					 rowCount = 0;
			std::vector<PolePoint>		 polePoints;
			double						 fromPole = 0.0; // of the places, in cells
			std::uint32_t				 seed = 0;
		};
		Reader reader(double northMeters) const;
		// The same on another circle. One near the last costs less this way.
		void moveTo(Reader& reader, double northMeters) const;

	  private:
		RowLattice	  lattice;
		double		  spacing;
		std::uint32_t seed;
	};

} // namespace world::globe
