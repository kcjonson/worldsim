#include "DayPhase.h"

#include <gtest/gtest.h>

#include <numbers>

namespace ecs {
	namespace {

		constexpr double kDegree = std::numbers::pi / 180.0;

		worldgen::SunState sunAt(double elevationDegrees, double hourAngleDegrees, double sunriseHourAngleDegrees = 90.0) {
			return {
				.hourAngleRadians = hourAngleDegrees * kDegree,
				.elevationRadians = elevationDegrees * kDegree,
				.sunriseHourAngleRadians = sunriseHourAngleDegrees * kDegree,
			};
		}

		TEST(DayPhaseTest, TheSunsElevationAndItsSideOfNoonNameThePhase) {
			EXPECT_EQ(dayPhaseOf(sunAt(30.0, 10.0), kCivilTwilightElevationRadians), DayPhase::Day);
			EXPECT_EQ(dayPhaseOf(sunAt(0.0, -90.0), kCivilTwilightElevationRadians), DayPhase::Day);
			EXPECT_EQ(dayPhaseOf(sunAt(-3.0, -95.0), kCivilTwilightElevationRadians), DayPhase::Dawn);
			EXPECT_EQ(dayPhaseOf(sunAt(-3.0, 95.0), kCivilTwilightElevationRadians), DayPhase::Dusk);
			EXPECT_EQ(dayPhaseOf(sunAt(-5.9, 100.0), kCivilTwilightElevationRadians), DayPhase::Dusk);
			EXPECT_EQ(dayPhaseOf(sunAt(-20.0, 170.0), kCivilTwilightElevationRadians), DayPhase::Night);
		}

		TEST(DayPhaseTest, ASunThatNeitherRisesNorSetsIsPolarWhateverItsHeight) {
			EXPECT_EQ(dayPhaseOf(sunAt(-2.0, 180.0, 180.0), kCivilTwilightElevationRadians), DayPhase::PolarDay);
			EXPECT_EQ(dayPhaseOf(sunAt(-1.0, 0.0, 0.0), kCivilTwilightElevationRadians), DayPhase::PolarNight);
			EXPECT_TRUE(isNight(DayPhase::PolarNight));
			EXPECT_TRUE(isNight(DayPhase::Night));
			EXPECT_FALSE(isNight(DayPhase::Dusk));
			EXPECT_FALSE(isNight(DayPhase::PolarDay));
		}

	} // namespace
} // namespace ecs
