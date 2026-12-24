#pragma once

#include <utils/WorldHash.h>

#include <cmath>
#include <cstdint>

// The rolls and waves that rivers and ponds are laid out with.

namespace worldgen::globe {

	// In [0, 1).
	inline double hashUnit(std::uint64_t hash) {
		return static_cast<double>(hash >> 11U) * 0x1.0p-53;
	}

	inline double rollOf(std::uint64_t key, std::uint64_t salt) {
		return hashUnit(foundation::hashCombine(key, salt));
	}

	// Waves along a line, in [-1, 1], with no kinks: `corner(i)` is the height at each whole number.
	template <typename Corner>
	double waveAlong(double at, const Corner& corner) {
		const double floor = std::floor(at);
		const auto	 index = static_cast<std::int64_t>(floor);
		const double share = at - floor;
		const double blend = share * share * share * (share * (share * 6.0 - 15.0) + 10.0);
		const double from = corner(index);
		return blend == 0.0 ? from : from + (corner(index + 1) - from) * blend;
	}

	inline double waveAlong(double at, std::uint64_t key) {
		return waveAlong(at, [key](std::int64_t index) { return 2.0 * rollOf(key, static_cast<std::uint64_t>(index)) - 1.0; });
	}

} // namespace worldgen::globe
