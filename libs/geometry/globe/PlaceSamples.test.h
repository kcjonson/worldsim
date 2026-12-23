#pragma once

#include "../core/BigInteger.test.h"
#include "Frame.h"
#include "Place.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <vector>

// Planets, spots, and unlimited-size arithmetic for the place tests.

namespace geometry::globe::testing {

	using geometry::testing::BigInteger;

	inline constexpr std::int64_t kEarthRadiusMillimeters = 6'371'000'000;

	// The smallest and largest planets the world creator offers, Earth, and two between with nothing round about them.
	inline std::vector<Planet> planets() {
		return {
			Planet(kEarthRadiusMillimeters / 10),
			Planet(1'234'567'891),
			Planet(kEarthRadiusMillimeters),
			Planet(31'415'926'535),
			Planet(kLargestPlanetRadiusMillimeters),
		};
	}

	struct Spot {
		double latitude;
		double longitude;
	};

	// Both poles and the middles of the cube's other faces, places on its edges and at its corners, and ordinary ground.
	inline constexpr std::array<Spot, 12> kSpots{{
		{90.0, 0.0},
		{-90.0, 0.0},
		{89.9999, -120.0},
		{0.0, 0.0},
		{0.0, 45.0},
		{45.0, 0.0},
		{-45.0, 90.0},
		{35.264389682754654, 45.0},
		{-35.264389682754654, -135.0},
		{20.0, 135.0},
		{60.0, 40.0},
		{-23.0, 17.0},
	}};

	// Not std::uniform_real_distribution, whose numbers differ between standard libraries.
	inline double between(std::mt19937_64& random, double low, double high) {
		return low + (high - low) * (static_cast<double>(random() >> 11U) / 9007199254740992.0);
	}

	inline std::int64_t wholeBetween(std::mt19937_64& random, std::int64_t low, std::int64_t high) {
		return low + static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(high - low + 1));
	}

	inline Place placeNear(const Frame& frame, std::mt19937_64& random, double spanMeters) {
		const double east = between(random, -spanMeters / 2.0, spanMeters / 2.0);
		const double south = between(random, -spanMeters / 2.0, spanMeters / 2.0);
		return frame.toPlace(glm::dvec2{east, south});
	}

	inline Place placeAnywhere(const Planet& planet, std::mt19937_64& random) {
		const double latitude = between(random, -90.0, 90.0);
		const double longitude = between(random, -180.0, 180.0);
		return placeAtLatitudeLongitude(planet, latitude, longitude);
	}

	using BigVector = std::array<BigInteger, 3>;

	inline BigVector big(const Place& place) {
		return {place.x, place.y, place.z};
	}

	inline BigInteger dot(const BigVector& a, const BigVector& b) {
		return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
	}

	inline BigVector cross(const BigVector& a, const BigVector& b) {
		return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
	}

	inline BigInteger big(const Int128& number) {
		constexpr std::int64_t kTwoPow32 = std::int64_t{1} << 32U;
		const std::uint64_t	   low = number.lowLimb();
		return (BigInteger(number.highLimb()) * kTwoPow32 + static_cast<std::int64_t>(low >> 32U)) * kTwoPow32 +
			   static_cast<std::int64_t>(low & 0xFFFFFFFFU);
	}

	// What Place.h says a place is, by halving a range until it closes instead of from a guess.
	inline Place exactPlaceToward(const Planet& planet, const BigVector& direction) {
		const std::int64_t radius = planet.radiusMillimeters();
		const BigInteger   largest = std::max({direction[0].size(), direction[1].size(), direction[2].size()});
		const auto		   scaled = [&](const BigInteger& number) {
			std::int64_t low = -radius - 1;
			std::int64_t high = radius + 1;
			while (high - low > 1) {
				const std::int64_t middle = low + (high - low) / 2;
				(largest * 2 * middle <= number * 2 * radius + largest ? low : high) = middle;
			}
			return low;
		};
		return {scaled(direction[0]), scaled(direction[1]), scaled(direction[2])};
	}

} // namespace geometry::globe::testing
