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

		// The ground of all the patches as one, each of them in the same rows.
		std::vector<RegionPolygon> asOne(const WorkedGround& worked) {
			std::vector<std::vector<Ring>> fills;
			for (const GroundPatch& patch : worked.patches()) {
				std::vector<Ring>& rings = fills.emplace_back();
				for (const RegionPolygon& polygon : patch.ground) {
					rings.push_back(polygon.outer);
					rings.insert(rings.end(), polygon.holes.begin(), polygon.holes.end());
				}
			}
			return geometry::unionOfFills(geometry::snapRounded(std::move(fills)), geometry::OutlineDetail::Exact);
		}

		constexpr std::int64_t kBandMm = 1000;

		// The bands worked over a field, out past its sides, in whichever rows it is worked.
		struct Bands {
			std::int64_t west = 0;
			std::int64_t east = 0;
			std::int64_t north = 0;
			std::int64_t count = 0;

			explicit Bands(const Ring& outline) {
				constexpr std::int64_t	kPastMm = 100;
				const geometry::TreeBox box = boxOf(outline);
				west = static_cast<std::int64_t>(box.lowX) - kPastMm;
				east = static_cast<std::int64_t>(box.highX) + kPastMm;
				north = static_cast<std::int64_t>(box.lowY) - kPastMm;
				count = (static_cast<std::int64_t>(box.highY) + kPastMm - north) / kBandMm + 1;
			}

			[[nodiscard]] std::int64_t line(std::int64_t band) const { return north + band * kBandMm; }
			// Where the first of two to work a band stops: a quarter, a half, or three quarters along it.
			[[nodiscard]] std::int64_t stop(std::int64_t band) const { return west + (east - west) * (band % 3 + 1) / 4; }
			[[nodiscard]] std::vector<RegionPolygon> part(std::int64_t band, std::int64_t from, std::int64_t to) const {
				return {{rectangle(from, line(band), to, line(band + 1)), {}}};
			}
		};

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

		// Without it a field loses ground each time round, or a corner of it is sown and bare at once, or slits and crumbs pile up
		// in it. The rows it is sown in may be the ones it was tilled in, others, or those of a field drawn from somewhere else.
		TEST(WorkedGroundTest, GroundGoesRoundItsUsesWithNoneLostOrDoubled) {
			const world::Frame& frame = construction::test::drawing::landingFrame();
			const world::Frame	other = world::Frame::at(frame.point(geometry::Vec2i64{900'000, -400'000}));
			const RowAxes		tilledIn{.frame = frame, .origin = {3000, 1000}, .rowMillidegrees = 20'000};
			const RegionPolygon tilled{rectangle(0, 0, 20'000, 10'000), {hole(4000, 4000, 6000, 6000)}};
			constexpr double	kWhole = 200.0 - 4.0;
			// Each time the ground goes into other rows its outline is rounded to a millimetre, and nothing else: the edges
			// inside it are on the lines it is cut on. So it is off by that much along the sides of the field and the hole.
			constexpr double kRoundedEachTime = (60.0 + 8.0) * 0.001;
			for (const RowAxes& sownIn :
				 {tilledIn,
				  RowAxes{.frame = frame, .origin = {-2000, 500}, .rowMillidegrees = 53'000},
				  RowAxes{.frame = other, .origin = {100, 200}, .rowMillidegrees = 117'000}}) {
				SCOPED_TRACE(sownIn.rowMillidegrees);
				const bool	 isTurned = sownIn != tilledIn;
				const Bands	 tillBands(tilled.outer);
				const Bands	 sowBands(movedToRows(tilledIn, sownIn, tilled).value().outer);
				double		 allowed = 1.0e-6;
				WorkedGround worked;
				worked.join(tilledIn, {tilled});

				// All of the ground is in `rows` by now, worked by `bands`.
				const auto expectWhole = [&](const RowAxes& rows, const Bands& bands) {
					double between = 0.0;
					for (const GroundPatch& patch : worked.patches()) {
						between += areaOf(patch);
					}
					EXPECT_NEAR(between, kWhole, allowed);
					const std::vector<RegionPolygon> covered = asOne(worked);
					double							 area = 0.0;
					for (const RegionPolygon& polygon : covered) {
						area += geometry::regionAreaSquareMeters(polygon);
					}
					EXPECT_NEAR(area, kWhole, allowed);

					// However thin, a slit between two bands has the line between them for a side.
					const RegionPolygon whole = movedToRows(tilledIn, rows, tilled).value();
					int					slit = 0;
					for (std::int64_t band = 1; band < bands.count; ++band) {
						for (std::int64_t along = bands.west; along < bands.east; along += 100) {
							const geometry::Vec2i64 point{along, bands.line(band)};
							if (geometry::pointInRegion(point, whole) != geometry::PointInPolygon::Inside ||
								geometry::vertexTouchesRegion(point, whole, 20)) {
								continue;
							}
							slit += std::ranges::any_of(
										covered,
										[&point](const RegionPolygon& polygon) {
											return geometry::pointInRegion(point, polygon) == geometry::PointInPolygon::Inside;
										}
									)
										? 0
										: 1;
						}
					}
					EXPECT_EQ(slit, 0) << "places on the lines between bands, 10 cm apart";
				};

				for (PlantingId round = 0; round < 3; ++round) {
					SCOPED_TRACE(round);
					const PlantingId first = 2 * round + 1;
					const PlantingId second = first + 1;
					for (std::int64_t band = 0; band < sowBands.count; ++band) {
						worked.move(sownIn, sowBands.part(band, sowBands.west, sowBands.stop(band)), kTilled, sown(first));
					}
					for (std::int64_t band = 0; band < sowBands.count; ++band) {
						worked.move(sownIn, sowBands.part(band, sowBands.stop(band), sowBands.east), kTilled, sown(second));
					}
					allowed += isTurned ? kRoundedEachTime : 0.0;
					EXPECT_EQ(areaOf(worked, kTilled), 0.0);
					EXPECT_GT(areaOf(worked, sown(first)), 50.0);
					EXPECT_GT(areaOf(worked, sown(second)), 50.0);
					expectWhole(sownIn, sowBands);

					// One is cut, and the other dies back.
					const double left = areaOf(worked, sown(second));
					for (std::int64_t band = 0; band < sowBands.count; ++band) {
						worked.move(sownIn, sowBands.part(band, sowBands.west, sowBands.east), sown(first), kWorked);
					}
					EXPECT_EQ(areaOf(worked, sown(first)), 0.0);
					EXPECT_EQ(areaOf(worked, sown(second)), left) << "the cut went over it too";
					worked.endPlanting(second);
					EXPECT_EQ(areaOf(worked, sown(second)), 0.0);
					expectWhole(sownIn, sowBands);

					for (std::int64_t band = 0; band < tillBands.count; ++band) {
						worked.move(tilledIn, tillBands.part(band, tillBands.west, tillBands.east), kWorked, kTilled);
					}
					allowed += isTurned ? kRoundedEachTime : 0.0;
					EXPECT_EQ(areaOf(worked, kWorked), 0.0);
					expectWhole(tilledIn, tillBands);

					// The eight it began with, and one that rounding left wherever a line cut on crosses the sides of the field and
					// the hole, at four places at most. So they don't grow with the rounds.
					std::size_t corners = 0;
					for (const RegionPolygon& polygon : worked.patches().front().ground) {
						for (const Ring& ring : geometry::RegionRings(polygon)) {
							corners += ring.size();
						}
					}
					EXPECT_LE(corners, 8U + (isTurned ? 4U * static_cast<std::size_t>(sowBands.count + tillBands.count) : 0U));
				}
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

		// Without it what a sower did is lost when the next band is tilled beside him, or ground he had no seed for is sown.
		TEST(WorkedGroundTest, GroundTilledBesideASowerStaysTilled) {
			struct Case {
				std::int32_t tilledFirst = 0;
				std::int32_t tilledLater = 0;
				std::int64_t lowY = 0; // of his ground, in a strip 1.05 m wide from 1.05 m
				std::int64_t highY = 0;
			};
			for (const Case& each : {Case{1, 2, 1050, 2000}, Case{2, 1, 2000, 2100}}) {
				for (const bool isBackward : {false, true}) {
					SCOPED_TRACE(each.tilledFirst * 10 + (isBackward ? 1 : 0));
					WorkedGround worked;
					const auto	 till = [&worked](std::int32_t band) {
						  const Stretch whole = stretchIn(band, false);
						  worked.join(whole.rows, {whole.ground});
					};
					till(each.tilledFirst);
					Stretch stretch = stretchIn(1, isBackward);
					stretch.strip.work = StripWork::Sow;
					stretch.size.widthMm = 1050;
					stretch.ground = {rectangle(0, each.lowY, 10'000, each.highY), {}};
					const StripKey strip = stretch.strip;
					worked.begin(std::move(stretch));
					ASSERT_TRUE(worked.moveOn(1, strip, 5000.0));
					till(each.tilledLater);
					worked.end(strip);
					std::vector<geometry::RegionPolygon> sown;
					EXPECT_EQ(
						worked.joinEnded([&sown](const Stretch&, const std::vector<geometry::RegionPolygon>& ground) { sown = ground; }), strip
					);
					ASSERT_EQ(sown.size(), 1U);
					const geometry::TreeBox box = boxOf(sown.front().outer);
					EXPECT_EQ(box.lowX, isBackward ? 5000.0 : 0.0);
					EXPECT_EQ(box.highX, isBackward ? 10'000.0 : 5000.0);
					EXPECT_EQ(box.lowY, static_cast<double>(each.lowY));
					EXPECT_EQ(box.highY, static_cast<double>(each.highY));
					EXPECT_NEAR(geometry::regionAreaSquareMeters(sown.front()), 0.005 * static_cast<double>(each.highY - each.lowY), 1e-9);
				}
			}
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
