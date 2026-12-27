#pragma once

#include "Country.h"

#include <array>
#include <cstdint>

// The made-up walls of Kind::Walls: two long ones across one way of 140 m, each moved three times, so that every state there
// is of the two gives the way a length of its own, metres from all the others. An answer that names another version than its
// own then has the wrong length on it. The first stands in the chunk the way starts in, and the second in the next.

namespace prototype {

	// When each wall gets its next stage. Some are longer than the one before, which shuts the way round it, and more are
	// shorter, which leaves that way open but no longer the best.
	constexpr std::size_t kWallStages = 4;
	inline constexpr std::array<std::array<std::uint32_t, kWallStages>, 2> kWallTicks{{{20, 80, 140, 200}, {40, 110, 170, 380}}};

	// Instead of the country's huts. Fills in Country::crossing, and puts a row of posts where each wall will stand, to be felled
	// for it.
	void addWalls(Country& country);

} // namespace prototype
