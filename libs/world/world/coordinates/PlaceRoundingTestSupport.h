#pragma once

// How far a test's number may be from the one it expects when it was read through places. A place is a whole step of the
// planet's lattice, under a millimetre from the spot it stands for, so a spot written as a place and read back in
// another frame is up to a millimetre off, and one that goes through two frames up to two. More is a fault.

#include <cstdint>

namespace world::test {

	inline constexpr std::int64_t kPlaceRoundingMillimeters = 2;
	inline constexpr float		  kPlaceRoundingMeters = 0.002F;

} // namespace world::test
