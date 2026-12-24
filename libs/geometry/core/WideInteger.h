#pragma once

#include "Int128.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>

// A signed whole number of `Limbs` 64-bit limbs, for exact sums that outgrow Int128. Every result must fit: arithmetic
// wraps, as two's complement does.

namespace geometry {

	template <std::size_t Limbs>
	class WideInteger {
		static_assert(Limbs > 2);

	  public:
		constexpr WideInteger() = default;

		explicit WideInteger(std::int64_t value) {
			limbs.fill(value < 0 ? ~std::uint64_t{0} : 0);
			limbs[0] = static_cast<std::uint64_t>(value);
		}

		explicit WideInteger(const Int128& value) {
			limbs.fill(value.highLimb() < 0 ? ~std::uint64_t{0} : 0);
			limbs[0] = value.lowLimb();
			limbs[1] = static_cast<std::uint64_t>(value.highLimb());
		}

		WideInteger operator+(const WideInteger& other) const {
			WideInteger	  sum;
			std::uint64_t carry = 0;
			for (std::size_t i = 0; i < Limbs; ++i) {
				const std::uint64_t partial = limbs[i] + other.limbs[i];
				sum.limbs[i] = partial + carry;
				carry = (partial < limbs[i] ? 1U : 0U) + (sum.limbs[i] < partial ? 1U : 0U);
			}
			return sum;
		}

		WideInteger operator-() const {
			WideInteger	  negated;
			std::uint64_t carry = 1;
			for (std::size_t i = 0; i < Limbs; ++i) {
				negated.limbs[i] = ~limbs[i] + carry;
				carry = negated.limbs[i] < carry ? 1U : 0U;
			}
			return negated;
		}

		WideInteger operator-(const WideInteger& other) const { return *this + (-other); }

		WideInteger operator*(const WideInteger& other) const {
			WideInteger product;
			for (std::size_t i = 0; i < Limbs; ++i) {
				std::uint64_t carry = 0;
				for (std::size_t j = 0; i + j < Limbs; ++j) {
					std::uint64_t low = 0;
					std::uint64_t high = 0;
					detail::mul64(limbs[i], other.limbs[j], low, high);
					low += carry;
					high += low < carry ? 1U : 0U;
					std::uint64_t& limb = product.limbs[i + j];
					limb += low;
					carry = high + (limb < low ? 1U : 0U);
				}
			}
			return product;
		}

		bool operator==(const WideInteger& other) const = default;

		std::strong_ordering operator<=>(const WideInteger& other) const {
			if (negative() != other.negative()) {
				return negative() ? std::strong_ordering::less : std::strong_ordering::greater;
			}
			for (std::size_t i = Limbs; i-- > 0;) {
				if (limbs[i] != other.limbs[i]) {
					return limbs[i] <=> other.limbs[i];
				}
			}
			return std::strong_ordering::equal;
		}

		int sign() const { return negative() ? -1 : (*this == WideInteger() ? 0 : 1); }

		WideInteger magnitude() const { return negative() ? -*this : *this; }

		// Good to a few parts in 2^53. Never on an exact path.
		double toDouble() const {
			constexpr double  kTwoPow64 = 18446744073709551616.0;
			const WideInteger size = magnitude();
			double			  total = 0.0;
			for (std::size_t i = Limbs; i-- > 0;) {
				total = total * kTwoPow64 + static_cast<double>(size.limbs[i]);
			}
			return negative() ? -total : total;
		}

	  private:
		bool negative() const { return (limbs[Limbs - 1] >> 63U) != 0; }

		std::array<std::uint64_t, Limbs> limbs{};
	};

} // namespace geometry
