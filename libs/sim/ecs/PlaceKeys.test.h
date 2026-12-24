#pragma once

#include "PlaceKey.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <cstdint>

namespace ecs::test {

	// The key of a place of its own for each number, for a test that needs keys and not where they are.
	inline PlaceKey numberedKey(std::uint64_t number) {
		constexpr double kCellMeters = 0.1;
		return placeKey(world::test::origin() + glm::dvec2((static_cast<double>(number) + 0.5) * kCellMeters, 0.0), 0);
	}

} // namespace ecs::test
