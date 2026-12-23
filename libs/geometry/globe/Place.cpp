#include "Place.h"

#include "../core/Vec2i64.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>

namespace geometry::globe {

	namespace {

		// The whole number nearest sqrt(numerator / denominator), halves up. The doubles only pick where to start
		// looking; the whole-number compares settle it.
		template <std::size_t Limbs>
		std::int64_t nearestRoot(const WideInteger<Limbs>& numerator, const WideInteger<Limbs>& denominator) {
			const WideInteger<Limbs> target = numerator * WideInteger<Limbs>(4);
			const auto				 reaches = [&](std::int64_t whole) {
				  const WideInteger<Limbs> odd(2 * whole - 1);
				  return odd * odd * denominator <= target;
			};
			auto whole = static_cast<std::int64_t>(std::sqrt(numerator.toDouble() / denominator.toDouble()) + 0.5);
			while (whole > 0 && !reaches(whole)) {
				--whole;
			}
			while (reaches(whole + 1)) {
				++whole;
			}
			return whole;
		}

		template <std::size_t Limbs>
		std::size_t largestAxis(const std::array<WideInteger<Limbs>, 3>& direction) {
			const WideInteger<Limbs> x = direction[0].magnitude();
			const WideInteger<Limbs> y = direction[1].magnitude();
			const WideInteger<Limbs> z = direction[2].magnitude();
			if (z >= x && z >= y) {
				return 2;
			}
			if (x != y) {
				return x > y ? 0 : 1;
			}
			// Turning the planet a quarter round its axis swaps x and y and flips one, so this picks the same spot's axis.
			return direction[0].sign() == direction[1].sign() ? 1 : 0;
		}

		// Why a place put through again is itself. Say the place is (a, b, c), c was worked out, and c = s + e with
		// s^2 = R^2 - a^2 - b^2 and |e| < 1/2.
		// - Its length is within 1/2 of R, so scaling it back to R moves a by under |a * c| / 2R^2, at most 1/4. Every
		//   number that is not the largest comes back the same way.
		// - If c is still the largest it is worked out from the same a and b.
		// - If rounding left c no larger than b, b may be worked out instead, as the root of b^2 - 2ce + e^2. That is
		//   within 1/2 of b because c <= b, so it gives b.
		template <std::size_t Limbs>
		Place rounded(const Planet& planet, const std::array<WideInteger<Limbs>, 3>& direction) {
			using Wide = WideInteger<Limbs>;
			const Wide radius(planet.radiusMillimeters());
			const Wide radiusSquared = radius * radius;
			const Wide lengthSquared = direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2];
			assert(lengthSquared.sign() > 0);

			const std::size_t			largest = largestAxis(direction);
			std::array<std::int64_t, 3> numbers{};
			WideInteger<4>				left = WideInteger<4>(planet.radiusMillimeters()) * WideInteger<4>(planet.radiusMillimeters());
			for (std::size_t axis = 0; axis < 3; ++axis) {
				if (axis != largest) {
					numbers[axis] = nearestRoot(direction[axis] * direction[axis] * radiusSquared, lengthSquared);
					left = left - WideInteger<4>(numbers[axis]) * WideInteger<4>(numbers[axis]);
				}
			}
			numbers[largest] = nearestRoot(left, WideInteger<4>(1));
			for (std::size_t axis = 0; axis < 3; ++axis) {
				numbers[axis] *= direction[axis].sign();
			}
			return {numbers[0], numbers[1], numbers[2]};
		}

	} // namespace

	Planet::Planet(std::int64_t radiusMillimeters)
		: radius(radiusMillimeters) {
		// Under 4 the two rounded numbers can leave nothing for the third.
		assert(radius >= 4 && radius <= kLargestPlanetRadiusMillimeters);
	}

	Planet Planet::ofRadiusMeters(double radiusMeters) {
		return Planet(roundHalfUp(radiusMeters * static_cast<double>(kMillimetersPerMeter)));
	}

	Place placeToward(const Planet& planet, const glm::i64vec3& direction) {
		return rounded<4>(planet, {WideInteger<4>(direction.x), WideInteger<4>(direction.y), WideInteger<4>(direction.z)});
	}

	Place placeToward(const Planet& planet, const std::array<WideInteger<6>, 3>& direction) {
		return rounded(planet, direction);
	}

	Place placeToward(const Planet& planet, const glm::dvec3& direction) {
		constexpr int kBits = 61;
		const double  largest = std::max({std::abs(direction.x), std::abs(direction.y), std::abs(direction.z)});
		assert(std::isfinite(largest) && largest > 0.0);
		const int  shift = kBits - std::ilogb(largest);
		const auto whole = [shift](double number) {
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

	// From the angle at the centre, which a place's half millimetre above or below the ground doesn't change. The gap
	// between the two would lose it on the far side of the planet.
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
