#pragma once

#include <cmath>
#include <cstdint>

// Integer helpers shared by WorldPoint, WorldGrid, and Frame. Every rounding to an
// integer unit goes to the nearest with ties up (docs/technical/world-coordinates.md
// section 3), and every bucketing floors.

namespace world::nanometers {

	inline constexpr std::int64_t kPerMeter = 1'000'000'000;
	inline constexpr std::int64_t kPerMillimeter = 1'000'000;
	inline constexpr std::int64_t kPerChunk = 512 * kPerMeter;

	// The y field carries the sheet in its two top bits, leaving 62 bits of signed
	// distance. Places stay strictly inside that range.
	inline constexpr std::int64_t kEncodingLimit = std::int64_t{1} << 61;

	constexpr std::int64_t floorDivide(std::int64_t value, std::int64_t divisor) {
		const std::int64_t quotient = value / divisor;
		return (value % divisor != 0 && (value < 0) != (divisor < 0)) ? quotient - 1 : quotient;
	}

	constexpr std::int64_t floorModulo(std::int64_t value, std::int64_t divisor) {
		return value - floorDivide(value, divisor) * divisor;
	}

	// Nearest integer, ties toward +infinity. Saturates far outside any place's range so
	// the conversion is always defined; callers clamp to their sheet afterwards.
	inline std::int64_t roundHalfUp(double value) {
		constexpr double kSaturation = 4.0e18;
		if (value >= kSaturation) {
			return static_cast<std::int64_t>(kSaturation);
		}
		if (value <= -kSaturation) {
			return -static_cast<std::int64_t>(kSaturation);
		}
		const double floored = std::floor(value);
		const double fraction = value - floored;
		return static_cast<std::int64_t>(floored) + (fraction >= 0.5 ? 1 : 0);
	}

	inline std::int64_t fromMeters(double meters) {
		return roundHalfUp(meters * static_cast<double>(kPerMeter));
	}

	// Whole metres and the remainder convert separately, so the result rounds once.
	inline double toMeters(std::int64_t value) {
		const std::int64_t wholeMeters = value / kPerMeter;
		const std::int64_t remainder = value % kPerMeter;
		return static_cast<double>(wholeMeters) + static_cast<double>(remainder) / static_cast<double>(kPerMeter);
	}

	// Nearest millimetre, ties up.
	constexpr std::int64_t toMillimeters(std::int64_t value) {
		return floorDivide(value + kPerMillimeter / 2, kPerMillimeter);
	}

} // namespace world::nanometers
