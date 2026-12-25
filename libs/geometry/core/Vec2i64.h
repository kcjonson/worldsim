#pragma once

#include "Int128.h"

#include <cedar/math/Types.h>

#include <cmath>
#include <cstdint>

// Integer-quantized 2D point in millimeters. Committed geometry lives here so
// that vertex equality is exact `==` and orientation/intersection predicates
// are exact with 128-bit intermediates (see building-construction D1).

namespace geometry {

	constexpr std::int64_t kMillimetersPerMeter = 1000;

	struct Vec2i64 {
		std::int64_t x = 0;
		std::int64_t y = 0;

		constexpr Vec2i64() = default;
		constexpr Vec2i64(std::int64_t x, std::int64_t y) : x(x), y(y) {}

		bool operator==(const Vec2i64& rhs) const { return x == rhs.x && y == rhs.y; }
		bool operator!=(const Vec2i64& rhs) const { return !(*this == rhs); }

		// Lexicographic order (x then y): a total order for sorting and map keys.
		bool operator<(const Vec2i64& rhs) const { return x != rhs.x ? x < rhs.x : y < rhs.y; }
		bool operator>(const Vec2i64& rhs) const { return rhs < *this; }
		bool operator<=(const Vec2i64& rhs) const { return !(rhs < *this); }
		bool operator>=(const Vec2i64& rhs) const { return !(*this < rhs); }

		Vec2i64 operator+(const Vec2i64& rhs) const { return {x + rhs.x, y + rhs.y}; }
		Vec2i64 operator-(const Vec2i64& rhs) const { return {x - rhs.x, y - rhs.y}; }
		Vec2i64 operator-() const { return {-x, -y}; }
		Vec2i64 operator*(std::int64_t s) const { return {x * s, y * s}; }
	};

	inline Vec2i64 operator*(std::int64_t s, const Vec2i64& v) { return v * s; }

	// Dot and cross products promote to 128-bit because the operands are
	// products of int64 differences; int64 would overflow for large coordinates.
	inline Int128 dot(const Vec2i64& a, const Vec2i64& b) {
		return Int128::product(a.x, b.x) + Int128::product(a.y, b.y);
	}

	inline Int128 cross(const Vec2i64& a, const Vec2i64& b) {
		return Int128::product(a.x, b.y) - Int128::product(a.y, b.x);
	}

	// cross(a, b).sign(), in 64 bits where they hold it: about ground on one screen they always do, and this is asked
	// thousands of times a look.
	inline int crossSign(const Vec2i64& a, const Vec2i64& b) {
		constexpr std::int64_t kReach = std::int64_t{1} << 30;
		const auto			   isShort = [](std::int64_t length) { return length > -kReach && length < kReach; };
		if (isShort(a.x) && isShort(a.y) && isShort(b.x) && isShort(b.y)) {
			const std::int64_t crossed = a.x * b.y - a.y * b.x;
			return (crossed > 0 ? 1 : 0) - (crossed < 0 ? 1 : 0);
		}
		return cross(a, b).sign();
	}

	// The nearest integer, ties toward +infinity: the one rounding to a whole unit everywhere, so a point rounds the
	// same wherever it is measured from (docs/technical/world-coordinates.md sections 3 and 4). Saturates far outside
	// any place's range so the conversion is always defined.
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

	// A stored point plus an offset worked out in millimetres (section 4's "start plus rounded difference"): the
	// offset is taken to the nanometre first, as a world point would hold it, then to the millimetre, ties up. An
	// offset worked out in one frame and the same offset worked out in another differ only by rounding, well under a
	// nanometre, so both meet a tie the same way. This is the one implementation of that rule.
	inline Vec2i64 offsetRounded(const Vec2i64& from, double offsetXMillimeters, double offsetYMillimeters) {
		constexpr std::int64_t kNanometersPerMillimeter = 1'000'000;
		const auto			   millimeters = [](double offset) {
			  const std::int64_t nanometers = roundHalfUp(offset * static_cast<double>(kNanometersPerMillimeter));
			  const std::int64_t shifted = nanometers + kNanometersPerMillimeter / 2;
			  return shifted / kNanometersPerMillimeter - (shifted % kNanometersPerMillimeter < 0 ? 1 : 0);
		};
		return from + Vec2i64{millimeters(offsetXMillimeters), millimeters(offsetYMillimeters)};
	}

	inline Vec2i64 quantize(const cedar::Vec2& meters) {
		return {
			roundHalfUp(static_cast<double>(meters.x) * static_cast<double>(kMillimetersPerMeter)),
			roundHalfUp(static_cast<double>(meters.y) * static_cast<double>(kMillimetersPerMeter)),
		};
	}

	inline cedar::Vec2 dequantize(const Vec2i64& mm) {
		return {
			static_cast<float>(static_cast<double>(mm.x) / static_cast<double>(kMillimetersPerMeter)),
			static_cast<float>(static_cast<double>(mm.y) / static_cast<double>(kMillimetersPerMeter)),
		};
	}

} // namespace geometry
