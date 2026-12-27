#include "AirTemperature.h"

#include "worldgen/data/GeneratedWorld.h"
#include "worldgen/data/PhysicalConstants.h"
#include "worldgen/data/PlanetParams.h"
#include "worldgen/data/WorldData.h"
#include "worldgen/grid/SphereGrid.h"
#include "worldgen/orbit/SunPosition.h"

#include <globe/Place.h>
#include <utils/WorldHash.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <vector>

using geometry::globe::groundDistanceMeters;
using geometry::globe::Place;
using geometry::globe::placeAtLatitudeLongitude;
using geometry::globe::placeToward;
using geometry::globe::Planet;
using worldgen::GeneratedWorld;
using worldgen::PlanetTime;
using worldgen::SphereGrid;
using worldgen::TileId;
using worldgen::Vec3d;
using worldgen::WorldField;
using worldgen::globe::AirTemperature;

namespace {

	constexpr double kMean = 12.0;
	constexpr double kHalfRange = 15.0;

	struct PlanetArgs {
		double		  tilt = 23.44;
		double		  eccentricity = 0.0;
		double		  seasonAngleAtPerihelion = 0.0;
		std::uint32_t subdivision = 8;
	};

	// Land all over with one climate, and Earth's year.
	std::shared_ptr<GeneratedWorld> makePlanet(const PlanetArgs& args) {
		auto				   world = std::make_shared<GeneratedWorld>();
		worldgen::PlanetParams params;
		params.axialTilt = args.tilt;
		params.eccentricity = args.eccentricity;
		params.gridSubdivision = args.subdivision;
		worldgen::setPlanet(*world, params, {.seasonAngleAtPerihelionDegrees = args.seasonAngleAtPerihelion});
		world->grid = std::make_shared<SphereGrid>(args.subdivision);
		world->data.allocate(world->grid->tileCount());
		std::ranges::fill(world->data.elevation, 100.0F);
		std::ranges::fill(world->data.temperatureMean, static_cast<std::int16_t>(kMean * 10.0));
		std::ranges::fill(world->data.temperatureRange, static_cast<std::int16_t>(kHalfRange * 10.0));
		world->validFields = static_cast<std::uint32_t>(WorldField::Elevation) | static_cast<std::uint32_t>(WorldField::TemperatureMean) |
							 static_cast<std::uint32_t>(WorldField::TemperatureRange);
		return world;
	}

