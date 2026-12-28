#include "OutlineRules.h"

#include <core/Vec2i64.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

using namespace construction;
using geometry::Ring;

namespace {

	constexpr OutlineLimits kLimits{.maxPoints = 1000, .leastPointDistanceMm = 500, .leastAreaSquareMeters = 4.0};

	// Points evenly round a circle, about a metre apart.
	Ring roundOutline(int count) {
		const double radiusMm = static_cast<double>(count) * 1000.0 / (2.0 * std::numbers::pi);
		Ring		 ring;
		for (int index = 0; index < count; ++index) {
			const double angle = 2.0 * std::numbers::pi * static_cast<double>(index) / static_cast<double>(count);
			ring.push_back({std::llround(std::cos(angle) * radiusMm), std::llround(std::sin(angle) * radiusMm)});
		}
		return ring;
	}

} // namespace

TEST(OutlineRules, AThousandPointsAreTakenAndOneMoreIsNot) {
	const Ring full = roundOutline(1000);
	EXPECT_FALSE(hasTooManyPoints(full, kLimits));
	EXPECT_FALSE(pointsTooClose(full, /*closed=*/true, kLimits).has_value());
	EXPECT_FALSE(edgesMeeting(full, /*closed=*/true).has_value());
	EXPECT_FALSE(cornerNearEdge(full, 4).has_value());
	EXPECT_TRUE(hasTooManyPoints(roundOutline(1001), kLimits));
}

// A corner is found by an edge it is no end of, a triangle's too. The edges either side of a short one at a sharp end keep
// apart by its length.
TEST(OutlineRules, ACornerWithinReachOfAnEdgeIsFound) {
	const auto notchedTo = [](std::int64_t off) {
		return Ring{{0, 0}, {10'000, 0}, {10'000, 8000}, {5000, off}, {0, 8000}};
	};
	const auto near = cornerNearEdge(notchedTo(4), 4);
	ASSERT_TRUE(near.has_value());
	EXPECT_EQ(near->first, 3U);
	EXPECT_EQ(near->second, 0U);
	EXPECT_FALSE(cornerNearEdge(notchedTo(5), 4).has_value());

	EXPECT_TRUE(cornerNearEdge({{0, 0}, {1'900'000, 0}, {950'000, 3}}, 4).has_value());
	EXPECT_FALSE(cornerNearEdge({{0, 0}, {100'000, 0}, {0, 2000}}, 4).has_value()) << "a sharp corner";
	EXPECT_FALSE(cornerNearEdge({{0, 0}, {100'000, 0}, {100'000, 500}, {0, 2000}}, 4).has_value()) << "a sharp end cut short";
}

TEST(OutlineRules, TheLastOfAThousandPointsIsJudgedToo) {
	// The last point on top of the first: only the closing pair is too close.
	Ring closing = roundOutline(1000);
	closing.back() = closing.front() + geometry::Vec2i64{0, -400};
	const auto close = pointsTooClose(closing, /*closed=*/true, kLimits);
	ASSERT_TRUE(close.has_value());
	EXPECT_EQ(close->first, 999U);
	EXPECT_EQ(close->second, 0U);
	EXPECT_FALSE(pointsTooClose(closing, /*closed=*/false, kLimits).has_value());
	EXPECT_FALSE(pointsTooClose(closing, /*closed=*/true, kLimits, [](const auto&, const auto&) { return true; }).has_value());

	// The last two points swapped: the edge into them crosses the closing one.
	Ring crossing = roundOutline(1000);
	std::swap(crossing[998], crossing[999]);
	const auto meeting = edgesMeeting(crossing, /*closed=*/true);
	ASSERT_TRUE(meeting.has_value());
	EXPECT_EQ(meeting->first, 997U);
	EXPECT_EQ(meeting->second, 999U);
	EXPECT_FALSE(edgesMeeting(crossing, /*closed=*/false).has_value());
}
