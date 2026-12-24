#pragma once

#include "Place.h"

#include <array>
#include <cstdint>

namespace geometry::globe {

	// A place's numbers, for work that goes axis by axis.
	using Numbers = std::array<std::int64_t, 3>;

	inline Numbers numbersOf(const Place& place) {
		return {place.x, place.y, place.z};
	}

} // namespace geometry::globe
