#pragma once

#include <random/HashNoise.h>

#include <cstdint>

namespace world {

	/// The seed of one of several noise fields told apart by number, each family of them by its salt.
	inline uint32_t noiseFieldSeed(uint32_t salt, uint64_t worldSeed, int32_t field) {
		return foundation::hash3(
			static_cast<int32_t>(salt), static_cast<int32_t>(worldSeed >> 32U), field, static_cast<uint32_t>(worldSeed)
		);
	}

} // namespace world
