#pragma once

// The keys tests give their animals: the sim's tests and the game's.

#include "AnimalKey.h"
#include "LandingPoints.test.h"
#include "components/WildAnimal.h"

#include <cstdint>

namespace ecs::test {

	/// The animal `number` of the landing chunk's first herd.
	[[nodiscard]] inline AnimalKey testAnimalKey(std::uint32_t number = 0) {
		return {kLanding.chunk(), 0, number};
	}

	[[nodiscard]] inline WildAnimal testAnimal(std::uint32_t number = 0) {
		return {.key = testAnimalKey(number)};
	}

} // namespace ecs::test
