#pragma once

// Noise read through a lattice that closes round a wrapping sheet (docs/technical/world-coordinates.md
// section 8): the cell is found in integers from the sheet point and only the place inside it is a
// float, so the arithmetic is the same at every distance from the sheet's zero, and the columns wrap.
// These are the planet sheet's forms of noise the landing-laid sheet reads at float positions; they
// run in tests on small sheets until the game moves to the planet's sheet (section 13, step 17).

#include "world/coordinates/Lattice.h"

#include <random/HashNoise.h>

#include <cstdint>

namespace world {

	/// A place on one axis of a lattice: its cell and the fraction of the way across it, in [0, 1).
	struct LatticeCoordinate {
		std::int64_t cell = 0;
		float		 fraction = 0.0F;
	};

	[[nodiscard]] LatticeCoordinate latticeEast(const Lattice& lattice, std::int64_t xNanometers);
	[[nodiscard]] LatticeCoordinate latticeNorth(const Lattice& lattice, std::int64_t yNanometers);

	/// The coordinate scaled by numerator / denominator and moved by offset cells, with the cell kept
	/// whole: (cell + fraction) * numerator / denominator + offset, as a cell and a fraction.
	[[nodiscard]] LatticeCoordinate scaledCoordinate(LatticeCoordinate at, std::int64_t numerator, std::int64_t denominator, float offset);

	/// The coordinate moved by a fraction of a cell (any sign), carried into the cell.
	[[nodiscard]] LatticeCoordinate movedCoordinate(LatticeCoordinate at, float cells);

	/// A column brought into 0 up to cellsAround (unchanged where cellsAround is 0).
	[[nodiscard]] std::int64_t wrappedColumn(std::int64_t column, std::int64_t cellsAround);

	/// foundation::gradientNoise2PairCell with the cell's east corners at the wrapped next column
	/// (where cellsAround is 0 it is gradientNoise2PairCell bit for bit).
	[[nodiscard]] foundation::NoisePair
	wrappedPairCell(std::int64_t column, std::int32_t row, float fractionX, float fractionY, std::uint32_t seed, std::int64_t cellsAround);

	/// foundation::fractalNoise2 at lacunarity 2, each octave at its own offset, read through a lattice
	/// whose count closes every octave (WorldGrid::lattice(wavelength, 2^(octaves - 1))).
	[[nodiscard]] float latticeFractalNoise(
		const Lattice& lattice,
		std::int64_t   xNanometers,
		std::int64_t   yNanometers,
		std::uint32_t  seed,
		int			   octaves,
		float		   gain
	);

} // namespace world
