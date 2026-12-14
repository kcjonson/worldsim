#include "DayPhase.h"

#include <gtest/gtest.h>

#include <numbers>

namespace ecs {
	namespace {

		constexpr double kDegree = std::numbers::pi / 180.0;

		// The hour angle goes with the mean time, as on a planet spinning forwards.
		worldgen::SunState sunAt(double elevationDegrees, double hourAngleDegrees, double sunriseHourAngleDegrees = 90.0) {
			return {
				.hourAngleRadians = hourAngleDegrees * kDegree,
				.localMeanTimeFraction = (hourAngleDegrees / 360.0) + 0.5,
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

		TEST(DayPhaseTest, ASunThatNeverSetsIsPolarDayAndOneThatNeverRisesStillHasTwilight) {
			EXPECT_EQ(dayPhaseOf(sunAt(-2.0, 180.0, 180.0), kCivilTwilightElevationRadians), DayPhase::PolarDay);
			EXPECT_EQ(dayPhaseOf(sunAt(-1.0, -1.0, 0.0), kCivilTwilightElevationRadians), DayPhase::Dawn) << "a polar-winter noon";
			EXPECT_EQ(dayPhaseOf(sunAt(-4.0, 1.0, 0.0), kCivilTwilightElevationRadians), DayPhase::Dusk);
			EXPECT_EQ(dayPhaseOf(sunAt(-10.0, 0.0, 0.0), kCivilTwilightElevationRadians), DayPhase::PolarNight);
			EXPECT_FALSE(isNight(dayPhaseOf(sunAt(-1.0, -1.0, 0.0), kCivilTwilightElevationRadians)));
			EXPECT_TRUE(isNight(DayPhase::PolarNight));
			EXPECT_TRUE(isNight(DayPhase::Night));
			EXPECT_FALSE(isNight(DayPhase::Dusk));
			EXPECT_FALSE(isNight(DayPhase::PolarDay));
		}

		// A planet spinning against its orbit faster than it goes round has its sun cross the sky the other way: the hour
		// angle is positive in the morning, and the mean time still says which side of noon it is.
		TEST(DayPhaseTest, MorningIsBeforeNoonByTheMeanTimeWhicheverWayTheSunCrosses) {
			worldgen::SunState backwards = sunAt(-3.0, 95.0);
			backwards.localMeanTimeFraction = 0.24;
			EXPECT_EQ(dayPhaseOf(backwards, kCivilTwilightElevationRadians), DayPhase::Dawn);
			backwards.hourAngleRadians = -95.0 * kDegree;
			backwards.localMeanTimeFraction = 0.76;
			EXPECT_EQ(dayPhaseOf(backwards, kCivilTwilightElevationRadians), DayPhase::Dusk);
		}

	} // namespace
} // namespace ecs