	// A mean for each cell by its number, and the same all year.
	std::shared_ptr<GeneratedWorld> makePatchwork(std::uint32_t subdivision, bool hasSea) {
		auto world = makePlanet({.subdivision = subdivision});
		for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
			const std::uint32_t roll = tile * 2'654'435'761U >> 12U;
			world->data.temperatureMean[tile] = static_cast<std::int16_t>(static_cast<int>(roll % 801U) - 400);
			world->data.temperatureRange[tile] = 0;
			world->data.elevation[tile] = hasSea && roll % 5U < 2U ? -100.0F : 100.0F;
		}
		return world;
	}

	Planet groundOf(const GeneratedWorld& world) {
		return Planet::ofRadiusMeters(world.derived.planetRadiusMeters);
	}

	Place placeOf(const Planet& ground, const Vec3d& direction) {
		return placeToward(ground, glm::dvec3(direction.x, direction.y, direction.z));
	}

	PlanetTime atOrbitFraction(double orbitFraction) {
		return {.startOrbitFraction = orbitFraction, .secondsSinceStart = 0.0};
	}

	double yearDays(const GeneratedWorld& world) {
		return world.orbit.orbitalPeriodSeconds / worldgen::kSecondsPerEarthDay;
	}

	struct Year {
		double warmest = -std::numeric_limits<double>::infinity();
		double coldest = std::numeric_limits<double>::infinity();
		double warmestAt = 0.0; // orbit fractions
		double coldestAt = 0.0;
		double average = 0.0;
	};

	// Sampled ten times a day.
	Year yearOf(const std::function<double(PlanetTime)>& valueAt) {
		constexpr int kSamples = 3650;
		Year		  year;
		for (int sample = 0; sample < kSamples; ++sample) {
			const double orbitFraction = static_cast<double>(sample) / kSamples;
			const double value = valueAt(atOrbitFraction(orbitFraction));
			if (value > year.warmest) {
				year.warmest = value;
				year.warmestAt = orbitFraction;
			}
			if (value < year.coldest) {
				year.coldest = value;
				year.coldestAt = orbitFraction;
			}
			year.average += value / kSamples;
		}
		return year;
	}

	Year yearAt(const AirTemperature& air, const Place& place) {
		return yearOf([&](PlanetTime time) { return air.dailyMean(place, time); });
	}

	double daysAfter(const GeneratedWorld& world, double later, double earlier) {
		return std::remainder(later - earlier, 1.0) * yearDays(world);
	}

	// Degrees C to the metre, between the middles of neighbours.
	double steepestSlope(const GeneratedWorld& world, const Planet& ground) {
		std::vector<Place> middles;
		middles.reserve(world.grid->tileCount());
		for (TileId tile = 0; tile < world.grid->tileCount(); ++tile) {
			middles.push_back(placeOf(ground, world.grid->tileCenter(tile)));
		}
		double steepest = 0.0;
		for (TileId tile = 0; tile < world.grid->tileCount(); ++tile) {
			std::array<TileId, 6> around{};
			const std::uint32_t	  count = world.grid->neighbors(tile, around);
			for (std::uint32_t i = 0; i < count; ++i) {
				if (around[i] < tile) {
					continue;
				}
				const double difference = std::abs(world.data.temperatureMean[around[i]] - world.data.temperatureMean[tile]) / 10.0;
				steepest = std::max(steepest, difference / groundDistanceMeters(ground, middles[tile], middles[around[i]]));
			}
		}
		return steepest;
	}

	// Circles, small and wide, round cells' middles and the middles of lines and triangles between them: in the midst of a
	// rhombus, along its seams, and at its corners, where the poles and the other pentagons are.
	void expectNoSteps(const GeneratedWorld& world, const AirTemperature& air, double steepest) {
		constexpr double  kPlaceErrorMeters = 0.7;
		constexpr int	  kSteps = 120;
		const SphereGrid& grid = *world.grid;
		const Planet	  ground = groundOf(world);
		const double	  radius = world.derived.planetRadiusMeters;
		const int		  subdivision = static_cast<int>(grid.subdivision());
		const double	  apart = groundDistanceMeters(
			 ground,
			 placeOf(ground, grid.rhombusPointOnSphere(0, 0.0, 0.0)),
			 placeOf(ground, grid.rhombusPointOnSphere(0, 1.0 / subdivision, 0.0))
		 );
		for (const std::uint32_t rhombus : {0U, 4U, 5U, 9U}) {
			for (const int i : {0, subdivision / 3, subdivision - 1, subdivision}) {
				for (const int j : {0, subdivision / 3, subdivision - 1, subdivision}) {
					for (const double offset : {0.0, 1.0 / 3.0, 0.5, 2.0 / 3.0}) {
						const Vec3d point = grid.rhombusPointOnSphere(
							rhombus, std::min(1.0, (i + offset) / subdivision), std::min(1.0, (j + offset) / subdivision)
						);
						const glm::dvec3 centre(point.x, point.y, point.z);
						const glm::dvec3 east =
							glm::normalize(glm::cross(std::abs(centre.z) < 0.9 ? glm::dvec3(0, 0, 1) : glm::dvec3(1, 0, 0), centre));
						const glm::dvec3 north = glm::cross(centre, east);
						for (const double out : {5.0, 0.4 * apart}) {
							const auto placeAt = [&](int step) {
								const double angle = 2.0 * std::numbers::pi * step / kSteps;
								return placeToward(ground, centre + (east * std::cos(angle) + north * std::sin(angle)) * (out / radius));
							};
							Place  last = placeAt(0);
							double lastMean = air.dailyMean(last, {});
							for (int step = 1; step <= kSteps; ++step) {
								const Place	 place = placeAt(step);
								const double mean = air.dailyMean(place, {});
								ASSERT_LE(
									std::abs(mean - lastMean), steepest * (groundDistanceMeters(ground, last, place) + kPlaceErrorMeters)
								) << "rhombus "
								  << rhombus << " cell " << i << ", " << j << " and " << offset << ", " << out << " m out, step " << step;
								last = place;
								lastMean = mean;
							}
						}
					}
				}
			}
		}
	}

} // namespace

