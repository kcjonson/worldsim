#include "WorkedGround.h"

#include "FieldConfig.h"

#include <construction/ConstructionPoints.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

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

		// A slanted edge that rounds to two corners a millimetre apart, the second of them on a band's line.
		TEST(WorkedGroundTest, AnEdgeAlongTheRowsKeepsItsLine) {
			Ring ring{{3288, 4999}, {3288, 5000}, {6956, 5000}, {6956, 4000}, {2631, 4000}};
			std::ranges::reverse(ring);
			for (std::size_t start = 0; start < ring.size(); ++start) {
				std::vector<RegionPolygon> ground{{ring, {}}};
				simplifyWorked(ground);
				ASSERT_EQ(ground.size(), 1U);
				EXPECT_EQ(ground.front().outer.size(), 4U);
				EXPECT_EQ(std::ranges::count(ground.front().outer, geometry::Vec2i64{3288, 5000}), 1) << "from corner " << start;
				std::ranges::rotate(ring, ring.begin() + 1);
			}
		}

		// Without it what is kept from the ground is made again whole at every join, or not at all.
		TEST(WorkedGroundTest, TellsWhereGroundWasJoinedSince) {
			const RowAxes	first{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
			const RowAxes	turned{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 30'000};
			WorkedGround	worked;
			worked.join(first, {{rectangle(0, 0, 1000, 1000), {}}});
			EXPECT_EQ(worked.takeJoined().size(), 1U);
			worked.join(first, {});
			EXPECT_TRUE(worked.takeJoined().empty());
			worked.join(turned, {{rectangle(0, 2000, 1000, 3000), {}}, {rectangle(5000, 2000, 6000, 3000), {}}});
			const std::vector<WorkedGround::Joined> since = worked.takeJoined();
			ASSERT_EQ(since.size(), 2U);
			EXPECT_EQ(worked.patches()[since[1].patch].rows, turned);
			EXPECT_EQ(since[1].box.lowX, 5000.0);
			EXPECT_EQ(since[1].box.highY, 3000.0);
			EXPECT_TRUE(worked.takeJoined().empty()) << "they pile up for as long as the game lasts";
		}

		// What is drawn of a patch is made again when its revision moves, and only then.
		TEST(WorkedGroundTest, AJoinMovesTheRevisionOfItsOwnPatchAlone) {
			const RowAxes first{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
			const RowAxes turned{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 30'000};
			WorkedGround  worked;
			worked.join(first, {{rectangle(0, 0, 1000, 1000), {}}});
			worked.join(turned, {{rectangle(0, 2000, 1000, 3000), {}}});
			const std::uint64_t firstBefore = worked.patches()[0].revision;
			const std::uint64_t turnedBefore = worked.patches()[1].revision;
			worked.join(first, {});
			EXPECT_EQ(worked.patches()[0].revision, firstBefore);
			worked.join(first, {{rectangle(1000, 0, 2000, 1000), {}}});
			EXPECT_NE(worked.patches()[0].revision, firstBefore);
			EXPECT_EQ(worked.patches()[1].revision, turnedBefore);
		}

		// The first strip of a band, in a field of 20 by 5 m.
		Stretch stretchIn(std::int32_t band, bool isBackward) {
			return {
				.strip = {.field = 7, .band = band},
				.worker = 1,
				.rows = {.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0},
				.ground = {rectangle(0, band * 1000, 10'000, (band + 1) * 1000), {}},
				.outline = rectangle(0, 0, 20'000, 5000),
				.from = isBackward ? 10'000 : 0,
				.to = isBackward ? 0 : 10'000,
			};
		}

		// Without it whoever works a band half in a pond is sent into it, or to what lies between two pieces of ground.
		TEST(WorkedGroundTest, TheMiddleAheadIsOfTheWidestGroundThere) {
			// A metre wide as far as 4 m, then the far third of it and a narrower piece at the near side.
			const Ring ground{{0, 0}, {10'000, 0}, {10'000, 100}, {4000, 100}, {4000, 700}, {10'000, 700}, {10'000, 1000}, {0, 1000}};
			Stretch	   stretch{.ground = {ground, {}}, .to = 10'000};
			EXPECT_EQ(stretch.middleAhead(), (geometry::Vec2i64{20, 500}));
			stretch.workedMm = 3990.0;
			EXPECT_EQ(stretch.middleAhead(), (geometry::Vec2i64{4010, 850}));
			stretch.workedMm = 10'000.0;
			EXPECT_EQ(stretch.middleAhead().y, 850);

			stretch = {.ground = {ground, {}}, .from = 10'000, .to = 0};
			EXPECT_EQ(stretch.middleAhead(), (geometry::Vec2i64{9980, 850}));
			stretch.workedMm = 10'000.0;
			EXPECT_EQ(stretch.middleAhead().y, 500);
		}

		// Without it work under half a millimetre a tick never gets anywhere, or goes at another pace at another game speed.
		TEST(WorkedGroundTest, AStretchGoesAsFarInManySmallSteps) {
			for (const bool isBackward : {false, true}) {
				SCOPED_TRACE(isBackward);
				WorkedGround   worked;
				const StripKey strip = stretchIn(0, isBackward).strip;
				worked.begin(stretchIn(0, isBackward));
				for (int step = 0; step < 10'000; ++step) {
					ASSERT_TRUE(worked.moveOn(1, strip, 0.3));
				}
				EXPECT_EQ(worked.stretchOn(strip)->reached(), isBackward ? 7000 : 3000);
				EXPECT_FALSE(worked.moveOn(2, strip, 1.0)) << "it is another's";
				worked.end(strip);
				EXPECT_FALSE(worked.moveOn(1, strip, 1.0)) << "it is ended";
				EXPECT_EQ(worked.joinEnded({}), strip);
				EXPECT_FALSE(worked.moveOn(1, strip, 1.0)) << "it is joined";
				ASSERT_EQ(worked.patches().size(), 1U);
				ASSERT_EQ(worked.patches().front().ground.size(), 1U);
				const geometry::TreeBox box = boxOf(worked.patches().front().ground.front().outer);
				EXPECT_EQ(box.lowX, isBackward ? 7000.0 : 0.0);
				EXPECT_EQ(box.highX, isBackward ? 10'000.0 : 3000.0);
				EXPECT_DOUBLE_EQ(areaOf(worked.patches().front()), 3.0);

				worked.begin(stretchIn(1, isBackward));
				EXPECT_TRUE(worked.moveOn(1, stretchIn(1, isBackward).strip, 1.0e9));
				EXPECT_EQ(worked.stretches().front().reached(), worked.stretches().front().to);
			}
		}

		// Without it twenty colonists who stop at once are all joined in one update, or one at work is joined with them.
		TEST(WorkedGroundTest, EndedStretchesAreJoinedOneAtATime) {
			WorkedGround worked;
			for (const std::int32_t band : {3, 0, 2, 1}) {
				worked.begin(stretchIn(band, false));
				EXPECT_TRUE(worked.moveOn(1, stretchIn(band, false).strip, band == 2 ? 10.0 : 5000.0));
			}
			EXPECT_EQ(worked.joinEnded({}), std::nullopt);
			for (const std::int32_t band : {1, 2, 3}) {
				worked.end(stretchIn(band, false).strip);
			}
			EXPECT_EQ(worked.joinEnded({}), stretchIn(3, false).strip) << "the first begun";
			EXPECT_DOUBLE_EQ(areaOf(worked.patches().front()), 5.0);
			EXPECT_EQ(worked.joinEnded({}), stretchIn(2, false).strip);
			EXPECT_DOUBLE_EQ(areaOf(worked.patches().front()), 5.0) << "a centimetre is no work";
			EXPECT_EQ(worked.joinEnded({}), stretchIn(1, false).strip);
			EXPECT_DOUBLE_EQ(areaOf(worked.patches().front()), 10.0);
			EXPECT_EQ(worked.joinEnded({}), std::nullopt);
			ASSERT_EQ(worked.stretches().size(), 1U);
			EXPECT_EQ(worked.stretches().front().strip, stretchIn(0, false).strip);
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
