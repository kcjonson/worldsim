#include "WideInteger.h"

#include "BigInteger.test.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

using namespace geometry;
using geometry::testing::BigInteger;

namespace {

	// Numbers whose limbs are often all ones or all zeros, where carries go wrong.
	std::int64_t awkward(std::mt19937_64& random) {
		constexpr std::array<std::int64_t, 8> kEdges{
			0,
			1,
			-1,
			std::numeric_limits<std::int64_t>::max(),
			std::numeric_limits<std::int64_t>::min(),
			0xFFFFFFFFLL,
			0x100000000LL,
			-0x100000000LL
		};
		const std::uint64_t pick = random();
		return pick % 2 == 0 ? kEdges[(pick >> 1U) % kEdges.size()] : static_cast<std::int64_t>(random()) >> (pick >> 1U) % 63;
	}

	template <typename Whole>
	struct Pair {
		Whole	   whole;
		BigInteger exact;
	};

	template <typename Whole>
	Pair<Whole> sumOfProducts(std::mt19937_64& random, int factors) {
		Pair<Whole> total{Whole(0), BigInteger(0)};
		for (int term = 0; term < 3; ++term) {
			Pair<Whole> product{Whole(1), BigInteger(1)};
			for (int factor = 0; factor < factors; ++factor) {
				const std::int64_t number = awkward(random);
				product = {product.whole * Whole(number), product.exact * BigInteger(number)};
			}
			total = {total.whole + product.whole, total.exact + product.exact};
		}
		return total;
	}

	int signOf(std::strong_ordering order) {
		return order < 0 ? -1 : (order > 0 ? 1 : 0);
	}

} // namespace

TEST(WideInteger, MatchesUnlimitedWholeNumbers) {
	std::mt19937_64 random(1);
	for (int i = 0; i < 20'000; ++i) {
		const auto a = sumOfProducts<WideInteger<6>>(random, 1 + i % 3);
		const auto b = sumOfProducts<WideInteger<6>>(random, 1 + i % 2);
		ASSERT_EQ(a.whole.sign(), a.exact.sign());
		ASSERT_EQ(signOf(a.whole <=> b.whole), (a.exact - b.exact).sign());
		// A sum and a product are right when taking the parts off again leaves nothing.
		const auto left = a.whole * b.whole - (a.whole - b.whole) * b.whole - b.whole * b.whole;
		ASSERT_EQ(left.sign(), 0);
		ASSERT_EQ((a.whole * b.whole - b.whole * WideInteger<6>(3)).sign(), (a.exact * b.exact - b.exact * BigInteger(3)).sign());
		ASSERT_EQ(a.whole.magnitude().sign(), a.exact.size().sign());
	}
}

TEST(WideInteger, Int128ProductsMatchUnlimitedWholeNumbers) {
	std::mt19937_64 random(2);
	const auto		halves = [&random] {
		 const std::int64_t a = awkward(random);
		 const std::int64_t b = awkward(random);
		 return Pair<Int128>{Int128::product(a, b), BigInteger(a) * BigInteger(b)};
	};
	for (int i = 0; i < 20'000; ++i) {
		const auto a = halves();
		const auto b = halves();
		const auto c = halves();
		const auto d = halves();
		ASSERT_EQ(
			Int128::compareMagnitudeProducts(a.whole, b.whole, c.whole, d.whole),
			(a.exact.size() * b.exact.size() - c.exact.size() * d.exact.size()).sign()
		);
		ASSERT_EQ(
			(WideInteger<4>(a.whole) * WideInteger<4>(b.whole) - WideInteger<4>(c.whole)).sign(), (a.exact * b.exact - c.exact).sign()
		);

		// A 96-bit number times a 31-bit one, either way round and by either sign.
		const std::int64_t small = awkward(random) >> 33;
		const std::int64_t middle = awkward(random) >> 32;
		const std::int64_t large = awkward(random);
		const Int128	   product = Int128::product(large, middle) * Int128(small);
		const BigInteger   exact = BigInteger(large) * BigInteger(middle) * BigInteger(small);
		ASSERT_EQ(product, Int128(small) * Int128::product(large, middle));
		ASSERT_EQ((WideInteger<4>(product) - WideInteger<4>(large) * WideInteger<4>(middle) * WideInteger<4>(small)).sign(), 0);
		ASSERT_EQ(product.sign(), exact.sign());
	}
}