TEST(AirTemperature, YearTrailsTheSunAndHasTheCellsMeanAndRange) {
	const auto			 world = makePlanet({});
	const AirTemperature air(world);
	const Planet		 ground = groundOf(*world);
	const Place			 north = placeAtLatitudeLongitude(ground, 45.0, 20.0);
	const Place			 south = placeAtLatitudeLongitude(ground, -45.0, 20.0);

	const Year year = yearAt(air, north);
	EXPECT_NEAR(year.warmest, kMean + kHalfRange, 1.0e-3);
	EXPECT_NEAR(year.coldest, kMean - kHalfRange, 1.0e-3);
	EXPECT_NEAR(year.average, kMean, 1.0e-6);

	const Year sunlight = yearOf([&](PlanetTime time) {
		return worldgen::sunAt(world->orbit, time, {.latDeg = 45.0, .lonDeg = 20.0}).dailyMeanInsolationWattsPerSquareMeter;
	});
	EXPECT_NEAR(daysAfter(*world, year.warmestAt, sunlight.warmestAt), 29.0, 1.0);
	EXPECT_NEAR(daysAfter(*world, year.coldestAt, sunlight.coldestAt), 29.0, 1.0);

	for (int month = 0; month < 12; ++month) {
		EXPECT_NEAR(air.dailyMean(south, atOrbitFraction(month / 12.0 + 0.5)), air.dailyMean(north, atOrbitFraction(month / 12.0)), 1.0e-6)
			<< month;
	}
}

TEST(AirTemperature, YearFadesTowardTheEquatorAndIsWholeAtThePoles) {
	const auto			 world = makePlanet({.eccentricity = 0.0167, .seasonAngleAtPerihelion = 283.0});
	const AirTemperature air(world);
	const Planet		 ground = groundOf(*world);

	const Year equator = yearAt(air, placeAtLatitudeLongitude(ground, 0.0, 20.0));
	EXPECT_LT((equator.warmest - equator.coldest) / 2.0, kHalfRange / 2.0);
	for (const double latitude : {-90.0, 90.0}) {
		const Year pole = yearAt(air, placeAtLatitudeLongitude(ground, latitude, 0.0));
		EXPECT_NEAR((pole.warmest - pole.coldest) / 2.0, kHalfRange, 1.0e-3) << latitude;
	}

	for (const double orbitFraction : {0.0, 0.25, 0.5, 0.75}) {
		double last = air.dailyMean(placeAtLatitudeLongitude(ground, -10.0, 20.0), atOrbitFraction(orbitFraction));
		for (int step = 1; step <= 2000; ++step) {
			const double latitude = -10.0 + step * 0.01;
			const double mean = air.dailyMean(placeAtLatitudeLongitude(ground, latitude, 20.0), atOrbitFraction(orbitFraction));
			ASSERT_NEAR(mean, last, 0.03) << latitude << " at " << orbitFraction;
			last = mean;
		}
	}
}

