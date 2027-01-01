#include "RowAxes.h"

#include <construction/ConstructionPoints.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace fields {
	namespace {

		using geometry::Ring;

		const geometry::RegionPolygon kGround{
			{{0, 0}, {40'000, 0}, {41'003, 30'007}, {-7, 29'999}}, {{{10'000, 10'000}, {10'000, 12'001}, {13'003, 11'000}}}
		};

		// The most any corner is off on either axis.
		std::int64_t farthestOff(const geometry::RegionPolygon& ground, const geometry::RegionPolygon& other) {
			std::int64_t farthest = 0;
			for (std::size_t ring = 0; ring < 2; ++ring) {
				const Ring& corners = geometry::RegionRings(ground)[ring];
				const Ring& others = geometry::RegionRings(other)[ring];
				for (std::size_t corner = 0; corner < corners.size(); ++corner) {
					const geometry::Vec2i64 gap = corners[corner] - others.at(corner);
					farthest = std::max({farthest, std::abs(gap.x), std::abs(gap.y)});
				}
			}
			return farthest;
		}

		struct RowAxesTest : ::testing::TestWithParam<world::test::TestPlace> {
			const world::Frame frame = world::Frame::at(construction::test::buildableAt(GetParam()));
		};

		TEST_P(RowAxesTest, GroundStaysWhereItIsInOtherAxes) {
			const RowAxes rows{.frame = frame, .origin = {1'200'003, -700'001}, .rowMillidegrees = 33'333};
			EXPECT_EQ(*movedToRows(rows, rows, kGround), kGround);

			const RowAxes turned{.frame = frame, .origin = {1'190'000, -700'500}, .rowMillidegrees = 151'070};
			EXPECT_LE(farthestOff(*movedToRows(turned, rows, *movedToRows(rows, turned, kGround)), kGround), 1);

			const world::Frame other = world::Frame::at(frame.point(geometry::Vec2i64{900'000, -400'000}));
			const RowAxes	   elsewhere{.frame = other, .origin = {250'000, -310'000}, .rowMillidegrees = 90'001};
			const auto		   moved = movedToRows(rows, elsewhere, kGround);
			ASSERT_TRUE(moved.has_value());
			EXPECT_LE(farthestOff(*movedToRows(elsewhere, rows, *moved), kGround), 2);

			// The same places, by way of the frames' own axes.
			const auto inFrame = movedToRows(rows, {.frame = frame, .origin = {}, .rowMillidegrees = 0}, kGround);
			const auto inOther = movedToRows(elsewhere, {.frame = other, .origin = {}, .rowMillidegrees = 0}, *moved);
			EXPECT_LE(farthestOff({other.millimeters(frame.ring(inFrame->outer)), kGround.holes}, {inOther->outer, kGround.holes}), 3);
		}

		TEST_P(RowAxesTest, RowsRunFromEastTowardSouth) {
			const RowAxes south{.frame = frame, .origin = {500, 700}, .rowMillidegrees = 90'000};
			const auto	  moved = movedToRows(south, {.frame = frame, .origin = {}, .rowMillidegrees = 0}, Ring{{0, 0}, {10'000, 0}, {10'000, 1000}});
			EXPECT_EQ(moved->outer, (Ring{{500, 700}, {500, 10'700}, {-500, 10'700}}));
		}

		INSTANTIATE_TEST_SUITE_P(
			OnTheGlobe,
			RowAxesTest,
			::testing::ValuesIn(world::test::kTestPlaces),
			[](const ::testing::TestParamInfo<world::test::TestPlace>& place) { return std::string(place.param.name); }
		);

	} // namespace
} // namespace fields
