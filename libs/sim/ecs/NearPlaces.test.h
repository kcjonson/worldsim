#pragma once

// Whether a mover or a thing is where it should be, in metres from the landing, but for the rounding of places.

#include "LandingPoints.test.h"
#include "PlaceRounding.test.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace ecs::test {

	[[nodiscard]] inline ::testing::AssertionResult isNear(glm::vec2 actual, glm::vec2 expected) {
		const float apart = glm::distance(actual, expected);
		if (apart <= kPlaceRoundingMeters) {
			return ::testing::AssertionSuccess();
		}
		return ::testing::AssertionFailure() << "(" << actual.x << ", " << actual.y << ") is " << apart * 1000.0F << " mm from (" << expected.x << ", "
											 << expected.y << ")";
	}

	[[nodiscard]] inline ::testing::AssertionResult isNear(const std::optional<glm::vec2>& actual, glm::vec2 expected) {
		return actual ? isNear(*actual, expected) : ::testing::AssertionFailure() << "nowhere";
	}

	[[nodiscard]] inline ::testing::AssertionResult isNear(const world::WorldPoint& actual, glm::vec2 expectedFromLanding) {
		return isNear(metersFromLanding(actual), expectedFromLanding);
	}

	[[nodiscard]] inline ::testing::AssertionResult isNear(const std::vector<glm::vec2>& actual, const std::vector<glm::vec2>& expected) {
		if (actual.size() != expected.size()) {
			return ::testing::AssertionFailure() << actual.size() << " points where there should be " << expected.size();
		}
		for (std::size_t index = 0; index < actual.size(); ++index) {
			if (::testing::AssertionResult each = isNear(actual[index], expected[index]); !each) {
				return each << ", point " << index;
			}
		}
		return ::testing::AssertionSuccess();
	}

} // namespace ecs::test