TEST(AirTemperature, EveryDayIsTheSameWithoutTiltOrEccentricity) {
	const auto			 world = makePlanet({.tilt = 0.0});
	const AirTemperature air(world);
	const Planet		 ground = groundOf(*world);
	for (const double latitude : {-90.0, -45.0, 0.0, 45.0, 90.0}) {
		const Year year = yearAt(air, placeAtLatitudeLongitude(ground, latitude, 20.0));
		EXPECT_NEAR(year.warmest, kMean, 1.0e-6) << latitude;
		EXPECT_NEAR(year.coldest, kMean, 1.0e-6) << latitude;
	}
}

TEST(AirTemperature, WholePlanetWarmsAfterPerihelionWithoutTilt) {
	const auto			 world = makePlanet({.tilt = 0.0, .eccentricity = 0.1});
	const AirTemperature air(world);
	const Planet		 ground = groundOf(*world);
	for (const double latitude : {-60.0, 0.0, 45.0}) {
		const Year year = yearAt(air, placeAtLatitudeLongitude(ground, latitude, 20.0));
		EXPECT_NEAR(year.warmest, kMean + kHalfRange, 1.0e-3) << latitude;
		EXPECT_NEAR(daysAfter(*world, year.warmestAt, 0.0), 29.0, 1.0) << latitude;
	}
}

TEST(AirTemperature, BackwardSpinHasTheSameYear) {
	const auto			 forward = makePlanet({.eccentricity = 0.0167, .seasonAngleAtPerihelion = 283.0});
	const auto			 backward = makePlanet({.tilt = 156.56, .eccentricity = 0.0167, .seasonAngleAtPerihelion = 283.0});
	const AirTemperature forwardAir(forward);
	const AirTemperature backwardAir(backward);
	const Planet		 ground = groundOf(*forward);
	ASSERT_GT(backward->orbit.axialTiltDegrees, 90.0);
	for (const double latitude : {-90.0, -45.0, 0.0, 45.0, 90.0}) {
		const Place place = placeAtLatitudeLongitude(ground, latitude, 20.0);
		for (int month = 0; month < 12; ++month) {
			const PlanetTime time = atOrbitFraction(month / 12.0);
			EXPECT_NEAR(backwardAir.dailyMean(place, time), forwardAir.dailyMean(place, time), 1.0e-6) << latitude << " in " << month;
		}
	}
}

TEST(AirTemperature, HasACellsOwnClimateAtItsMiddle) {
	const auto			 world = makePatchwork(8, true);
	const AirTemperature air(world);
	const Planet		 ground = groundOf(*world);
	for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
		EXPECT_NEAR(air.dailyMean(placeOf(ground, world->grid->tileCenter(tile)), {}), world->data.temperatureMean[tile] / 10.0, 0.02)
			<< tile;
	}
}

TEST(AirTemperature, NeverJumpsBetweenCells) {
	// The slope between two middles is not the steepest there is: straight up a triangle it is 1.15 times as steep, 1.24
	// by a pentagon, and up to 1.32 on the coarse grid, whose cells the globe's curve stretches.
	constexpr double kSteeperThanBetweenMiddles = 1.35;
	constexpr double kSteeperByTheSea = 100.0;
	for (const std::uint32_t subdivision : {8U, 64U}) {
		// The sea changes no cell's mean.
		const auto	 land = makePatchwork(subdivision, false);
		const double slope = steepestSlope(*land, groundOf(*land)) * kSteeperThanBetweenMiddles;
		for (const bool hasSea : {false, true}) {
			SCOPED_TRACE(testing::Message() << subdivision << (hasSea ? " with sea" : " without sea"));
			const auto			 world = makePatchwork(subdivision, hasSea);
			const AirTemperature air(world);
			expectNoSteps(*world, air, hasSea ? slope * kSteeperByTheSea : slope);
		}
	}
}

