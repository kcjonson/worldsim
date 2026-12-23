#include "Place.h"

#include "../core/Vec2i64.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace geometry::globe {

	namespace {

		// number * radius / largest to the nearest whole number, halves up. The doubles only pick where to start looking;
		// the whole-number compares settle it.
		template <typename Whole>
		std::int64_t scaled(const Whole& number, const Whole& radius, const Whole& largest) {
			const Whole	 numerator = Whole(2) * number * radius + largest;
			const Whole	 denominator = Whole(2) * largest;
			std::int64_t whole = static_cast<std::int64_t>(std::floor(numerator.toDouble() / denominator.toDouble()));
			while (Whole(whole) * denominator > numerator) {
				--whole;
			}
			while (Whole(whole + 1) * denominator <= numerator) {
				++whole;
			}
			return whole;
		}

		template <typename Whole>
		Place rounded(const Planet& planet, const std::array<Whole, 3>& direction) {
			const Whole largest = std::max({direction[0].magnitude(), direction[1].magnitude(), direction[2].magnitude()});
			if (largest.sign() == 0) {
				throw std::invalid_argument("placeToward: the direction has no length");
			}
			const Whole radius(planet.radiusMillimeters());
			return {scaled(direction[0], radius, largest), scaled(direction[1], radius, largest), scaled(direction[2], radius, largest)};
		}

	} // namespace

	Planet::Planet(std::int64_t radiusMillimeters)
		: radius(radiusMillimeters) {
		if (radius <= 0 || radius > kLargestPlanetRadiusMillimeters) {
			throw std::invalid_argument("Planet: the radius is outside what the exact tests hold");
		}
	}

	Planet Planet::ofRadiusMeters(double radiusMeters) {
		return Planet(roundHalfUp(radiusMeters * static_cast<double>(kMillimetersPerMeter)));
	}

	Place placeToward(const Planet& planet, const glm::i64vec3& direction) {
		return rounded<Int128>(planet, {Int128(direction.x), Int128(direction.y), Int128(direction.z)});
	}

	Place placeToward(const Planet& planet, const std::array<WideInteger<4>, 3>& direction) {
		return rounded(planet, direction);
	}

	Place placeToward(const Planet& planet, const glm::dvec3& direction) {
		constexpr int kBits = 61;
		if (!std::isfinite(direction.x) || !std::isfinite(direction.y) || !std::isfinite(direction.z) || direction == glm::dvec3{0.0}) {
			throw std::invalid_argument("placeToward: the direction has no length or isn't finite");
		}
		const double largest = std::max({std::abs(direction.x), std::abs(direction.y), std::abs(direction.z)});
		const int	 shift = kBits - std::ilogb(largest);
		const auto	 whole = [shift](double number) {
			  return static_cast<std::int64_t>(std::scalbn(number, shift));
		};
		return placeToward(planet, glm::i64vec3{whole(direction.x), whole(direction.y), whole(direction.z)});
	}

	Place placeAtLatitudeLongitude(const Planet& planet, double latitudeDegrees, double longitudeDegrees) {
		constexpr double kRadiansPerDegree = std::numbers::pi / 180.0;
		const double	 latitude = latitudeDegrees * kRadiansPerDegree;
		const double	 longitude = longitudeDegrees * kRadiansPerDegree;
		const double	 fromAxis = foundation::det_math::cos(latitude);
		return placeToward(
			planet,
			glm::dvec3{
				fromAxis * foundation::det_math::cos(longitude),
				fromAxis * foundation::det_math::sin(longitude),
				foundation::det_math::sin(latitude)
			}
		);
	}

	// From the angle at the centre, which how far out a place is on the cube doesn't change.
	double groundDistanceMeters(const Planet& planet, const Place& from, const Place& to) {
		const double crossX = (Int128::product(from.y, to.z) - Int128::product(from.z, to.y)).toDouble();
		const double crossY = (Int128::product(from.z, to.x) - Int128::product(from.x, to.z)).toDouble();
		const double crossZ = (Int128::product(from.x, to.y) - Int128::product(from.y, to.x)).toDouble();
		const double along = (Int128::product(from.x, to.x) + Int128::product(from.y, to.y) + Int128::product(from.z, to.z)).toDouble();
		const double across = std::sqrt(crossX * crossX + crossY * crossY + crossZ * crossZ);
		const double angle = foundation::det_math::atan2(across, along);
		return angle * static_cast<double>(planet.radiusMillimeters()) / static_cast<double>(kMillimetersPerMeter);
	}

} // namespace geometry::globe
