#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// A whole number of any size for tests to check fixed-width arithmetic against: a sign and base-2^32 digits, worked by
// long multiplication, sharing nothing with Int128 or WideInteger.

namespace geometry::testing {

	class BigInteger {
	  public:
		BigInteger() = default;
		BigInteger(std::int64_t value) // NOLINT(google-explicit-constructor): so sums read as they are written
			: negative(value < 0) {
			const std::uint64_t size = negative ? ~static_cast<std::uint64_t>(value) + 1 : static_cast<std::uint64_t>(value);
			digits = {static_cast<std::uint32_t>(size), static_cast<std::uint32_t>(size >> 32U)};
			trim();
		}

		BigInteger operator-() const {
			BigInteger out = *this;
			out.negative = !negative && !digits.empty();
			return out;
		}

		BigInteger operator+(const BigInteger& other) const {
			BigInteger out;
			if (negative == other.negative) {
				out.negative = negative;
				std::uint64_t carry = 0;
				for (std::size_t i = 0; i < std::max(digits.size(), other.digits.size()) || carry != 0; ++i) {
					carry += static_cast<std::uint64_t>(digit(i)) + other.digit(i);
					out.digits.push_back(static_cast<std::uint32_t>(carry));
					carry >>= 32U;
				}
				return out;
			}
			const bool		  otherLarger = compareSizes(*this, other) < 0;
			const BigInteger& large = otherLarger ? other : *this;
			const BigInteger& small = otherLarger ? *this : other;
			out.negative = large.negative;
			std::int64_t borrow = 0;
			for (std::size_t i = 0; i < large.digits.size(); ++i) {
				std::int64_t left = static_cast<std::int64_t>(large.digit(i)) - small.digit(i) - borrow;
				borrow = left < 0 ? 1 : 0;
				left += borrow << 32;
				out.digits.push_back(static_cast<std::uint32_t>(left));
			}
			out.trim();
			return out;
		}

		BigInteger operator-(const BigInteger& other) const { return *this + -other; }

		BigInteger operator*(const BigInteger& other) const {
			BigInteger out;
			out.negative = negative != other.negative;
			out.digits.assign(digits.size() + other.digits.size(), 0);
			for (std::size_t i = 0; i < digits.size(); ++i) {
				std::uint64_t carry = 0;
				for (std::size_t j = 0; j < other.digits.size(); ++j) {
					carry += static_cast<std::uint64_t>(digits[i]) * other.digits[j] + out.digits[i + j];
					out.digits[i + j] = static_cast<std::uint32_t>(carry);
					carry >>= 32U;
				}
				out.digits[i + other.digits.size()] = static_cast<std::uint32_t>(carry);
			}
			out.trim();
			return out;
		}

		int		   sign() const { return digits.empty() ? 0 : (negative ? -1 : 1); }
		BigInteger size() const { return negative ? -*this : *this; }

		bool operator==(const BigInteger& other) const { return (*this - other).sign() == 0; }
		bool operator<(const BigInteger& other) const { return (*this - other).sign() < 0; }
		bool operator<=(const BigInteger& other) const { return (*this - other).sign() <= 0; }

	  private:
		std::uint32_t digit(std::size_t i) const { return i < digits.size() ? digits[i] : 0; }

		static int compareSizes(const BigInteger& a, const BigInteger& b) {
			for (std::size_t i = std::max(a.digits.size(), b.digits.size()); i-- > 0;) {
				if (a.digit(i) != b.digit(i)) {
					return a.digit(i) < b.digit(i) ? -1 : 1;
				}
			}
			return 0;
		}

		void trim() {
			while (!digits.empty() && digits.back() == 0) {
				digits.pop_back();
			}
			negative = negative && !digits.empty();
		}

		bool					   negative = false;
		std::vector<std::uint32_t> digits; // least first, no zero at the top
	};

} // namespace geometry::testing
