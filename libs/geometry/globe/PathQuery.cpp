#include "PathQuery.h"

#include "../core/WideInteger.h"
#include "../nav/PathSearch.h"
#include "ApexView.h"
#include "PlacePredicates.h"

#include <math/DeterministicMath.h>

#include <glm/ext/vector_int3_sized.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

namespace geometry::nav::search {

	// A spot is a direction from the planet's centre. A mesh corner, or a place pulled in from one, is on a grid
	// 2^17 to the millimetre on the same cube places are on: whole numbers a double holds exactly, so the string-pull's
	// turns can be settled exactly. A mix of two is off the grid and only ever measured.
	template <>
	struct PathSurface<globe::NavView> {
		using Point = globe::Place;
		using Spot = glm::dvec3;

		// Where it crosses an edge of the cube.
		static constexpr bool kDoorCornersAreFree = true;
		// Three radii of a colonist are exactly a 0.9 m door, so a corner in it is a radius from one side or a diameter from the
		// other, but only as drawn: rounding moves each side by up to 0.44 mm at an edge of the cube, so they can be 0.87 mm
		// closer.
		static constexpr std::int64_t kFreeCornerSlackMm = 1;

		PathSurface(const globe::NavView& mesh, const globe::Place&)
			: planet(mesh.mesh->globe()),
			  radius(static_cast<double>(planet.radiusMillimeters())) {}

		const globe::NavView& reading(const globe::NavView& mesh) const { return mesh; }
		const globe::Place&	  local(const globe::Place& place) const { return place; }
		const globe::Place&	  global(const globe::Place& place) const { return place; }
		std::int32_t		  locate(const globe::NavView& mesh, const globe::Place& place) const { return mesh.locate(place); }

		double				  costCap(double maxCost) const { return maxCost; }
		static constexpr bool capsReach() { return true; }

		static glm::dvec3 spot(const globe::Place& place) { return glm::dvec3(directionOf(place)) * kGrid; }
		globe::Place	  rounded(const glm::dvec3& spot) const { return placeToward(planet, glm::i64vec3(spot)); }
		static bool		  same(const glm::dvec3& a, const glm::dvec3& b) { return a == b; }

		double distance(const glm::dvec3& a, const glm::dvec3& b) const {
			const glm::dvec3 across = glm::cross(a, b - a);
			const double	 sine = std::sqrt(glm::dot(across, across));
			const double	 cosine = glm::dot(a, b);
			if (sine < cosine * 1e-3) {
				const double tangent = sine / cosine;
				const double squared = tangent * tangent;
				return tangent * (1.0 - squared * (1.0 / 3.0 - squared * (1.0 / 5.0))) * radius;
			}
			return foundation::det_math::atan2(sine, cosine) * radius;
		}

		static double lean(const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c) { return glm::dot(a, glm::cross(b - a, c - a)); }

		static double turn(const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c) {
			if (a == b || a == c || b == c) {
				return 0.0;
			}
			const glm::dvec3 toB = b - a;
			const glm::dvec3 toC = c - a;
			const double	 volume = glm::dot(a, glm::cross(toB, toC));
			const double	 parts = std::abs(a.x) * (std::abs(toB.y * toC.z) + std::abs(toB.z * toC.y)) +
								 std::abs(a.y) * (std::abs(toB.z * toC.x) + std::abs(toB.x * toC.z)) +
								 std::abs(a.z) * (std::abs(toB.x * toC.y) + std::abs(toB.y * toC.x));
			// Each number has been through at most eight roundings.
			if (std::abs(volume) > 8.0 * 0x1p-52 * parts) {
				return volume;
			}
			return static_cast<double>(exactTurn(glm::i64vec3(a), glm::i64vec3(b), glm::i64vec3(c)));
		}

		glm::dvec3 along(const glm::dvec3& from, const glm::dvec3& to, double length, double offset) const {
			if (offset >= length) {
				return to;
			}
			if (offset * 2.0 == length) {
				return onGrid(from + to); // the same spot from either end
			}
			const double	 height = std::sqrt(glm::dot(from, from));
			const glm::dvec3 up = from / height;
			const glm::dvec3 gap = to - from;
			const glm::dvec3 way = gap - up * glm::dot(gap, up);
			const double	 angle = offset / radius;
			return onGrid(from + way * (height * (angle + angle * angle * angle / 3.0) / std::sqrt(glm::dot(way, way))));
		}

