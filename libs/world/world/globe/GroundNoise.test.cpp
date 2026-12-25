#include "GroundNoise.h"
#include "GroundSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

using namespace world::globe;
using geometry::globe::testing::between;

// Nowhere more likely than beside a pole, where the rows' points lie closest.
TEST(GroundNoiseTests, NeverPassesOne) {
	const geometry::globe::Planet planet(geometry::globe::testing::kEarthRadiusMillimeters);
	std::mt19937_64				  random(1655);
	float						  highest = 0.0F;
	for (std::uint32_t seed = 0; seed < 40'000; ++seed) {
		const GroundNoise noise({.planet = planet, .wavelengthMeters = 10.0, .seed = seed});
		const double	  north = RowLattice(planet, 10.0).poleMeters() - between(random, 6.0, 9.0);
		highest = std::max(highest, std::abs(noise.reader(north).at(between(random, 0.0, 1.0))));
	}
	EXPECT_GT(highest, 0.7F);
	EXPECT_LE(highest, 1.0F);
}

// A centimetre never changes a wave by more than its slope allows: at any place, over longitude 0 and the equator, and all
// round and over a pole, where the last few rows hold a handful of cells.
TEST(GroundNoiseTests, NeverJumps) {
	constexpr double kStep = 0.01;
	std::mt19937_64	 random(1655);
	for (const geometry::globe::Planet& planet : world::globe::testing::planets()) {
		for (const double wavelength : {5.0, 22.0, 200.0}) {
			const GroundNoise noise({.planet = planet, .wavelengthMeters = wavelength, .seed = 77});
			const RowLattice  rows(planet, wavelength);
			const double	  radius = rows.radiusMeters();
			const auto		  valueAt = [&](double north, double turn) {
				   return noise.reader(north).at(turn - std::floor(turn));
			};
			const float most = static_cast<float>(kStep / wavelength * 6.0) + 1.0e-5F;
			float		highest = 0.0F;
			for (int i = 0; i < 6000; ++i) {
				const bool	 byEquator = i % 3 == 0;
				const double north = byEquator ? between(random, -kStep, 0.0) : between(random, -0.99, 0.99) * rows.poleMeters();
				const double circle = 2.0 * std::numbers::pi * radius * std::cos(north / radius);
				const double turn = i % 3 == 1 ? 1.0 - 0.5 * kStep / circle : between(random, 0.0, 1.0);
				const float	 value = valueAt(north, turn);
				highest = std::max(highest, std::abs(value));
				ASSERT_NEAR(value, valueAt(north, turn + kStep / circle), most) << wavelength << " at " << north << ", " << turn;
				ASSERT_NEAR(value, valueAt(north + kStep, turn), most) << wavelength << " at " << north << ", " << turn;
			}
			EXPECT_GT(highest, 0.6F);
			EXPECT_LE(highest, 1.0F);

			for (int i = 0; i < 6000; ++i) {
				const double span = i % 2 == 0 ? 3.0 * kStep : 3.0 * wavelength;
				const double x = between(random, -span, span);
				const double y = between(random, -span, span);
				const double angle = between(random, 0.0, 2.0 * std::numbers::pi);
				const auto	 onCap = [&](double alongX, double alongY) {
					  return valueAt(rows.poleMeters() - std::hypot(alongX, alongY), std::atan2(alongY, alongX) / (2.0 * std::numbers::pi));
				};
				// Rows a few cells round are bent hard, and steeper for it.
				ASSERT_NEAR(onCap(x, y), onCap(x + kStep * std::cos(angle), y + kStep * std::sin(angle)), 3.0F * most)
					<< wavelength << " at " << x << ", " << y << " from the pole";
			}
		}
	}
}
