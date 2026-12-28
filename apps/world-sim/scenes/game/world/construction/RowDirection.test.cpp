#include "scenes/game/world/construction/RowDirection.h"

#include <assets/ConstructionRegistry.h>
#include <polygon/Polygon.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <vector>

namespace world_sim {
	namespace {

		TEST(RowDirectionTest, RowsRunAlongTheLongestEdge) {
			EXPECT_EQ(rowsAlongLongestEdge({{0, 0}, {20'000, 0}, {20'000, 8000}, {0, 8000}}), 0);
			EXPECT_EQ(rowsAlongLongestEdge({{0, 0}, {8000, 0}, {8000, 20'000}, {0, 20'000}}), 90'000);
			EXPECT_EQ(rowsAlongLongestEdge({{0, 0}, {10'000, 10'000}, {0, 10'000}}), 45'000);
			EXPECT_EQ(rowsAlongLongestEdge({{0, 0}, {10'000, -10'000}, {10'000, 0}}), 135'000) << "no front end, so never past half a turn";
			EXPECT_EQ(rowsAlongLongestEdge({{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}}), 0) << "of two as long, the first drawn";
			EXPECT_EQ(rowsAlongLongestEdge({{0, 0}, {0, 8000}, {8000, 8000}, {8000, 0}}), 90'000);
		}

		TEST(RowDirectionTest, EdgesThatRunOnInOneLineCountAsOne) {
			// The east side is 12 m in three pieces, one of them from the last corner to the first and on; the south 10 m.
			const geometry::Ring ring{{10'000, 5000}, {10'000, 9000}, {10'000, 12'000}, {0, 12'000}, {3000, 0}, {10'000, 0}};
			EXPECT_EQ(rowsAlongLongestEdge({{10'000, 5000}, {10'000, 9000}, {10'000, 12'000}, {0, 12'000}, {0, 6000}, {10'000, 0}}), 90'000);
			EXPECT_EQ(rowsAlongLongestEdge(ring), 104'036) << "the slanted side is 12.369 m, a little longer";
		}

		TEST(RowDirectionTest, KeysGoToTheNextStopRoundHalfATurn) {
			const assets::SnappingConfig snapping;
			EXPECT_EQ(steppedRows(0, 1, snapping, false), 15'000);
			EXPECT_EQ(steppedRows(37'120, 1, snapping, false), 45'000);
			EXPECT_EQ(steppedRows(37'120, -1, snapping, false), 30'000);
			EXPECT_EQ(steppedRows(165'000, 1, snapping, false), 0);
			EXPECT_EQ(steppedRows(0, -1, snapping, false), 165'000);
			EXPECT_EQ(steppedRows(37'120, 1, snapping, true), 38'120);
			EXPECT_EQ(steppedRows(0, -1, snapping, true), 179'000);
		}

		TEST(RowDirectionTest, RowsPointedAtTakeTheSameStops) {
			const assets::SnappingConfig snapping;
			EXPECT_EQ(rowsAlong({10.0F, 2.0F}, snapping, false), 15'000);
			EXPECT_EQ(rowsAlong({-10.0F, -2.0F}, snapping, false), 15'000);
			EXPECT_EQ(rowsAlong({0.0F, -5.0F}, snapping, true), 90'000);
			EXPECT_EQ(rowDirectionText(179'600), "0\xC2\xB0");
			EXPECT_EQ(rowDirectionText(15'000), "15\xC2\xB0");
		}

		TEST(RowDirectionTest, RowLinesAreCutByTheOutline) {
			const std::vector<RowLine> square = rowLines({{0, 0}, {10'000, 0}, {10'000, 4000}, {0, 4000}}, 0, 1.0);
			ASSERT_EQ(square.size(), 4U);
			EXPECT_NEAR(square[0][0].y, 0.5F, 1e-4F);
			EXPECT_NEAR(square[3][0].y, 3.5F, 1e-4F);
			for (const RowLine& line : square) {
				EXPECT_NEAR(std::abs(line[1].x - line[0].x), 10.0F, 1e-4F);
			}

			// A U open to the south: the rows below its bar are in two pieces.
			const geometry::Ring notched{{0, 0}, {9000, 0}, {9000, 4000}, {6000, 4000}, {6000, 2000}, {3000, 2000}, {3000, 4000}, {0, 4000}};
			EXPECT_EQ(rowLines(notched, 0, 1.0).size(), 6U);
			// The other way they run at x = 8, 6, 4, and 2, one of them along the side of the notch.
			const std::vector<RowLine> across = rowLines(notched, 90'000, 2.0);
			EXPECT_EQ(across.size(), 4U);
			for (const RowLine& line : across) {
				EXPECT_GE(line[0].x, -1e-3F);
				EXPECT_LE(line[0].x, 9.001F);
				EXPECT_LE(std::abs(line[1].y - line[0].y), 4.001F);
			}
		}

	} // namespace
} // namespace world_sim
