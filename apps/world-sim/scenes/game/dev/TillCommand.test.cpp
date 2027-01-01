#include "scenes/game/dev/TillCommand.h"

#include <construction/ConstructionPoints.test.h>
#include <fields/FieldConfig.h>
#include <fields/FieldStore.h>
#include <fields/WorkedGround.h>

#include <gtest/gtest.h>

namespace world_sim {
	namespace {

		TEST(TillCommandTest, TillsTheAreaAskedFor) {
			const fields::Field field{
				.frame = construction::test::landingFrame(),
				.ring = {{0, 0}, {20'000, 0}, {20'000, 10'000}, {0, 10'000}},
				.rowMillidegrees = 30'000,
				.entity = 7,
			};
			fields::WorkedGround worked;
			const auto			 tilled = [&](double squareMeters) {
				 return till(field, worked, {}, squareMeters);
			};
			EXPECT_NEAR(tilled(37.5).squareMeters, 37.5, 0.05);
			EXPECT_EQ(tilled(0.0).squareMeters, 0.0);
			const Tilled rest = tilled(1000.0);
			EXPECT_NEAR(rest.squareMeters, 162.5, 0.6);
			EXPECT_LE(rest.corners, 10U);
			EXPECT_EQ(tilled(1000.0).squareMeters, 0.0);
		}

		TEST(TillCommandTest, TheLastStripStopsByAreaAndNotByLength) {
			const fields::Field triangle{
				.frame = construction::test::landingFrame(), .ring = {{0, 0}, {10'000, 0}, {10'000, 1000}}, .rowMillidegrees = 0, .entity = 7
			};
			fields::WorkedGround worked;
			EXPECT_NEAR(till(triangle, worked, {}, 2.5).squareMeters, 2.5, 0.05);
		}

		TEST(TillCommandTest, TillsUpToAThinNeck) {
			const fields::Field necked{
				.frame = construction::test::landingFrame(),
				.ring = {{0, 0}, {200, 0}, {200, 500}, {9000, 500}, {9000, 0}, {10'000, 0}, {10'000, 1000}, {9000, 1000}, {9000, 505}, {200, 505}, {200, 1000}, {0, 1000}},
				.rowMillidegrees = 0,
				.entity = 7,
			};
			fields::WorkedGround worked;
			EXPECT_NEAR(till(necked, worked, {}, 0.1).squareMeters, 0.1, 0.002);
		}

	} // namespace
} // namespace world_sim
