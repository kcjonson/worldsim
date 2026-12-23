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

	// Whole millimetres from the planet's centre. Only placeToward makes one, so equal spots have equal numbers.
	struct Place {
		std::int64_t x = 0;
		std::int64_t y = 0;
		std::int64_t z = 0;

		auto operator<=>(const Place&) const = default;
	};

	inline glm::i64vec3 fromCentre(const Place& place) {
		return {place.x, place.y, place.z};
	}

	inline glm::i64vec3 operator-(const Place& to, const Place& from) {
		return fromCentre(to) - fromCentre(from);
	}

	// The one way a place is made: where `direction` from the planet's centre, of any length but zero, meets the ground.
	// The two smaller numbers are rounded, halves away from zero, and the largest is worked out from those two and the
	// radius. A place put through again is itself. All of it is done in whole numbers.
	Place placeToward(const Planet& planet, const glm::i64vec3& direction);

	// For a direction worked out exactly, such as a crossing's. Each number must stay under 2^150.
	Place placeToward(const Planet& planet, const std::array<WideInteger<6>, 3>& direction);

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
