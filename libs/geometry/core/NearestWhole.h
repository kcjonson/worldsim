#pragma once

#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace geometry {

	// The whole number nearest numerator / denominator, halves up, for an Int128 or a WideInteger. The answer is under
	// 2^50 in size, and Whole has room for four times the denominator, and four times the answer times the denominator.
	// A denominator not above zero throws std::invalid_argument.
	template <typename Whole>
	std::int64_t nearestWhole(const Whole& numerator, const Whole& denominator) {
		if (denominator.sign() <= 0) {
			throw std::invalid_argument("nearestWhole: the denominator isn't above zero");
		}
		const Whole target = numerator + numerator + denominator;
		const Whole step = denominator + denominator;
		// The doubles only pick where to start looking; the whole-number compares settle it.
		auto whole = static_cast<std::int64_t>(std::floor(numerator.toDouble() / denominator.toDouble() + 0.5));
		while (Whole(whole) * step > target) {
			--whole;
		}
		while (Whole(whole + 1) * step <= target) {
			++whole;
		}
		return whole;
	}

} // namespace geometry
