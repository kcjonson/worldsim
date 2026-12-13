// The planet clock: the day and the time from the orbit, the sun by place, and the dev moves that only go forward.

#include "TimeSystem.h"

#include "../DayPhase.h"
#include "../TestPlanetClock.test.h"
#include "../World.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <numbers>

namespace ecs {
	namespace {

		constexpr double kHour = kSimulationSecondsPerGameHour;

		TEST(TimeSystemTest, TheClockStartsAtTheLandingAndRollsOverAtMidnight) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClock());
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 1, .minuteOfDay = 6 * 60}));
			EXPECT_NEAR(time.solarDaySeconds(), kSimulationSecondsPerGameDay, 1e-6);

			time.skipTime((18.0 * kHour) - 60.0);
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 1, .minuteOfDay = (23 * 60) + 59}));
			time.skipTime(120.0);
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 2, .minuteOfDay = 1}));
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), (18.0 * kHour) + 60.0);
		}

		TEST(TimeSystemTest, ItRunsAtTheClockRateTimesTheSpeedAndStopsWhenPaused) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClock());
			time.update(1.0F);
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), 60.0) << "a real second at 1x is a game minute";
			time.setSpeed(GameSpeed::VeryFast);
			time.update(1.0F);
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), 660.0);
			time.pause();
			time.update(1.0F);
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), 660.0);
		}

		TEST(TimeSystemTest, ALongDayReadsPastTwentyFourHours) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClockOn(testPlanetOrbit(40.0 * kHour)));
			time.skipTime(30.0 * kHour);
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 1, .minuteOfDay = 36 * 60}));
			time.skipTime(5.0 * kHour);
			EXPECT_EQ(time.clockTime().day, 2);
		}

		TEST(TimeSystemTest, AdvancingToAClockTimeOnlyGoesForwardAndStaysInTheDay) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClock());
			ASSERT_TRUE(time.advanceToClock(20.0 * kHour));
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 1, .minuteOfDay = 20 * 60}));
			ASSERT_TRUE(time.advanceToClock(8.0 * kHour));
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 2, .minuteOfDay = 8 * 60})) << "an earlier time is tomorrow's";
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), 26.0 * kHour);

			EXPECT_FALSE(time.advanceToClock(25.0 * kHour)) << "past a 24-hour day";
			EXPECT_FALSE(time.advanceToClock(-1.0));
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), 26.0 * kHour) << "a refusal moves nothing";
		}

		// The clock's offset from planet time is not a whole number of seconds, so the sum loses its last bits: a clock
		// moved to a minute or to midnight still reads that minute.
		TEST(TimeSystemTest, AClockMovedToAMinuteReadsThatMinute) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClockOn(testPlanetOrbit(86400.02246721434)));
			time.skipTime(1234.567891);
			ASSERT_TRUE(time.advanceToClock(7.0 * kHour));
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 1, .minuteOfDay = 7 * 60}));
			for (int day = 2; day < 40; ++day) {
				time.skipTime(time.solarDaySeconds());
				ASSERT_EQ(time.clockTime(), (ClockTime{.day = day, .minuteOfDay = 7 * 60}));
			}
			time.skipTime(90.0 * kSimulationSecondsPerGameMinute);
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 39, .minuteOfDay = (8 * 60) + 30}));
			ASSERT_TRUE(time.advanceToClock(0.0));
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 40, .minuteOfDay = 0}));
		}

		// A planet whose spin the tides have matched to its orbit has no midnight: Day 1 for good, and the hours count up
		// from 06:00 without end.
		TEST(TimeSystemTest, APlanetWhoseSunStandsStillStaysOnDayOne) {
			worldgen::PlanetOrbit settled = *testPlanetOrbit(kSimulationSecondsPerGameDay);
			worldgen::applyActualSpin(settled, 1.0, 0.0);
			ASSERT_EQ(settled.solarDaysPerOrbit, 0.0);
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClockOn(std::make_shared<const worldgen::PlanetOrbit>(settled)));
			time.skipTime(100.0 * kHour);
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 1, .minuteOfDay = 106 * 60}));
			EXPECT_EQ(time.solarDaySeconds(), std::numeric_limits<double>::infinity());
			EXPECT_DOUBLE_EQ(time.localHoursAt({0.0F, 0.0F}), 106.0);
			EXPECT_FALSE(time.advanceToClock(8.0 * kHour)) << "there is no next 08:00";
		}

		// The test planet lands on the equator at an equinox at 06:00 there, so its sun is rising, stands overhead at noon
		// and is down at midnight.
		TEST(TimeSystemTest, TheSunFollowsTheClockAtTheLanding) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClock());
			const world::WorldPosition landing{0.0F, 0.0F};
			constexpr double		   kTenMinutesOfHourAngle = std::numbers::pi / 72.0;
			EXPECT_NEAR(time.sunAt(landing).elevationRadians, 0.0, kTenMinutesOfHourAngle);
			EXPECT_NEAR(time.localHoursAt(landing), 6.0, 1e-6);

			ASSERT_TRUE(time.advanceToClock(12.0 * kHour));
			EXPECT_EQ(dayPhaseOf(time.sunAt(landing), kCivilTwilightElevationRadians), DayPhase::Day);
			EXPECT_GT(time.sunAt(landing).elevationRadians, 1.1);
			ASSERT_TRUE(time.advanceToClock(0.0));
			EXPECT_EQ(dayPhaseOf(time.sunAt(landing), kCivilTwilightElevationRadians), DayPhase::Night);
		}

		// Time of day is local: ground to the east is later in its day than the clock's zone.
		TEST(TimeSystemTest, GroundToTheEastIsLaterInItsDay) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClock());
			const double atLanding = time.localHoursAt({0.0F, 0.0F});
			const double eastward = time.localHoursAt({100000.0F, 0.0F});
			// 100 km on the equator of a 6371 km planet is 0.9 degrees of longitude, 3.6 minutes.
			EXPECT_NEAR(eastward - atLanding, 100000.0 / kTestPlanetRadiusMeters / (2.0 * std::numbers::pi) * 24.0, 1e-4);
			EXPECT_NEAR(time.latLonAt({100000.0F, 0.0F}).lonDeg, 0.8993, 1e-3);
		}

	} // namespace
} // namespace ecs