		// The walk's length is convex along [a, b] while both ends of that are within a quarter of the way round of both ends
		// of the walk, however far apart those two are.
		static glm::dvec3 shortestCrossing(const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& from, const glm::dvec3& target) {
			const glm::dvec3 way = b - a;
			const glm::dvec3 normal = glm::cross(a, way);
			const double	 squared = glm::dot(normal, normal);
			if (squared <= 0.0) {
				return a;
			}
			const double fromSide = glm::dot(normal, from - a);
			const double targetSide = glm::dot(normal, target - a);
			const auto	 at = [&](double first, double second) {
				  if (first > 0.0 && second > 0.0) {
					  return a + way * (first / (first + second));
				  }
				  return second > first ? a : b;
			};
			// On the line, to within what a double can tell: the spot of [a, b] nearest `from`.
			if (std::abs(fromSide) <= 0x1p-48 * std::sqrt(squared * glm::dot(from - a, from - a))) {
				return at(glm::dot(normal, glm::cross(a, from)), glm::dot(normal, glm::cross(from, b)));
			}
			const glm::dvec3 aim = (fromSide > 0.0) == (targetSide > 0.0) ? target - normal * (2.0 * targetSide / squared) : target;
			const double	 turned = fromSide > 0.0 ? -1.0 : 1.0;
			return at(turned * lean(from, aim, a), -turned * lean(from, aim, b));
		}

		static bool pastSight(const glm::dvec3& apex, const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& target) {
			return glm::dot(apex, a) <= 0.0 || glm::dot(apex, b) <= 0.0 || glm::dot(target, a) <= 0.0 || glm::dot(target, b) <= 0.0;
		}

		static bool onLine(const globe::Place& a, const globe::Place& b, const globe::Place& place) {
			return sideOf(a, b, place) == globe::Side::On;
		}

		static bool runsOn(const globe::Place& a, const globe::Place& b, const globe::Place& place) {
			const glm::dvec3 first = spot(a);
			const glm::dvec3 middle = spot(b);
			return onLine(a, b, place) && glm::dot(glm::cross(first, middle - first), glm::cross(middle, spot(place) - middle)) > 0.0;
		}

		static std::uint64_t
		tieKey(const std::array<globe::Place, 3>& corners, const std::array<globe::Place, 2>& entry, const glm::dvec3& apex) {
			const glm::i64vec3 cornerSum = directionOf(corners[0]) + directionOf(corners[1]) + directionOf(corners[2]);
			const glm::i64vec3 entrySum = directionOf(entry[0]) + directionOf(entry[1]);
			std::uint64_t	   key = 0;
			for (int axis = 0; axis < 3; ++axis) {
				key = mixKey(key, static_cast<std::uint64_t>(cornerSum[axis]));
				key = mixKey(key, static_cast<std::uint64_t>(entrySum[axis]));
				key = mixKey(key, std::bit_cast<std::uint64_t>(apex[axis]));
			}
			return key;
		}

	  private:
		static constexpr double kGrid = 1 << 17;
		static_assert(static_cast<double>(globe::kLargestPlanetRadiusMillimeters) * kGrid < 0x1p53);

		// Gaps are under 2^54, their products under 2^109, and the volume under 2^165.
		static int exactTurn(const glm::i64vec3& a, const glm::i64vec3& b, const glm::i64vec3& c) {
			using Wide = WideInteger<3>;
			const glm::i64vec3 toB = b - a;
			const glm::i64vec3 toC = c - a;
			const auto		   part = [&](int axis, int next, int last) {
				return Wide(a[axis]) * Wide(Int128::product(toB[next], toC[last]) - Int128::product(toB[last], toC[next]));
			};
			return (part(0, 1, 2) + part(1, 2, 0) + part(2, 0, 1)).sign();
		}

		glm::dvec3 onGrid(const glm::dvec3& direction) const {
			const double largest = std::max({std::abs(direction.x), std::abs(direction.y), std::abs(direction.z)});
			const double scale = radius * kGrid / largest;
			const auto	 number = [&](double of) {
				  return std::abs(of) == largest ? std::copysign(radius * kGrid, of) : std::floor(of * scale + 0.5);
			};
			return {number(direction.x), number(direction.y), number(direction.z)};
		}

		globe::Planet planet;
		double		  radius;
	};

} // namespace geometry::nav::search

namespace geometry::nav {

	template class PathSearch<globe::NavView>;

} // namespace geometry::nav

namespace geometry::globe {

	PathResult pathThrough(
		const NavView&			 mesh,
		const Place&			 start,
		const Place&			 goal,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief,
		const nav::PathLimits&	 limits
	) {
		return nav::search::pathOver(mesh.resolved(), start, goal, agentRadiusMillimeters, belief, limits);
	}

	std::int32_t standingTriangle(const NavView& mesh, const Place& place, const nav::BeliefFilter& belief) {
		return nav::search::standingOn(mesh.resolved(), place, belief);
	}

} // namespace geometry::globe
