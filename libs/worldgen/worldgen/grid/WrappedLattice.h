#pragma once

// The arithmetic of a lattice that closes round a wrapping sheet (docs/technical/world-coordinates.md
// section 8), in integer nanometres. world::WorldGrid::lattice and the pond cells both count their
// cells here, so there is one rule.

#include <cstdint>

namespace worldgen {

	struct QuotientRemainder {
		std::int64_t quotient;
		std::int64_t remainder;
	};

	// a * b / divisor for non-negative a and b and a positive divisor, with a quotient that fits in
	// 64 bits: the product is held in 128.
	QuotientRemainder multiplyDivide(std::int64_t a, std::int64_t b, std::int64_t divisor);

	// How many cells of a nominal size go round a sheet: the width over the size where that divides
	// into a multiple of closingMultiple, else the nearest whole multiple of closingMultiple, at least one.
	std::int64_t wrappedLatticeCount(std::int64_t widthNanometers, std::int64_t nominalNanometers, std::int32_t closingMultiple);

} // namespace worldgen
