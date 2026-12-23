#pragma once

#include "../core/WideInteger.h"

#include <glm/ext/vector_int3_sized.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>

// A spot on a round planet (docs/technical/world-coordinates.md section 3).
//
// The planet's axes: z runs from the centre to the north pole, x to latitude 0, longitude 0, and y to latitude 0,
// longitude 90 east.

namespace geometry::globe {

	// The exact tests are sized for this one, ten Earths.
	inline constexpr std::int64_t kLargestPlanetRadiusMillimeters = 63'710'000'000;

	class Planet {
	  public:
		explicit Planet(std::int64_t radiusMillimeters);
		static Planet ofRadiusMeters(double radiusMeters);

		std::int64_t radiusMillimeters() const { return radius; }

		bool operator==(const Planet&) const = default;

	  private:
		std::int64_t radius;
	};

	// A point on a whole-number grid on a cube round the planet: the largest of the three numbers, by size, is exactly the
	// radius in millimetres. It stands for the spot of ground on the line from the planet's centre through it. Only
	// placeToward makes one, so equal spots have equal numbers.
	//
	// The numbers are not metres. A cube's corner is 1.7 times as far from the centre as the middle of its face, and the
	// grid is finer on the ground there, so the difference of two places is no distance and points no way along
	// the ground. groundDistanceMeters, groundDirection, and a Frame give those.
	struct Place {
		std::int64_t x;
		std::int64_t y;
		std::int64_t z;

		// No default: the planet's centre is nowhere on the ground.
		constexpr Place(std::int64_t x, std::int64_t y, std::int64_t z)
			: x(x),
			  y(y),
			  z(z) {}

		auto operator<=>(const Place&) const = default;
	};

	// The way from the planet's centre to a place. Its length says nothing about the ground.
	inline glm::i64vec3 directionOf(const Place& place) {
		return {place.x, place.y, place.z};
	}

	// The one way a place is made: `direction` from the planet's centre, of any length but zero, scaled until its largest
	// number is the radius, and each number rounded, halves up. The largest is then exactly the radius, and a place put
	// through again is itself. All of it is done in whole numbers. A direction of no length, or one that isn't finite, has
	// no place and throws std::invalid_argument.
	//
	// The opposite direction gives the opposite place unless a number is exactly half way: 2.5 goes to 3 and -2.5 to -2.
	// So a line's direction has to be pointed at the spot meant before it is rounded, not after.
	Place placeToward(const Planet& planet, const glm::i64vec3& direction);

	// For a direction worked out exactly, such as a crossing's. Each number must stay under 2^200.
	Place placeToward(const Planet& planet, const std::array<WideInteger<4>, 3>& direction);

	// For a direction from float maths. The numbers are taken as they are, to at least 60 bits.
	Place placeToward(const Planet& planet, const glm::dvec3& direction);

	Place placeAtLatitudeLongitude(const Planet& planet, double latitudeDegrees, double longitudeDegrees);

	// Metres along the shortest line on the ground.
	double groundDistanceMeters(const Planet& planet, const Place& from, const Place& to);

} // namespace geometry::globe

template <>
struct std::hash<geometry::globe::Place> {
	std::size_t operator()(const geometry::globe::Place& place) const noexcept {
		std::uint64_t mixed = 0;
		for (const std::int64_t number : {place.x, place.y, place.z}) {
			mixed = (mixed ^ static_cast<std::uint64_t>(number)) * 0x9E3779B97F4A7C15U;
			mixed ^= mixed >> 32U;
		}
		return static_cast<std::size_t>(mixed);
	}
};
