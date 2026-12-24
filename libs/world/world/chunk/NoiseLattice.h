#pragma once

// One octave of salal's gradient noise (HashNoise's gradientNoise2 field) sampled on a square grid of
// whole meters from a chunk's corner, with each lattice corner's gradient hashed once for the grid
// instead of four times a sample. The octave's cells are a WorldGrid lattice (world-coordinates.md
// section 8): a whole number of cells round the sheet. A sample depends only on its place, the phase, the lattice and the seed,
// never on the grid's origin, so two grids that share a point give it the same value bit for bit.
// Each sample is a lattice cell and the meters into it plus the phase, kept apart, so precision
// doesn't depend on the distance from the sheet's zero.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/Lattice.h"

#include <random/HashNoise.h>

#include <cstdint>
#include <vector>

namespace world {

	/// The seed of one of several noise fields told apart by number, each family of them by its salt.
	inline uint32_t noiseFieldSeed(uint32_t salt, uint64_t worldSeed, int32_t field) {
		return foundation::hash3(
			static_cast<int32_t>(salt), static_cast<int32_t>(worldSeed >> 32U), field, static_cast<uint32_t>(worldSeed)
		);
	}

	class NoiseOctaveGrid {
	  public:
		struct Args {
			Lattice			lattice; ///< the octave's cells: WorldGrid::lattice(wavelength)
			ChunkCoordinate chunk;
			int64_t			offsetX = 0;   ///< whole meters from the chunk's south-west corner to sample (0, 0)
			int64_t			offsetY = 0;
			int32_t			side = 0;	   ///< samples a row, and rows
			int32_t			stepM = 1;	   ///< meters between samples
			float			phaseM = 0.5F; ///< added to every position: gradient noise is zero on its lattice, which sits on whole meters
			uint32_t		seed = 0;
		};

		explicit NoiseOctaveGrid(const Args& args);

		/// The octave at sample (i, j), about -1 to 1.
		[[nodiscard]] float at(int32_t i, int32_t j) const {
			const Axis&	 c = columns[static_cast<size_t>(i)];
			const Axis&	 r = rows[static_cast<size_t>(j)];
			const float* g00 =
				&gradients[(static_cast<size_t>(r.cell) * static_cast<size_t>(cornersWide) + static_cast<size_t>(c.cell)) * 2];
			const float* g01 = g00 + static_cast<size_t>(cornersWide) * 2;
			const float	 d00 = g00[0] * c.f + g00[1] * r.f;
			const float	 d10 = g00[2] * (c.f - 1.0F) + g00[3] * r.f;
			const float	 d01 = g01[0] * c.f + g01[1] * (r.f - 1.0F);
			const float	 d11 = g01[2] * (c.f - 1.0F) + g01[3] * (r.f - 1.0F);
			const float	 x0 = d00 + c.u * (d10 - d00);
			const float	 x1 = d01 + c.u * (d11 - d01);
			return x0 + r.u * (x1 - x0);
		}

	  private:
		struct Axis {
			int32_t cell = 0; ///< lattice cell, counted from the grid's first (round the wrap)
			float	f = 0.0F; ///< offset inside it, 0..1
			float	u = 0.0F; ///< its quintic fade
		};

		// The samples along one axis, from the nanometres of sample 0 on the sheet; firstCell is
		// sample 0's cell.
		static std::vector<Axis> fillAxis(const Args& args, bool east, int64_t& firstCell);

		std::vector<Axis>  columns;
		std::vector<Axis>  rows;
		int32_t			   cornersWide = 0;
		std::vector<float> gradients; ///< x, y per corner, rows of cornersWide
	};

} // namespace world
