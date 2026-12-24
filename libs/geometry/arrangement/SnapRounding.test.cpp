#include "SnapRounding.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

// The exact comparison against unlimited whole numbers is Cutting.test.cpp's, which runs all of this on every face.

namespace geometry {
	namespace {

		using Points = std::vector<Vec2i64>;

		std::vector<Points> chainsOf(const std::vector<SnapSegment>& segments, const Points& hot) {
			const SnappedChains chains = snapToHotPoints(segments, hot);
			std::vector<Points> out(segments.size());
			for (std::size_t segment = 0; segment < segments.size(); ++segment) {
				for (const std::uint32_t point : chains.chain(segment)) {
					out[segment].push_back(hot[point]);
				}
			}
			return out;
		}

		// The chain of a segment with one other hot point at (5, 5).
		Points chainPastFiveFive(const SnapSegment& segment) {
			const Points hot{segment.from, segment.to, {5, 5}};
			return chainsOf({segment}, hot).front();
		}

		int sideOf(const Vec2i64& from, const Vec2i64& to, const Vec2i64& point) {
			return cross(to - from, point - from).sign();
		}

		bool inside(const Vec2i64& from, const Vec2i64& to, const Vec2i64& point) {
			return sideOf(from, to, point) == 0 && dot(point - from, to - from).sign() > 0 && dot(point - to, from - to).sign() > 0;
		}

		bool meetPastAnEnd(const SnapSegment& first, const SnapSegment& second) {
			return inside(first.from, first.to, second.from) || inside(first.from, first.to, second.to) ||
				   inside(second.from, second.to, first.from) || inside(second.from, second.to, first.to) ||
				   (sideOf(first.from, first.to, second.from) * sideOf(first.from, first.to, second.to) < 0 &&
					sideOf(second.from, second.to, first.from) * sideOf(second.from, second.to, first.to) < 0);
		}

	} // namespace

