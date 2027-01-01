#include "WorkedGround.h"

#include "FieldConfig.h"

#include <boolean/RingBoolean.h>
#include <construction/ConstructionPoints.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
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

		constexpr GroundUse kTilled{.state = GroundState::Tilled};
		constexpr GroundUse kWorked{.state = GroundState::Worked};

		constexpr GroundUse sown(PlantingId planting) {
			return {.state = GroundState::Sown, .planting = planting};
		}

		double areaOf(const WorkedGround& worked, const GroundUse& use) {
			double area = 0.0;
			for (const GroundPatch& patch : worked.patches()) {
				area += patch.use == use ? areaOf(patch) : 0.0;
			}
			return area;
		}

		// Of all the patches as one, in the axes of the first. Less than they have between them where two share ground.
		double areaCovered(const WorkedGround& worked) {
			std::vector<std::vector<Ring>> fills;
			for (const GroundPatch& patch : worked.patches()) {
				std::vector<Ring>& rings = fills.emplace_back();
				for (const RegionPolygon& polygon : patch.ground) {
					const RegionPolygon moved = movedToRows(patch.rows, worked.patches().front().rows, polygon).value();
					rings.push_back(moved.outer);
					rings.insert(rings.end(), moved.holes.begin(), moved.holes.end());
				}
			}
			double area = 0.0;
			for (const RegionPolygon& polygon : geometry::unionOfFills(geometry::snapRounded(std::move(fills)))) {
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

		// Without it a field loses ground each time round, or a corner of it is sown and bare at once, and is sown again. The rows
		// it is sown in may be the ones it was tilled in, others, or those of a field drawn from somewhere else.
		TEST(WorkedGroundTest, GroundMovesBetweenUsesWithNoneLostOrDoubled) {
			constexpr double	kWhole = 200.0 - 4.0;
			const world::Frame& frame = construction::test::drawing::landingFrame();
			const world::Frame	other = world::Frame::at(frame.point(geometry::Vec2i64{900'000, -400'000}));
			const RowAxes		tilledIn{.frame = frame, .origin = {3000, 1000}, .rowMillidegrees = 20'000};
			const RegionPolygon tilled{rectangle(0, 0, 20'000, 10'000), {hole(4000, 4000, 6000, 6000)}};
			struct Case {
				RowAxes rows;
				double	rounding; // square metres, of some 400 m of edges cut
			};
			for (const Case& each :
				 {Case{tilledIn, 1.0e-6},
				  Case{{.frame = frame, .origin = {-2000, 500}, .rowMillidegrees = 53'000}, 0.5},
				  Case{{.frame = other, .origin = {100, 200}, .rowMillidegrees = 117'000}, 0.5}}) {
				SCOPED_TRACE(each.rows.rowMillidegrees);
				WorkedGround worked;
				worked.join(tilledIn, {tilled});
				const auto expectWhole = [&] {
					double between = 0.0;
					for (const GroundPatch& patch : worked.patches()) {
						between += areaOf(patch);
					}
					EXPECT_NEAR(between, kWhole, each.rounding);
					EXPECT_NEAR(areaCovered(worked), kWhole, each.rounding);
				};

				// A band at a time, each to its own stop, and then the rest of each on another day.
				const geometry::TreeBox box = boxOf(movedToRows(tilledIn, each.rows, tilled).value().outer);
				const auto				west = static_cast<std::int64_t>(box.lowX) - 100;
				const auto				east = static_cast<std::int64_t>(box.highX) + 100;
				const auto				north = static_cast<std::int64_t>(box.lowY) - 100;
				const auto				south = static_cast<std::int64_t>(box.highY) + 100;
				for (const PlantingId planting : {PlantingId{1}, PlantingId{2}}) {
					std::int64_t share = 1;
					for (std::int64_t band = north; band < south; band += 1000, share = share % 3 + 1) {
						const std::int64_t stop = planting == 1 ? west + (east - west) * share / 4 : east;
						worked.move(each.rows, {{rectangle(west, band, stop, band + 1000), {}}}, kTilled, sown(planting));
					}
					expectWhole();
				}
				EXPECT_EQ(areaOf(worked, kTilled), 0.0) << "what is too small to work is left behind";
				EXPECT_GT(areaOf(worked, sown(1)), 50.0);
				EXPECT_GT(areaOf(worked, sown(2)), 50.0);

				// Half of one is cut, and the other dies back.
				const double second = areaOf(worked, sown(2));
				worked.move(each.rows, {{rectangle(west, north, east, (north + south) / 2), {}}}, sown(1), kWorked);
				expectWhole();
				EXPECT_EQ(areaOf(worked, sown(2)), second) << "the cut went over it too";
				worked.endPlanting(2);
				expectWhole();
				EXPECT_EQ(areaOf(worked, sown(2)), 0.0);
				EXPECT_NEAR(areaOf(worked, sown(1)) + areaOf(worked, kWorked), kWhole, each.rounding);
			}
		}

		// Without it two days' sowings ripen as one, or what is drawn and cut from a patch is not made again where it changed.
		TEST(WorkedGroundTest, OnlyGroundOfOneUseAndPlantingJoins) {
			const RowAxes rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
			WorkedGround  worked;
			worked.join(rows, {{rectangle(0, 0, 10'000, 4000), {}}});
			worked.move(rows, {{rectangle(0, 0, 10'000, 1000), {}}}, kTilled, sown(1));
			worked.move(rows, {{rectangle(0, 1000, 10'000, 2000), {}}}, kTilled, sown(2));
			ASSERT_EQ(worked.patches().size(), 3U);
			const std::vector<GroundPatch> before = worked.patches();
			static_cast<void>(worked.takeJoined());

			worked.move(rows, {{rectangle(0, 2000, 10'000, 3000), {}}}, kTilled, sown(1));
			ASSERT_EQ(worked.patches().size(), 3U);
			EXPECT_NE(worked.patches()[0].revision, before[0].revision);
			EXPECT_NE(worked.patches()[1].revision, before[1].revision);
			EXPECT_EQ(worked.patches()[2].revision, before[2].revision);
			EXPECT_DOUBLE_EQ(areaOf(worked, kTilled), 10.0);
			EXPECT_DOUBLE_EQ(areaOf(worked, sown(1)), 20.0);
			EXPECT_DOUBLE_EQ(areaOf(worked, sown(2)), 10.0);
			const std::vector<WorkedGround::Joined> since = worked.takeJoined();
			ASSERT_EQ(since.size(), 1U);
			EXPECT_EQ(since.front().patch, 1U);
			EXPECT_EQ(since.front().box.lowY, 2000.0);

			worked.move(rows, {{rectangle(0, 0, 10'000, 4000), {}}}, sown(3), kWorked);
			EXPECT_EQ(worked.patches().size(), 3U) << "there is none of it to move";
			EXPECT_TRUE(worked.takeJoined().empty());
		}

		// Without it the mesh of ground that is gone is drawn along another field's rows until the next is made.
		TEST(WorkedGroundTest, APatchWithNoneLeftKeepsItsPlaceAndRows) {
			const RowAxes rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
			const RowAxes turned{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 90'000};
			WorkedGround  worked;
			worked.join(rows, {{rectangle(0, 0, 10'000, 1000), {}}});
			worked.move(rows, {{rectangle(0, 0, 10'000, 1000), {}}}, kTilled, sown(1));
			ASSERT_EQ(worked.patches().size(), 2U);
			EXPECT_TRUE(worked.patches()[0].ground.empty());
			const std::uint64_t emptied = worked.patches()[0].revision;

			worked.join(turned, {{rectangle(20'000, 0, 30'000, 1000), {}}});
			ASSERT_EQ(worked.patches().size(), 3U);
			EXPECT_EQ(worked.patches()[0].rows, rows);
			EXPECT_EQ(worked.patches()[0].revision, emptied);
			worked.join(rows, {{rectangle(0, 5000, 10'000, 6000), {}}});
			EXPECT_EQ(worked.patches().size(), 3U) << "the same use in the same rows goes back into it";
			EXPECT_EQ(worked.patches()[0].ground.size(), 1U);
			EXPECT_GT(worked.patches()[0].revision, emptied);
		}

		// Without it a rim nobody is ever sent to stays Tilled round a field that is sown, more of it each year.
		TEST(WorkedGroundTest, WhatIsLeftTooSmallToWorkGoesWithTheRest) {
			const RowAxes rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
			WorkedGround  worked;
			worked.join(rows, {{rectangle(0, 0, 10'000, 1015), {}}, {rectangle(0, 5000, 10'000, 6000), {}}});
			worked.move(rows, {{rectangle(0, 0, 10'000, 1000), {}}}, kTilled, sown(1));
			EXPECT_DOUBLE_EQ(areaOf(worked, sown(1)), 10.15);
			EXPECT_DOUBLE_EQ(areaOf(worked, kTilled), 10.0);
			ASSERT_EQ(worked.patches().size(), 2U);
			EXPECT_EQ(worked.patches()[1].ground.size(), 1U);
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
