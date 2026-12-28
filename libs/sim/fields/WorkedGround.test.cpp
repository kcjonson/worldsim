#include "WorkedGround.h"

#include <construction/ConstructionPoints.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>

namespace fields {
	namespace {

		using geometry::RegionPolygon;
		using geometry::Ring;

		Ring rectangle(std::int64_t west, std::int64_t north, std::int64_t east, std::int64_t south) {
			return {{west, north}, {east, north}, {east, south}, {west, south}};
		}

		Ring hole(std::int64_t west, std::int64_t north, std::int64_t east, std::int64_t south) {
			return {{west, north}, {west, south}, {east, south}, {east, north}};
		}

		double areaOf(const GroundPatch& patch) {
			double area = 0.0;
			for (const RegionPolygon& polygon : patch.ground) {
				area += geometry::regionAreaSquareMeters(polygon);
			}
			return area;
		}

		// 40 by 10 m with a hole at each end, one of them round an island.
		TEST(WorkedGroundTest, JoiningAtOneEndLeavesTheOtherAsItWas) {
			const RowAxes		rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
			const RegionPolygon island{rectangle(3000, 3000, 5000, 5000), {}};
			const RegionPolygon apart{rectangle(0, 20'000, 5000, 25'000), {}};
			WorkedGround		worked;
			worked.join(
				rows,
				{{rectangle(0, 0, 40'000, 10'000), {hole(2000, 2000, 6000, 6000), hole(30'000, 2000, 34'000, 6000)}}, island, apart}
			);
			ASSERT_EQ(worked.patches().size(), 1U);
			EXPECT_DOUBLE_EQ(areaOf(worked.patches().front()), 400.0 - 16.0 - 16.0 + 4.0 + 25.0);

			const std::vector<RegionPolygon> before = worked.patches().front().ground;

			// Into the far hole, and out past the edge.
			worked.join(rows, {{rectangle(33'000, 3000, 45'000, 5000), {}}});
			ASSERT_EQ(worked.patches().size(), 1U);
			const GroundPatch& patch = worked.patches().front();
			EXPECT_DOUBLE_EQ(areaOf(patch), 397.0 + 2.0 + 10.0);
			EXPECT_EQ(std::ranges::count_if(patch.ground, [&before](const RegionPolygon& each) { return std::ranges::count(before, each) == 1; }), 2)
				<< "the island, and the piece apart";
			const auto large = std::ranges::max_element(patch.ground, {}, [](const RegionPolygon& polygon) {
				return geometry::regionAreaSquareMeters(polygon);
			});
			EXPECT_EQ(large->holes.size(), 2U);
			EXPECT_EQ(std::ranges::count(large->holes, hole(2000, 2000, 6000, 6000)), 1);
		}

		TEST(WorkedGroundTest, AHoleTooSmallToWorkIsFilled) {
			const RowAxes rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
			WorkedGround  worked;
			// 19 mm wide, 9 by 100 cm (by its area alone enough, and wide enough), and 9 by 9 cm.
			worked.join(
				rows, {{rectangle(0, 0, 9000, 9000), {hole(1000, 1000, 1019, 8000), hole(3000, 1000, 3090, 2000), hole(5000, 1000, 5090, 1090)}}}
			);
			ASSERT_EQ(worked.patches().front().ground.size(), 1U);
			EXPECT_EQ(worked.patches().front().ground.front().holes, std::vector<Ring>({hole(3000, 1000, 3090, 2000)}));
		}

	} // namespace
} // namespace fields
