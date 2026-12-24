#include "Frame.h"

#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

TEST(GlobeFrame, GivesBackThePlacesItIsGiven) {
	std::mt19937_64 random(1);
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame here(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			const Frame there(planet, here.toPlace(glm::dvec2{400.0, -300.0}));
			ASSERT_EQ(here.toPlace(glm::dvec2{0.0}), here.origin());
			for (const double span : {0.02, 1'000.0, 50'000.0}) {
				for (int i = 0; i < 60; ++i) {
					const glm::dvec2 meters{between(random, -span, span), between(random, -span, span)};
					const Place		 place = here.toPlace(meters);
					// Half a millimetre on each of two axes, in the middle of a face. Elsewhere the grid is finer, but far from
					// the frame's origin its metres are longer.
					ASSERT_LT(glm::length(here.toMeters(place) - meters), 0.00072);
					ASSERT_EQ(here.toPlace(here.toMeters(place)), place);
					ASSERT_EQ(there.toPlace(there.toMeters(place)), place);
				}
			}
			ASSERT_EQ(here.toPlace(Vec2i64{1500, -250}), here.toPlace(glm::dvec2{1.5, -0.25}));
		}
	}
}

TEST(GlobeFrame, EastIsRightAndSouthIsDown) {
	for (const Planet& planet : planets()) {
		const Frame frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
		const auto	east = frame.toMeters(placeAtLatitudeLongitude(planet, 60.0, 40.01));
		const auto	south = frame.toMeters(placeAtLatitudeLongitude(planet, 59.99, 40.0));
		EXPECT_GT(east.x, 50.0);
		EXPECT_LT(std::abs(east.y), east.x * 0.001);
		EXPECT_GT(south.y, 100.0);
		EXPECT_LT(std::abs(south.x), 0.01);

		// A pole's axes are the ones beside it, along longitude 0.
		for (const double pole : {90.0, -90.0}) {
			const Frame at(planet, placeAtLatitudeLongitude(planet, pole, 0.0));
			const Frame beside(planet, placeAtLatitudeLongitude(planet, pole * (1.0 - 1e-6), 0.0));
			EXPECT_LT(glm::length(at.east() - beside.east()), 1e-5);
			EXPECT_LT(glm::length(at.south() - beside.south()), 1e-5);
		}
	}
}

TEST(GlobeFrame, DirectionPointsAlongTheShortestLine) {
	for (const Planet& planet : planets()) {
		const Frame frame(planet, placeAtLatitudeLongitude(planet, 80.0, 30.0));
		const auto	expectDirection = [&frame](const Place& to, const glm::dvec2& expected) {
			 EXPECT_LT(glm::length(groundDirection(frame, to) - expected), 1e-6);
		};
		expectDirection(placeAtLatitudeLongitude(planet, 80.0, -150.0), {0.0, -1.0}); // over the pole
		expectDirection(placeAtLatitudeLongitude(planet, -60.0, 30.0), {0.0, 1.0});
		expectDirection(placeAtLatitudeLongitude(planet, 0.0, 120.0), {1.0, 0.0}); // where a line due east ends up
		expectDirection(frame.toPlace(glm::dvec2{30'000.0, -40'000.0}), {0.6, -0.8});
		EXPECT_EQ(groundDirection(frame, frame.origin()), glm::dvec2{0.0});
	}
}

TEST(GlobeFrame, TheFarHalfIsInfinitelyFarAndHasADirection) {
	std::mt19937_64 random(6);
	for (const Planet& planet : planets()) {
		for (int i = 0; i < 500; ++i) {
			const Spot	spot = kSpots[static_cast<std::size_t>(i) % kSpots.size()];
			const Place origin =
				i % 2 == 0 ? placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude) : placeAnywhere(planet, random);
			const Frame frame(planet, origin);
			const Place opposite = placeToward(planet, -directionOf(origin));
			ASSERT_NEAR(glm::length(groundDirection(frame, opposite)), 1.0, 1e-12);
			ASSERT_EQ(frame.toMeters(opposite), glm::dvec2{std::numeric_limits<double>::infinity()});
			ASSERT_THROW(frame.toPlace(frame.toMeters(opposite)), std::invalid_argument);
		}
	}
}