// All along the line between the two cells, to the corners, where a second sea cell is as near.
TEST(AirTemperature, ShoreHasTheLandsClimate) {
	constexpr std::uint32_t kSubdivision = 8;
	constexpr int			kColumn = 3;
	constexpr int			kRow = 2;
	constexpr double		kLand = 20.0;
	constexpr double		kSea = -20.0;
	auto					world = makePlanet({.subdivision = kSubdivision});
	std::ranges::fill(world->data.temperatureRange, std::int16_t{0});
	std::ranges::fill(world->data.temperatureMean, static_cast<std::int16_t>(kSea * 10.0));
	std::ranges::fill(world->data.elevation, -100.0F);
	const TileId land = world->grid->canonicalTile(0, kColumn, kRow);
	world->data.temperatureMean[land] = static_cast<std::int16_t>(kLand * 10.0);
	world->data.elevation[land] = 100.0F;
	const AirTemperature air(world);
	const Planet		 ground = groundOf(*world);
	for (int step = 0; step <= 10; ++step) {
		const double along = step / 10.0 / 3.0;
		const Vec3d	 spot = world->grid->rhombusPointOnSphere(
			 0, (kColumn + 1.0 / 3.0 + along) / kSubdivision, (kRow + 1.0 / 3.0 - 2.0 * along) / kSubdivision
		 );
		EXPECT_NEAR(air.dailyMean(placeOf(ground, spot), {}), kLand, 0.05 * (kLand - kSea)) << step;
	}
}

TEST(AirTemperature, NeedsThePlanetsClimate) {
	EXPECT_THROW(AirTemperature(nullptr), std::invalid_argument);
	EXPECT_NO_THROW(AirTemperature(makePlanet({})));
	for (const WorldField field : {WorldField::Elevation, WorldField::TemperatureMean, WorldField::TemperatureRange}) {
		const auto world = makePlanet({});
		world->validFields &= ~static_cast<std::uint32_t>(field);
		EXPECT_THROW(AirTemperature{world}, std::invalid_argument) << static_cast<std::uint32_t>(field);
	}
}

// The simulation acts on the result, so its bits must match on every compiler. If this moves on purpose, re-pin it; if it
// differs on one CI compiler only, something left det_math.
TEST(AirTemperature, BitIdentity) {
	std::uint64_t hash = foundation::kFnvOffset;
	for (const PlanetArgs& args :
		 {PlanetArgs{.eccentricity = 0.0167, .seasonAngleAtPerihelion = 283.0},
		  PlanetArgs{.tilt = 0.0, .eccentricity = 0.1},
		  PlanetArgs{.tilt = 120.0, .eccentricity = 0.3, .seasonAngleAtPerihelion = 40.0}}) {
		const auto world = makePlanet(args);
		for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
			const std::uint32_t roll = tile * 2'654'435'761U >> 12U;
			world->data.temperatureMean[tile] = static_cast<std::int16_t>(static_cast<int>(roll % 801U) - 400);
			world->data.temperatureRange[tile] = static_cast<std::int16_t>(roll % 307U);
			world->data.elevation[tile] = roll % 5U < 2U ? -100.0F : 100.0F;
		}
		const AirTemperature air(world);
		const Planet		 ground = groundOf(*world);
		for (int latitude = -90; latitude <= 90; latitude += 6) {
			for (int longitude = -180; longitude < 180; longitude += 25) {
				const Place place = placeAtLatitudeLongitude(ground, latitude, longitude);
				for (int sample = 0; sample < 5; ++sample) {
					const PlanetTime time{.startOrbitFraction = sample * 0.23, .secondsSinceStart = sample * 98'765'432.1};
					hash = foundation::hashCombine(hash, std::bit_cast<std::uint64_t>(air.dailyMean(place, time)));
				}
			}
		}
	}
	// NOT PINNED YET: 0 stands in until the first build, whose failure prints the value to put here.
	constexpr std::uint64_t kGoldenHash = 0;
	EXPECT_EQ(hash, kGoldenHash) << "air temperature bits drifted: 0x" << std::hex << hash;
}