	TEST(SnapRounding, NearestWholeRoundsHalvesUp) {
		EXPECT_EQ(nearestWhole(Int128(5), Int128(2)), 3);
		EXPECT_EQ(nearestWhole(Int128(-5), Int128(2)), -2);
		EXPECT_EQ(nearestWhole(Int128(-7), Int128(3)), -2);
		EXPECT_EQ(nearestWhole(Int128(0), Int128(9)), 0);
		EXPECT_THROW(nearestWhole(Int128(1), Int128(0)), std::invalid_argument);
		EXPECT_THROW(nearestWhole(Int128(-1), Int128(-2)), std::invalid_argument);
		// A hair either side of a half, too fine for a double to tell.
		const Int128 denominator = Int128::product(127'420'000'000, 127'420'000'000);
		const Int128 half = denominator * Int128(63'709'999'999) + Int128::product(63'710'000'000, 127'420'000'000);
		EXPECT_EQ(nearestWhole(half, denominator), 63'710'000'000);
		EXPECT_EQ(nearestWhole(half - Int128(1), denominator), 63'709'999'999);
		EXPECT_EQ(nearestWhole(-half, denominator), -63'709'999'999);
		EXPECT_EQ(nearestWhole(-half - Int128(1), denominator), -63'710'000'000);
	}

	TEST(SnapRounding, SquaresHoldTheirLowSidesOnly) {
		EXPECT_EQ(chainPastFiveFive({{0, 9}, {9, 0}}), (Points{{0, 9}, {5, 5}, {9, 0}})) << "touches the low corner";
		EXPECT_EQ(chainPastFiveFive({{0, 11}, {11, 0}}), (Points{{0, 11}, {11, 0}})) << "touches the high corner";
		EXPECT_EQ(chainPastFiveFive({{0, 1}, {10, 11}}), (Points{{0, 1}, {10, 11}})) << "touches a mixed corner";
		EXPECT_EQ(chainPastFiveFive({{1, 0}, {11, 10}}), (Points{{1, 0}, {11, 10}})) << "touches the other mixed corner";
		EXPECT_EQ(chainPastFiveFive({{5, 0}, {5, 9}}), (Points{{5, 0}, {5, 5}, {5, 9}})) << "straight through";
		EXPECT_EQ(chainPastFiveFive({{12, 3}, {0, 5}}), (Points{{12, 3}, {0, 5}})) << "passes under, and never enters";
		EXPECT_EQ(chainPastFiveFive({{0, 5}, {4, 5}}), (Points{{0, 5}, {4, 5}})) << "stops short";
	}

	TEST(SnapRounding, CrossingsRoundHalfUpWhereverTheyAre) {
		constexpr std::int64_t kFar = kLargestSnapCoordinate - 1;
		for (const Vec2i64 at : {Vec2i64{0, 0}, Vec2i64{-1, -1}, Vec2i64{-7, 3}, Vec2i64{kFar, -kFar - 1}, Vec2i64{-kFar - 1, kFar}}) {
			const Vec2i64				   up = at + Vec2i64{1, 1};
			const std::vector<SnapSegment> segments{{at, up}, {at + Vec2i64{1, 0}, at + Vec2i64{0, 1}}};
			const std::vector<Points>	   chains = chainsOf(segments, hotPoints(segments));
			EXPECT_EQ(chains[0], (Points{at, up}));
			EXPECT_EQ(chains[1], (Points{at + Vec2i64{1, 0}, up, at + Vec2i64{0, 1}}));
		}
	}

	// Each pair by itself, and each segment by itself, has cells of another size, or none that matter.
	TEST(SnapRounding, LongAndShortLinesTogetherAreCutAsEachIsAlone) {
		std::mt19937_64 random(4);
		int				crossings = 0;
		for (int round = 0; round < 300; ++round) {
			const Vec2i64 middle = round % 3 == 0 ? Vec2i64{kLargestSnapCoordinate / 2, -kLargestSnapCoordinate / 2} : Vec2i64{-3, 7};
			const auto	  point = [&](std::int64_t span) {
				   const auto number = [&] {
					   return static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(2 * span + 1)) - span;
				   };
				   const std::int64_t x = number();
				   return middle + Vec2i64{x, number()};
			};
			std::vector<SnapSegment> segments;
			for (int i = 0; i < 24; ++i) {
				segments.push_back({point(400), point(400)});
			}
			// Far past the rest: at any angle, nearly level, and nearly upright.
			const std::int64_t far = round % 2 == 0 ? 30'000 : 30'000'000'000;
			for (int i = 0; i < 4; ++i) {
				const Vec2i64 near = point(400);
				const Vec2i64 way = point(far) - middle;
				const Vec2i64 lean = i == 0 ? way : (i == 1 ? Vec2i64{far, way.x % 900} : Vec2i64{way.x % 900, far});
				segments.push_back({near - lean, near + lean});
			}

			const Points hot = hotPoints(segments);
			Points		 alone;
			for (std::size_t i = 0; i < segments.size(); ++i) {
				for (std::size_t j = 0; j < i; ++j) {
					const Points pair = hotPoints(std::vector{segments[i], segments[j]});
					crossings += pair.size() == 5 ? 1 : 0;
					alone.insert(alone.end(), pair.begin(), pair.end());
				}
			}
			std::sort(alone.begin(), alone.end());
			alone.erase(std::unique(alone.begin(), alone.end()), alone.end());
			ASSERT_EQ(hot, alone) << "round " << round;

			const std::vector<Points> chains = chainsOf(segments, hot);
			for (std::size_t i = 0; i < segments.size(); ++i) {
				ASSERT_EQ(chains[i], chainsOf({segments[i]}, hot).front()) << "round " << round;
			}
		}
		EXPECT_GT(crossings, 10'000);
	}

	TEST(SnapRounding, NothingIsLeftCrossing) {
		std::mt19937_64 random(3);
		for (int round = 0; round < 1500; ++round) {
			const std::int64_t span = 2 + round % 30;
			const auto		   number = [&] {
				return static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(span));
			};
			std::vector<SnapSegment> segments;
			std::vector<SnapSegment> turned;
			for (int i = 0; i < 9; ++i) {
				const SnapSegment segment{{number(), number()}, {number(), number()}};
				segments.push_back(segment);
				turned.push_back({segment.to, segment.from});
			}
			const std::vector<Points> chains = chainsOf(segments, hotPoints(segments));
			const std::vector<Points> turnedChains = chainsOf(turned, hotPoints(turned));
			std::vector<SnapSegment>  links;
			for (std::size_t i = 0; i < segments.size(); ++i) {
				const Points& chain = chains[i];
				Points		  back = turnedChains[i];
				std::reverse(back.begin(), back.end());
				ASSERT_EQ(chain, back);
				for (std::size_t at = 0; at + 1 < chain.size(); ++at) {
					links.push_back({chain[at], chain[at + 1]});
				}
			}
			for (std::size_t i = 0; i < links.size(); ++i) {
				for (std::size_t j = 0; j < i; ++j) {
					ASSERT_FALSE(meetPastAnEnd(links[i], links[j])) << "round " << round;
				}
			}
		}
	}

} // namespace geometry