// 33 mm a step, as a colonist walks, over each spot from 50 m before it, so over the cube's edges and corners and the
// poles. Rounding each step to a place and forgetting the rest would be up to 2% out.
TEST(GlobeFrame, AMoverCoversTheGroundItSteps) {
	constexpr double kStep = 0.033;
	constexpr int	 kSteps = 3000;
	for (const Planet& planet : planets()) {
		for (const Spot& spot : kSpots) {
			const Frame middle(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			for (int way = 0; way < 5; ++way) {
				const double	 turn = 0.3 + way * 1.3;
				const glm::dvec2 heading{std::cos(turn), std::sin(turn)};
				const Place		 start = middle.toPlace(heading * -50.0);
				const Place		 goal = middle.toPlace(heading * 450.0);
				MoverPosition	 mover{.place = start};
				double			 largestRemainder = 0.0;
				for (int step = 0; step < kSteps; ++step) {
					mover = moved(planet, mover, groundDirection(Frame(planet, mover.place), goal) * kStep);
					largestRemainder = std::max(largestRemainder, glm::length(mover.remainder));
				}
				ASSERT_NEAR(groundDistanceMeters(planet, start, mover.place), kStep * kSteps, 0.002);
				ASSERT_NEAR(groundDistanceMeters(planet, mover.place, goal), 500.0 - kStep * kSteps, 0.005);
				const glm::dvec2 end = middle.toMeters(mover.place);
				ASSERT_LT(std::abs(end.x * heading.y - end.y * heading.x), 0.002);
				ASSERT_LT(largestRemainder, 0.70711);
			}
		}
	}
}

TEST(GlobeFrame, AMoverStaysOnTheGroundAndStandsStill) {
	std::mt19937_64 random(4);
	for (const Planet& planet : planets()) {
		MoverPosition mover{.place = placeAtLatitudeLongitude(planet, 89.99999, 10.0)};
		for (int i = 0; i < 5000; ++i) {
			mover = moved(planet, mover, {between(random, -0.1, 0.1), between(random, -0.1, 0.1)});
			ASSERT_EQ(placeToward(planet, directionOf(mover.place)), mover.place);
			const MoverPosition still = moved(planet, mover, glm::dvec2{0.0});
			ASSERT_EQ(still.place, mover.place);
			ASSERT_LT(glm::length(still.remainder - mover.remainder), 1e-5);
		}
		ASSERT_THROW(moved(planet, mover, {std::numeric_limits<double>::quiet_NaN(), 0.0}), std::invalid_argument);
	}
}

// Long steps, so that on a face that leans the step's end stands far above or below the cube the new place is on.
TEST(GlobeFrame, TheRemainderIsTheGroundFromThePlaceToTheStepsEnd) {
	for (const Planet& planet : planets()) {
		const double radius = static_cast<double>(planet.radiusMillimeters());
		for (const Spot& spot : kSpots) {
			const Frame frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			for (int way = 0; way < 8; ++way) {
				const double		turn = 0.2 + way * 0.8;
				const glm::dvec2	step = glm::dvec2{std::cos(turn), std::sin(turn)} * (radius * 0.5);
				const MoverPosition mover = moved(planet, {.place = frame.origin()}, step / 1000.0);
				const glm::dvec3	end = frame.up() * radius + frame.east() * step.x + frame.south() * step.y;
				const glm::dvec3	gap = (glm::normalize(end) - glm::normalize(glm::dvec3(directionOf(mover.place)))) * radius;
				ASSERT_LT(glm::length(mover.remainder - gap), 1e-4);
			}
		}
	}
}

// One number for a long run of frames, places, distances, directions, and steps. Every compiler must get this one; it
// only changes when the arithmetic is changed on purpose.
TEST(GlobeFrame, EveryCompilerGetsTheSameBits) {
	std::mt19937_64 random(5);
	std::uint64_t	digest = 0;
	const auto		add = [&digest](std::uint64_t bits) {
		 digest = (digest ^ bits) * 0x100000001B3U + (digest >> 47U);
	};
	const auto addDouble = [&add](double number) {
		add(std::bit_cast<std::uint64_t>(number));
	};
	const auto addPlace = [&add](const Place& place) {
		add(static_cast<std::uint64_t>(place.x));
		add(static_cast<std::uint64_t>(place.y));
		add(static_cast<std::uint64_t>(place.z));
	};
	for (const Planet& planet : planets()) {
		for (int i = 0; i < 500; ++i) {
			const Frame frame(planet, placeAnywhere(planet, random));
			const Place place = placeNear(frame, random, 1000.0);
			addPlace(frame.origin());
			addPlace(place);
			addDouble(frame.toMeters(place).x);
			addDouble(frame.toMeters(place).y);
			addDouble(groundDirection(frame, place).x);
			addDouble(groundDistanceMeters(planet, frame.origin(), place));
			const MoverPosition mover = moved(planet, {.place = place, .remainder = {0.1, -0.2, 0.3}}, {0.02, 0.026});
			addPlace(mover.place);
			addDouble(mover.remainder.x);
			addDouble(mover.remainder.y);
			addDouble(mover.remainder.z);
		}
	}
	EXPECT_EQ(digest, 3936054812602896674U);
}
