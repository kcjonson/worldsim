// The planet clock: the day and the one time from the orbit, the sun by place, and the dev moves that only go forward.

#include "TimeSystem.h"

#include "../DayPhase.h"
#include "../TestPlanetClock.test.h"
#include "../World.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <numbers>
#include <ecs/LandingPoints.test.h>
#include <ticks/Tick.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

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

		TEST(TimeSystemTest, ItRunsAtTheClockRateAtEverySpeed) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClock());
			time.update(1.0F);
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), 60.0) << "a second of play is a game minute";
			time.setSpeed(GameSpeed::VeryFast);
			time.update(1.0F);
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), 120.0) << "the speed decides how many updates run, and is nothing to one";
			EXPECT_EQ(timesNormal(GameSpeed::Paused), 0.0);
			EXPECT_EQ(timesNormal(GameSpeed::VeryFast), 10.0);
			time.update(ticks::kSeconds);
			EXPECT_EQ(time.simulationSeconds(), 123.0) << "to the last bit";
		}

		// The test planet lands a quarter of the way through its day: 10:00 on a 40-hour day.
		TEST(TimeSystemTest, ALongDayReadsPastTwentyFourHours) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClockOn(testPlanetOrbit(40.0 * kHour)));
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 1, .minuteOfDay = 10 * 60}));
			time.skipTime(26.0 * kHour);
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 1, .minuteOfDay = 36 * 60}));
			time.skipTime(5.0 * kHour);
			EXPECT_EQ(time.clockTime(), (ClockTime{.day = 2, .minuteOfDay = 60}));
		}

		// The game's own start: the clock and the sun agree at the landing site from the first moment, on a long day too.
		TEST(TimeSystemTest, AClockStartedAtTheLandingReadsTheSunsTimeThere) {
			for (const double solarDayHours : {24.0, 40.0}) {
				const std::shared_ptr<const worldgen::PlanetOrbit> orbit = testPlanetOrbit(solarDayHours * kHour);
				const worldgen::LatLon							   site = testLandingSite();
				World											   world;
				TimeSystem& time = world.registerSystem<TimeSystem>(TimeSystem::Args{
					.orbit = orbit,
					.clockStart = worldgen::startClock(*orbit, worldgen::landingOrbitFraction(*orbit, site), site),
				});
				for (int step = 0; step < 4; ++step) {
					const double sunSeconds = time.sunAt(fromLanding(0.0F, 0.0F)).localMeanTimeFraction * time.solarDaySeconds();
					EXPECT_NEAR(sunSeconds, time.clockReading().secondsSinceMidnight, 1e-3)
						<< solarDayHours << "-hour day, step " << step;
					time.skipTime(7.0 * kHour);
				}
			}
		}

		TEST(TimeSystemTest, SettingTheClockToTheTimeItReadsMovesNothing) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClockOn(testPlanetOrbit(86400.02246721434)));
			time.skipTime(1234.567891);
			ASSERT_TRUE(time.advanceToClock(7.0 * kHour));
			const double then = time.simulationSeconds();
			ASSERT_TRUE(time.advanceToClock(7.0 * kHour));
			EXPECT_DOUBLE_EQ(time.simulationSeconds(), then);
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
			EXPECT_FALSE(time.advanceToClock(8.0 * kHour)) << "there is no next 08:00";
		}

		// The test planet lands at an equinox at 06:00 there, so its sun is rising, stands as high at noon as the latitude lets
		// it, and as far below the horizon at midnight.
		TEST(TimeSystemTest, TheSunFollowsTheClockAtTheLanding) {
			World		world;
			TimeSystem& time = world.registerSystem<TimeSystem>(testPlanetClock());
			constexpr double kTenMinutesOfHourAngle = std::numbers::pi / 72.0;
			const double	 noonElevation = (90.0 - std::abs(testLandingSite().latDeg)) * std::numbers::pi / 180.0;
			EXPECT_NEAR(time.sunAt(kLanding).elevationRadians, 0.0, kTenMinutesOfHourAngle);
			EXPECT_NEAR(time.clockReading().secondsSinceMidnight, 6.0 * kHour, 1e-3);

			ASSERT_TRUE(time.advanceToClock(12.0 * kHour));
			EXPECT_NEAR(time.sunAt(kLanding).elevationRadians, noonElevation, kTenMinutesOfHourAngle);
			const DayPhase noon = dayPhaseOf(time.sunAt(kLanding), kCivilTwilightElevationRadians);
			ASSERT_TRUE(time.advanceToClock(0.0));
			EXPECT_NEAR(time.sunAt(kLanding).elevationRadians, -noonElevation, kTenMinutesOfHourAngle);
			// Beside a pole the sun of an equinox only goes round the horizon.
			if (noonElevation > -kCivilTwilightElevationRadians + kTenMinutesOfHourAngle) {
				EXPECT_EQ(noon, DayPhase::Day);
				EXPECT_EQ(dayPhaseOf(time.sunAt(kLanding), kCivilTwilightElevationRadians), DayPhase::Night);
			}
		}

		// The sun is read by place: ground to the east has it later in its day than the landing does, by its longitude.
		TEST(TimeSystemTest, TheSunIsLaterInItsDayToTheEast) {
			World					 world;
			TimeSystem&				 time = world.registerSystem<TimeSystem>(testPlanetClock());
			constexpr double		 kDegreesEast = 1.27;
			const worldgen::LatLon	 landing = testLandingSite();
			const world::WorldPoint eastward =
				geometry::globe::placeAtLatitudeLongitude(world::WorldGrid::active().planet(), landing.latDeg, landing.lonDeg + kDegreesEast);
			EXPECT_NEAR(
				time.sunAt(eastward).localMeanTimeFraction - time.sunAt(kLanding).localMeanTimeFraction, kDegreesEast / 360.0, 1e-5
			);
			EXPECT_NEAR(std::remainder(time.latLonAt(eastward).lonDeg - time.latLonAt(kLanding).lonDeg, 360.0), kDegreesEast, 1e-3);
		}

	} // namespace
} // namespace ecs
