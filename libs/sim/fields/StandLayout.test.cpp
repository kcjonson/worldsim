#include "StandLayout.h"

#include "CropGrowth.h"
#include "RowAxes.h"
#include "WorkedGround.h"

#include <construction/ConstructionPoints.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <numbers>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace fields {
	namespace {

		using geometry::RegionPolygon;
		using geometry::Ring;
		using geometry::Vec2i64;
		using Ground = std::vector<RegionPolygon>;

		constexpr PlantingId   kPlanting = 5;
		constexpr std::int64_t kStandMm = 430;

		Ring rectangle(std::int64_t west, std::int64_t north, std::int64_t east, std::int64_t south) {
			return {{west, north}, {east, north}, {east, south}, {west, south}};
		}

		std::vector<Stand> allIn(const Ground& ground, std::int64_t standMm = kStandMm) {
			return standsIn(ground, kPlanting, standMm, blockOver(ground, standMm));
		}

		void sortByPlace(std::vector<Stand>& stands) {
			std::ranges::sort(stands, {}, [](const Stand& stand) { return std::tuple(stand.row, stand.slot); });
		}

		// A wavy outline some 16 m across with a hole in it, whole and cut in two between opposite corners.
		struct Shape {
			RegionPolygon whole;
			RegionPolygon first;
			RegionPolygon second;

			explicit Shape(double turn) {
				const auto at = [turn](double x, double y) {
					return Vec2i64{
						std::llround(x * std::cos(turn) - y * std::sin(turn)), std::llround(x * std::sin(turn) + y * std::cos(turn))
					};
				};
				constexpr int kCorners = 40;
				for (int corner = 0; corner < kCorners; ++corner) {
					const double angle = 2.0 * std::numbers::pi * corner / kCorners;
					const double radius = 8000.0 * (1.0 + 0.15 * std::sin(3.0 * angle));
					whole.outer.push_back(at(radius * std::cos(angle), radius * std::sin(angle)));
				}
				whole.holes = {{at(-900.0, 3100.0), at(-900.0, 4900.0), at(900.0, 4900.0), at(900.0, 3100.0)}};
				const auto middle = whole.outer.begin() + kCorners / 2;
				first = {Ring(whole.outer.begin(), middle + 1), whole.holes};
				second = {Ring(middle, whole.outer.end()), {}};
				second.outer.push_back(whole.outer.front());
			}
		};

		// Without it a harvest moves the stands it leaves, gives some twice, or passes over those right on the cut.
		TEST(StandLayoutTest, EachStandIsThereOnceAndTheSameWhateverIsCut) {
			for (int degrees = 0; degrees < 360; degrees += 15) {
				SCOPED_TRACE(degrees);
				const Shape				 shape(degrees * std::numbers::pi / 180.0);
				const std::vector<Stand> all = allIn({shape.whole});

				std::set<std::pair<std::int32_t, std::int32_t>> places;
				for (const Stand& stand : all) {
					EXPECT_TRUE(places.emplace(stand.row, stand.slot).second);
				}
				const StandBlock block = blockOver({shape.whole}, kStandMm);
				for (std::int32_t row = block.rows.first - 1; row <= block.rows.end; ++row) {
					for (std::int32_t slot = block.slots.first - 1; slot <= block.slots.end; ++slot) {
						const Vec2i64 middle{slot * kStandMm + kStandMm / 2, row * kStandMm + kStandMm / 2};
						const auto	  where = geometry::pointInRegion(middle, shape.whole);
						if (where != geometry::PointInPolygon::OnBoundary) {
							EXPECT_EQ(places.contains({row, slot}), where == geometry::PointInPolygon::Inside) << row << ", " << slot;
						}
					}
				}

				std::vector<Stand>		 parts = allIn({shape.first});
				const std::vector<Stand> rest = allIn({shape.second});
				EXPECT_FALSE(rest.empty());
				parts.insert(parts.end(), rest.begin(), rest.end());
				sortByPlace(parts);
				EXPECT_TRUE(parts == all);
			}
		}

		// Without it stands come and go along the edge of a harvest in other rows than the sowing's, where the cuts are rounded.
		TEST(StandLayoutTest, CutsInOtherRowsChangeNoStandAwayFromThem) {
			constexpr std::int64_t kRoundedMm = 2;
			constexpr GroundUse	   kSown{.state = GroundState::Sown, .planting = kPlanting};
			const RowAxes		   cutIn{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 20'000};
			// Of a field of 16 by 9 m. Nothing they leave is too small to work, which would go with them.
			const std::vector<Ring> cuts{
				rectangle(-100, -100, 7000, 1500),
				rectangle(7000, -100, 16'100, 1500),
				rectangle(4000, 1500, 9000, 3000),
				rectangle(-100, 3000, 16'100, 4500),
				rectangle(9000, 1500, 16'100, 3000),
				rectangle(-100, 1500, 4000, 3000),
			};
			for (const std::int32_t rowMillidegrees : {51'700, 97'300, 221'000}) {
				SCOPED_TRACE(rowMillidegrees);
				const RowAxes sownIn{.frame = cutIn.frame, .origin = {-1234, 567}, .rowMillidegrees = rowMillidegrees};
				WorkedGround  worked;
				worked.join(cutIn, {{rectangle(0, 0, 16'000, 9000), {}}});
				worked.move(sownIn, {{rectangle(-30'000, -30'000, 30'000, 30'000), {}}}, {.state = GroundState::Tilled}, kSown);
				const auto sownGround = [&worked, &kSown]() -> Ground {
					const auto patch = std::ranges::find(worked.patches(), kSown, &GroundPatch::use);
					return patch != worked.patches().end() ? patch->ground : Ground{};
				};
				const Ground field = sownGround();
				ASSERT_EQ(field.size(), 1U);
				const std::vector<Stand> all = allIn(field);
				EXPECT_GT(all.size(), 700U);

				Ground gone;
				for (const Ring& cut : cuts) {
					SCOPED_TRACE(gone.size());
					worked.move(cutIn, {{cut, {}}}, kSown, {.state = GroundState::Worked});
					gone.push_back(movedToRows(cutIn, sownIn, cut).value());

					const auto middleOf = [](const Stand& stand) {
						return Vec2i64{stand.slot * kStandMm + kStandMm / 2, stand.row * kStandMm + kStandMm / 2};
					};
					const auto isByAnEdge = [&](const Stand& stand) {
						const auto touches = [middle = middleOf(stand)](const RegionPolygon& polygon) {
							return geometry::vertexTouchesRegion(middle, polygon, kRoundedMm);
						};
						return touches(field.front()) || std::ranges::any_of(gone, touches);
					};
					const std::vector<Stand> left = allIn(sownGround());
					for (const Stand& stand : all) {
						const bool isCut = std::ranges::any_of(gone, [middle = middleOf(stand)](const RegionPolygon& polygon) {
							return geometry::pointInRegion(middle, polygon) == geometry::PointInPolygon::Inside;
						});
						if (!isByAnEdge(stand)) {
							EXPECT_EQ(std::ranges::count(left, stand), isCut ? 0 : 1) << stand.row << ", " << stand.slot;
						}
					}
					for (const Stand& stand : left) {
						EXPECT_TRUE(std::ranges::count(all, stand) == 1 || isByAnEdge(stand)) << stand.row << ", " << stand.slot;
					}
				}
			}
		}

		// Without it a large patch can't be done a part at a time.
		TEST(StandLayoutTest, BlocksGiveTheStandsOfTheWhole) {
			const Ground			 ground{Shape(0.3).whole};
			const StandBlock		 block = blockOver(ground, kStandMm);
			const std::vector<Stand> all = allIn(ground);

			std::vector<Stand> byRows;
			for (std::int32_t row = block.rows.first; row < block.rows.end; row += 7) {
				const std::vector<Stand> some = standsIn(
					ground, kPlanting, kStandMm, {.rows = {.first = row, .end = std::min(row + 7, block.rows.end)}, .slots = block.slots}
				);
				byRows.insert(byRows.end(), some.begin(), some.end());
			}
			EXPECT_TRUE(byRows == all) << "in the same order too";

			std::vector<Stand> bySlots;
			for (std::int32_t slot = block.slots.first; slot < block.slots.end; slot += 7) {
				const std::vector<Stand> some = standsIn(
					ground, kPlanting, kStandMm, {.rows = block.rows, .slots = {.first = slot, .end = std::min(slot + 7, block.slots.end)}}
				);
				bySlots.insert(bySlots.end(), some.begin(), some.end());
			}
			sortByPlace(bySlots);
			EXPECT_TRUE(bySlots == all);
		}

		// Without it a row ends in a stand that is mostly off the field.
		TEST(StandLayoutTest, ARowEndsBareWhereUnderHalfAStandFits) {
			const auto along = [](std::int64_t from, std::int64_t to) {
				return allIn({{rectangle(from, 0, to, 1000), {}}}, 1000).size();
			};
			EXPECT_EQ(along(0, 5400), 5U);
			EXPECT_EQ(along(0, 5600), 6U);
			EXPECT_EQ(along(0, 5500) + along(5500, 9000), 9U) << "the sixth is in one of them";
			EXPECT_TRUE(allIn({}).empty());
		}

		// Without it a field stands in ranks of one drawing, and changes stage in a day.
		TEST(StandLayoutTest, StandsDifferWithinTheirLimits) {
			constexpr std::int64_t	 kWide = 1000;
			const Ground			 ground{{rectangle(-15'000, -15'000, 15'000, 15'000), {}}};
			const std::vector<Stand> stands = allIn(ground, kWide);
			ASSERT_EQ(stands.size(), 900U);
			std::array<int, 3> ofVariant{};
			int				   early = 0;
			int				   late = 0;
			for (const Stand& stand : stands) {
				const Vec2i64 off = stand.at - Vec2i64{stand.slot * kWide + kWide / 2, stand.row * kWide + kWide / 2};
				EXPECT_LE(std::max(std::abs(off.x), std::abs(off.y)), 100);
				EXPECT_NEAR(stand.size, 1.0F, 0.0501F);
				EXPECT_LE(std::abs(stand.ahead), kMostAhead) << "a ripe planting would have a green stand in it";
				++ofVariant.at(variantOf(stand, 3));
				early += stand.ahead > kMostAhead / 2.0F ? 1 : 0;
				late += stand.ahead < -kMostAhead / 2.0F ? 1 : 0;
			}
			EXPECT_GT(std::ranges::min(ofVariant), 200);
			EXPECT_GT(std::min(early, late), 150);
			EXPECT_FALSE(standsIn(ground, kPlanting + 1, kWide, blockOver(ground, kWide)) == stands);
		}

	} // namespace
} // namespace fields
