#include "Place.h"

#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <set>
#include <unordered_set>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	void expectStays(const Planet& planet, const Place& place) {
		ASSERT_EQ(placeToward(planet, fromCentre(place)), place) << place.x << ' ' << place.y << ' ' << place.z;
		ASSERT_EQ(placeToward(planet, glm::dvec3(fromCentre(place))), place) << place.x << ' ' << place.y << ' ' << place.z;
	}

} // namespace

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

			const WideInteger<6> stretch(static_cast<std::int64_t>(random() >> 1U) | 1);
			const auto			 longer = [&stretch](std::int64_t number) {
				  return WideInteger<6>(number) * stretch;
			};
			ASSERT_EQ(placeToward(planet, std::array{longer(direction.x), longer(direction.y), longer(direction.z)}), exact);
		}
	}
}

// Every direction there is, near enough, on planets a few millimetres across. Two and three equal numbers come up all
// over them.
TEST(GlobePlace, PlacedAgainIsItselfAllOverTinyPlanets) {
	for (const std::int64_t radius : {4, 5, 6, 12, 13, 41}) {
		const Planet	   planet(radius);
		const std::int64_t reach = std::min<std::int64_t>(radius + 2, 24);
		for (std::int64_t x = -reach; x <= reach; ++x) {
			for (std::int64_t y = -reach; y <= reach; ++y) {
				for (std::int64_t z = -reach; z <= reach; ++z) {
					if (x != 0 || y != 0 || z != 0) {
						expectStays(planet, placeToward(planet, glm::i64vec3{x, y, z}));
					}
				}
			}
		}
	}
}

TEST(GlobePlace, PlacedAgainIsItselfWhereNumbersAreEqual) {
	std::mt19937_64		random(2);
	std::vector<Planet> sizes = planets();
	for (int i = 0; i < 10; ++i) {
		sizes.emplace_back(wholeBetween(random, kEarthRadiusMillimeters / 10, kLargestPlanetRadiusMillimeters));
	}
	for (const Planet& planet : sizes) {
		for (const Spot& spot : kSpots) {
			const Place centre = placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude);
			for (std::int64_t x = -4; x <= 4; ++x) {
				for (std::int64_t y = -4; y <= 4; ++y) {
					for (std::int64_t z = -4; z <= 4; ++z) {
						expectStays(planet, placeToward(planet, fromCentre(centre) + glm::i64vec3{x, y, z}));
					}
				}
			}
		}
		// All along the lines where two are equal, a few millimetres either side.
		for (int i = 0; i < 2000; ++i) {
			const std::int64_t equal = wholeBetween(random, 1, planet.radiusMillimeters());
			glm::i64vec3	   direction{equal, equal, wholeBetween(random, -equal, equal)};
			direction[static_cast<int>(random() % 2)] += wholeBetween(random, -3, 3);
			std::swap(direction[static_cast<int>(random() % 3)], direction.z);
			if (random() % 2 == 0) {
				direction.x = -direction.x;
			}
			expectStays(planet, placeToward(planet, direction));
		}
	}
}

// Two ends of lines that came back from cutting still crossed: with all three numbers rounded, each of these directions
// gave a place that moved when placed again.
TEST(GlobePlace, PlacesThatUsedToMoveStay) {
	const Planet earth(kEarthRadiusMillimeters);
	for (const glm::i64vec3& direction :
		 {glm::i64vec3{244'023'457'165, 204'759'993'207, 551'744'784'651}, {244'023'457'251, 204'759'993'151, 551'744'784'751}}) {
		expectStays(earth, placeToward(earth, direction));
	}
}

TEST(GlobePlace, TurnsAndFlipsWithThePlanet) {
	std::mt19937_64 random(3);
	for (const Planet& planet : planets()) {
		for (int i = 0; i < 2000; ++i) {
			glm::i64vec3 direction{wholeBetween(random, -999, 999), wholeBetween(random, -999, 999), wholeBetween(random, -999, 999)};
			if (i % 2 == 0) {
				direction.y = i % 4 == 0 ? direction.x : -direction.x;
			}
			if (direction == glm::i64vec3{0}) {
				continue;
			}
			const Place place = placeToward(planet, direction);
			ASSERT_EQ(placeToward(planet, glm::i64vec3{-direction.y, direction.x, direction.z}), (Place{-place.y, place.x, place.z}));
			ASSERT_EQ(placeToward(planet, -direction), (Place{-place.x, -place.y, -place.z}));
		}
	}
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
