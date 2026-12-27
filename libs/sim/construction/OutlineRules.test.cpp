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
	EXPECT_TRUE(hasTooManyPoints(roundOutline(1001), kLimits));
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
