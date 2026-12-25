// The day dial's sun is left of noon in the morning, whichever way the planet spins.

#include "TimeAdapter.h"

#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

namespace world_sim::adapters {
	namespace {

		// The test planet with its spin turned against its orbit, fast enough for a 24-hour day.
		[[nodiscard]] std::shared_ptr<const worldgen::PlanetOrbit> backwardsSpinningPlanet() {
			worldgen::PlanetOrbit orbit = *ecs::testPlanetOrbit(ecs::kSimulationSecondsPerGameDay);
			worldgen::applyActualSpin(orbit, 1.0 - (orbit.orbitalPeriodSeconds / ecs::kSimulationSecondsPerGameDay), orbit.axialTiltDegrees);
			return std::make_shared<const worldgen::PlanetOrbit>(std::move(orbit));
		}

		TEST(TimeAdapterTest, TheSunIsLeftOfNoonInTheMorningWhicheverWayThePlanetSpins) {
			const std::shared_ptr<const worldgen::PlanetOrbit> backwards = backwardsSpinningPlanet();
			ASSERT_LT(backwards->solarDaysPerOrbit, 0.0);
			for (const auto& orbit : {ecs::testPlanetOrbit(ecs::kSimulationSecondsPerGameDay), backwards}) {
				ecs::World		 world;
				const worldgen::LatLon site{.latDeg = 0.0, .lonDeg = 0.0};
				ecs::TimeSystem&		time = world.registerSystem<ecs::TimeSystem>(ecs::TimeSystem::Args{
					.orbit = orbit,
					.clockStart = worldgen::startClock(*orbit, worldgen::landingOrbitFraction(*orbit, site), site),
				});
				const world::WorldPoint there = world::test::pointAt({"where the clock was set", site.latDeg, site.lonDeg});
				ASSERT_TRUE(time.advanceToClock(9.0 * ecs::kSimulationSecondsPerGameHour));
				const TimeData morning = getTimeData(world, there);
				EXPECT_LT(morning.sunHourAngleRadians, 0.0F);
				EXPECT_EQ(morning.phase, ecs::DayPhase::Day);
				ASSERT_TRUE(time.advanceToClock(15.0 * ecs::kSimulationSecondsPerGameHour));
				EXPECT_GT(getTimeData(world, there).sunHourAngleRadians, 0.0F);
			}
		}

	} // namespace
} // namespace world_sim::adapters
