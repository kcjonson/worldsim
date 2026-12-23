#include "Place.h"

#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

TEST(GlobePlace, RoundsAsTheDefinitionDoes) {
	std::mt19937_64 random(1);
	for (const Planet& planet : planets()) {
		for (int i = 0; i < 600; ++i) {
			glm::i64vec3 direction;
			for (int axis = 0; axis < 3; ++axis) {
				direction[axis] = static_cast<std::int64_t>(random()) >> (i % 40);
			}
			if (i % 3 == 0) {
				direction.y = (i % 2 == 0 ? direction.x : -direction.x) + i % 5 - 2;
			}
			if (i % 7 == 0) {
				direction.z = direction.x;
			}
			if (direction == glm::i64vec3{0}) {
				continue;
			}
			const Place exact = exactPlaceToward(planet, {direction.x, direction.y, direction.z});
			ASSERT_EQ(placeToward(planet, direction), exact) << direction.x << ' ' << direction.y << ' ' << direction.z;

			const WideInteger<4> stretch(static_cast<std::int64_t>(random() >> 1U) | 1);
			const auto			 longer = [&stretch](std::int64_t number) {
				  return WideInteger<4>(number) * stretch;
			};
			ASSERT_EQ(std::max({std::abs(exact.x), std::abs(exact.y), std::abs(exact.z)}), planet.radiusMillimeters());
			ASSERT_EQ(placeToward(planet, std::array{longer(direction.x), longer(direction.y), longer(direction.z)}), exact);
		}
	}
}

TEST(GlobePlace, PlacedAgainIsItselfAndItsOppositeIsOpposite) {
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const glm::i64vec3 centre = directionOf(placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			for (std::int64_t x = -2; x <= 2; ++x) {
				for (std::int64_t y = -2; y <= 2; ++y) {
					for (std::int64_t z = -2; z <= 2; ++z) {
						const Place place = placeToward(planet, centre + glm::i64vec3{x, y, z});
						ASSERT_EQ(place, exactPlaceToward(planet, {centre.x + x, centre.y + y, centre.z + z}));
						ASSERT_EQ(placeToward(planet, directionOf(place)), place);
						ASSERT_EQ(placeToward(planet, glm::dvec3(directionOf(place))), place);
						ASSERT_EQ(placeToward(planet, -directionOf(place)), (Place{-place.x, -place.y, -place.z}));
					}
				}
			}
		}
	}
}

TEST(GlobePlace, HalvesGoUpWhicheverNumberIsLargest) {
	const Planet planet(5);
	EXPECT_EQ(placeToward(planet, glm::i64vec3{2, 1, -1}), (Place{5, 3, -2}));
	EXPECT_EQ(placeToward(planet, glm::i64vec3{-2, 1, -1}), (Place{-5, 3, -2}));
	EXPECT_EQ(placeToward(planet, glm::i64vec3{-1, -2, 1}), (Place{-2, -5, 3}));
	EXPECT_EQ(placeToward(planet, glm::i64vec3{1, -1, -2}), (Place{3, -2, -5}));
}

TEST(GlobePlace, AFloatDirectionKeepsBitsFarBelowItsLargest) {
	const std::int64_t radius = std::int64_t{1} << 35U;
	// Just past half a step below zero, by the twentieth bit of the number.
	EXPECT_EQ(placeToward(Planet(radius), glm::dvec3{1.0, -(0x1p-36 + 0x1p-56), 0.0}), (Place{radius, -1, 0}));
}

TEST(GlobePlace, WhatHasNoPlaceIsRefused) {
	const Planet	 earth(kEarthRadiusMillimeters);
	constexpr double kNotANumber = std::numeric_limits<double>::quiet_NaN();
	constexpr double kInfinity = std::numeric_limits<double>::infinity();
	EXPECT_THROW(placeToward(earth, glm::i64vec3{0}), std::invalid_argument);
	EXPECT_THROW(placeToward(earth, std::array<WideInteger<4>, 3>{}), std::invalid_argument);
	EXPECT_THROW(placeToward(earth, glm::dvec3{0.0}), std::invalid_argument);
	EXPECT_THROW(placeToward(earth, glm::dvec3{1.0, kNotANumber, 1.0}), std::invalid_argument);
	EXPECT_THROW(placeToward(earth, glm::dvec3{1.0, 1.0, -kInfinity}), std::invalid_argument);
	EXPECT_THROW(Planet(0), std::invalid_argument);
	EXPECT_THROW(Planet(kLargestPlanetRadiusMillimeters + 1), std::invalid_argument);
	static_assert(!std::is_default_constructible_v<Place>);
}

TEST(GlobePlace, PolesAndLongitudeZeroAreWhereTheyShouldBe) {
	const std::int64_t radius = kEarthRadiusMillimeters;
	const Planet	   earth = Planet::ofRadiusMeters(6'371'000.0);
	EXPECT_EQ(earth, Planet(radius));
	EXPECT_EQ(placeAtLatitudeLongitude(earth, 90.0, 77.0), (Place{0, 0, radius}));
	EXPECT_EQ(placeAtLatitudeLongitude(earth, -90.0, -5.0), (Place{0, 0, -radius}));
	EXPECT_EQ(placeAtLatitudeLongitude(earth, 0.0, 0.0), (Place{radius, 0, 0}));
	EXPECT_EQ(placeAtLatitudeLongitude(earth, 0.0, 90.0), (Place{0, radius, 0}));
	EXPECT_EQ(placeAtLatitudeLongitude(earth, 0.0, 180.0), placeAtLatitudeLongitude(earth, 0.0, -180.0));
}

TEST(GlobePlace, DistanceIsAlongTheGround) {
	for (const Planet& planet : planets()) {
		const double radius = static_cast<double>(planet.radiusMillimeters()) / 1000.0;
		const Place	 pole = placeAtLatitudeLongitude(planet, 90.0, 0.0);
		const Place	 southPole = placeAtLatitudeLongitude(planet, -90.0, 0.0);
		const Place	 near = placeAtLatitudeLongitude(planet, 80.0, 30.0);
		const Place	 far = placeAtLatitudeLongitude(planet, 80.0, -150.0);
		const double tolerance = radius * 2e-9;
		EXPECT_NEAR(groundDistanceMeters(planet, pole, southPole), radius * std::numbers::pi, tolerance);
		EXPECT_NEAR(groundDistanceMeters(planet, near, far), radius * std::numbers::pi / 9.0, tolerance);
		EXPECT_EQ(groundDistanceMeters(planet, near, near), 0.0);
		EXPECT_EQ(groundDistanceMeters(planet, near, far), groundDistanceMeters(planet, far, near));
	}
}

TEST(GlobePlace, SortsAndHashesByItsNumbers) {
	const std::set<Place> ordered{{1, 2, 3}, {1, 2, -3}, {-1, 9, 9}, {1, 2, 3}};
	EXPECT_EQ(std::vector<Place>(ordered.begin(), ordered.end()), (std::vector<Place>{{-1, 9, 9}, {1, 2, -3}, {1, 2, 3}}));

	const Planet					earth(kEarthRadiusMillimeters);
	const Place						centre = placeAtLatitudeLongitude(earth, 60.0, 40.0);
	std::unordered_set<std::size_t> hashes;
	for (std::int64_t x = 0; x < 100; ++x) {
		for (std::int64_t y = 0; y < 100; ++y) {
			hashes.insert(std::hash<Place>{}({centre.x + x, centre.y + y, centre.z}));
		}
	}
	EXPECT_GT(hashes.size(), 9'990U);
}
