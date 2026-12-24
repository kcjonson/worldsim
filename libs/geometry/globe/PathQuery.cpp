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

	// Three plain numbers: the compiler keeps them in registers, and the unions in glm's vectors in memory.
	struct Direction {
		double x = 0.0;
		double y = 0.0;
		double z = 0.0;

		Direction() = default;
		Direction(double x, double y, double z)
			: x(x),
			  y(y),
			  z(z) {}
		explicit Direction(const glm::i64vec3& numbers)
			: Direction(static_cast<double>(numbers.x), static_cast<double>(numbers.y), static_cast<double>(numbers.z)) {}

		friend Direction operator+(const Direction& a, const Direction& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
		friend Direction operator-(const Direction& a, const Direction& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
		friend Direction operator*(const Direction& a, double by) { return {a.x * by, a.y * by, a.z * by}; }
		friend bool		 operator==(const Direction& a, const Direction& b) = default;
	};

	inline double dot(const Direction& a, const Direction& b) {
		return a.x * b.x + a.y * b.y + a.z * b.z;
	}

	inline Direction cross(const Direction& a, const Direction& b) {
		return {a.y * b.z - b.y * a.z, a.z * b.x - b.z * a.x, a.x * b.y - b.x * a.y};
	}

	inline glm::i64vec3 whole(const Direction& a) {
		return {static_cast<std::int64_t>(a.x), static_cast<std::int64_t>(a.y), static_cast<std::int64_t>(a.z)};
	}

	// A spot is a direction from the planet's centre. A mesh corner, or a place pulled in from one, is on a grid
	// 2^17 to the millimetre on the same cube places are on: whole numbers a double holds exactly, so the string-pull's
	// turns can be settled exactly. A mix of two is off the grid and only ever measured.
	template <>
	struct PathSurface<globe::NavView> {
		using Point = globe::Place;
		using Spot = Direction;

		// Where it crosses an edge of the cube.
		static constexpr bool kDoorCornersAreFree = true;
		// Three radii of a colonist are exactly a 0.9 m door, so a corner in it is a radius from one side or a diameter from the
		// other, but only as drawn: rounding moves each side by up to 0.44 mm at an edge of the cube, so they can be 0.87 mm
		// closer.
		static constexpr std::int64_t kFreeCornerSlackMm = 1;

		PathSurface(const globe::NavView& mesh, const globe::Place&)
			: planet(mesh.mesh->globe()),
			  radius(static_cast<double>(planet.radiusMillimeters())),
			  perRadius(1.0 / radius) {}

		const globe::NavView& reading(const globe::NavView& mesh) const { return mesh; }
		const globe::Place&	  local(const globe::Place& place) const { return place; }
		const globe::Place&	  global(const globe::Place& place) const { return place; }
		std::int32_t		  locate(const globe::NavView& mesh, const globe::Place& place) const { return mesh.locate(place); }

		double				  costCap(double maxCost) const { return maxCost; }
		static constexpr bool capsReach() { return true; }

		static Direction spot(const globe::Place& place) { return Direction(directionOf(place)) * kGrid; }
		globe::Place	 rounded(const Direction& spot) const { return placeToward(planet, whole(spot)); }
		static bool		 same(const Direction& a, const Direction& b) { return a == b; }

		double distance(const Direction& a, const Direction& b) const {
			const Direction across = crossGap(a, b - a);
			const double	sine = std::sqrt(dot(across, across));
			const double	cosine = dot(a, b);
			if (sine < cosine * 1e-3) {
				const double tangent = sine / cosine;
				const double squared = tangent * tangent;
				return tangent * (1.0 - squared * (1.0 / 3.0 - squared * (1.0 / 5.0))) * radius;
			}
			return foundation::det_math::atan2(sine, cosine) * radius;
		}

		static double lean(const Direction& a, const Direction& b, const Direction& c) {
			const Direction toB = b - a;
			const Direction toC = c - a;
			// On one side of the cube the rest is nothing.
			if (toB.z == 0.0 && toC.z == 0.0) {
				return a.z * (toB.x * toC.y - toB.y * toC.x);
			}
			if (toB.x == 0.0 && toC.x == 0.0) {
				return a.x * (toB.y * toC.z - toB.z * toC.y);
			}
			if (toB.y == 0.0 && toC.y == 0.0) {
				return a.y * (toB.z * toC.x - toB.x * toC.z);
			}
			return dot(a, cross(toB, toC));
		}

		static double turn(const Direction& a, const Direction& b, const Direction& c) {
			const Direction toB = b - a;
			const Direction toC = c - a;
			// On one side of the cube the rest is nothing.
			double height = a.z;
			double first = toB.x * toC.y;
			double second = toB.y * toC.x;
			if (toB.z != 0.0 || toC.z != 0.0) {
				if (toB.x == 0.0 && toC.x == 0.0) {
					height = a.x;
					first = toB.y * toC.z;
					second = toB.z * toC.y;
				} else if (toB.y == 0.0 && toC.y == 0.0) {
					height = a.y;
					first = toB.z * toC.x;
					second = toB.x * toC.z;
				} else {
					return turnAcross(a, b, c);
				}
			}
			if (std::abs(first - second) > 4.0 * 0x1p-52 * (std::abs(first) + std::abs(second))) {
				return height * (first - second);
			}
			return turnAcross(a, b, c);
		}

		// Of spots on two sides of the cube, or too near a line for doubles.
		static double turnAcross(const Direction& a, const Direction& b, const Direction& c) {
			if (a == b || a == c || b == c) {
				return 0.0;
			}
			const Direction toB = b - a;
			const Direction toC = c - a;
			const double	volume = dot(a, cross(toB, toC));
			const double	parts = std::abs(a.x) * (std::abs(toB.y * toC.z) + std::abs(toB.z * toC.y)) +
								 std::abs(a.y) * (std::abs(toB.z * toC.x) + std::abs(toB.x * toC.z)) +
								 std::abs(a.z) * (std::abs(toB.x * toC.y) + std::abs(toB.y * toC.x));
			// Each number has been through at most eight roundings.
			if (std::abs(volume) > 8.0 * 0x1p-52 * parts) {
				return volume;
			}
			return static_cast<double>(exactTurn(whole(a), whole(b), whole(c)));
		}

		// `offset` from `from` toward `to`, and no further than `to`, or than the middle with `half`.
		Direction pulledIn(const Direction& from, const Direction& to, double offset, bool half) const {
			const Direction gap = to - from;
			const Direction across = crossGap(from, gap);
			const double	sine = std::sqrt(dot(across, across));
			const double	cosine = dot(from, to);
			const auto		tangentOf = [this](double length) {
				 const double angle = length * perRadius;
				 return angle + angle * angle * angle * (1.0 / 3.0);
			};
			const double tangent = tangentOf(offset);
			if (half) {
				if (sine <= tangentOf(offset * 2.0) * cosine) {
					return onGrid(from + to); // the same spot from either end
				}
			} else if (sine <= tangent * cosine) {
				return to;
			}
			// The spot from + gap * share is this far round from `from`.
			const double share = tangent * dot(from, from) / (sine - tangent * dot(from, gap));
			return onGrid(from + gap * share);
		}

		// The walk's length is convex along [a, b] while both ends of that are within a quarter of the way round of both ends
		// of the walk, however far apart those two are.
		static Direction shortestCrossing(const Direction& a, const Direction& b, const Direction& from, const Direction& target) {
			const Direction way = b - a;
			const Direction normal = crossGap(a, way);
			const double	squared = dot(normal, normal);
			if (squared <= 0.0) {
				return a;
			}
			const double fromSide = dot(normal, from - a);
			const double targetSide = dot(normal, target - a);
			const auto	 at = [&](double first, double second) {
				  if (first > 0.0 && second > 0.0) {
					  return a + way * (first / (first + second));
				  }
				  return second > first ? a : b;
			};
			// On the line, to within what a double can tell: the spot of [a, b] nearest `from`.
			if (std::abs(fromSide) <= 0x1p-48 * std::sqrt(squared * dot(from - a, from - a))) {
				return at(dot(normal, cross(a, from)), dot(normal, cross(from, b)));
			}
			const Direction aim = (fromSide > 0.0) == (targetSide > 0.0) ? target - normal * (2.0 * targetSide / squared) : target;
			const double	turned = fromSide > 0.0 ? -1.0 : 1.0;
			return at(turned * lean(from, aim, a), -turned * lean(from, aim, b));
		}

		static bool pastSight(const Direction& apex, const Direction& a, const Direction& b, const Direction& target) {
			return dot(apex, a) <= 0.0 || dot(apex, b) <= 0.0 || dot(target, a) <= 0.0 || dot(target, b) <= 0.0;
		}

		static bool onLine(const globe::Place& a, const globe::Place& b, const globe::Place& place) {
			return sideOf(a, b, place) == globe::Side::On;
		}

		static bool runsOn(const globe::Place& a, const globe::Place& b, const globe::Place& place) {
			const Direction first = spot(a);
			const Direction middle = spot(b);
			return onLine(a, b, place) && dot(cross(first, middle - first), cross(middle, spot(place) - middle)) > 0.0;
		}

		static std::uint64_t
		tieKey(const std::array<globe::Place, 3>& corners, const std::array<globe::Place, 2>& entry, const Direction& apex) {
			const glm::i64vec3 cornerSum = directionOf(corners[0]) + directionOf(corners[1]) + directionOf(corners[2]);
			const glm::i64vec3 entrySum = directionOf(entry[0]) + directionOf(entry[1]);
			std::uint64_t	   key = 0;
			for (int axis = 0; axis < 3; ++axis) {
				key = mixKey(key, static_cast<std::uint64_t>(cornerSum[axis]));
				key = mixKey(key, static_cast<std::uint64_t>(entrySum[axis]));
				key = mixKey(key, std::bit_cast<std::uint64_t>(axis == 0 ? apex.x : (axis == 1 ? apex.y : apex.z)));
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

		// The cross of a spot and the gap to another. A gap along a side of the cube has no part across it.
		static Direction crossGap(const Direction& spot, const Direction& gap) {
			if (gap.z == 0.0) {
				return {-spot.z * gap.y, spot.z * gap.x, spot.x * gap.y - spot.y * gap.x};
			}
			if (gap.x == 0.0) {
				return {spot.y * gap.z - spot.z * gap.y, -spot.x * gap.z, spot.x * gap.y};
			}
			if (gap.y == 0.0) {
				return {spot.y * gap.z, spot.z * gap.x - spot.x * gap.z, -spot.y * gap.x};
			}
			return cross(spot, gap);
		}

		// To the grid's nearest, halves up. Numbers on it are well inside 64 bits.
		static double toWhole(double number) {
			const double raised = number + 0.5;
			const auto	 cut = static_cast<double>(static_cast<std::int64_t>(raised));
			return cut > raised ? cut - 1.0 : cut;
		}

		Direction onGrid(const Direction& direction) const {
			const Direction sizes{std::abs(direction.x), std::abs(direction.y), std::abs(direction.z)};
			const double	largest = std::max(std::max(sizes.x, sizes.y), sizes.z);
			const double	side = radius * kGrid;
			const double	scale = side / largest;
			const auto		number = [&](double of, double size) {
				 return size == largest ? (of < 0.0 ? -side : side) : toWhole(of * scale);
			};
			return {number(direction.x, sizes.x), number(direction.y, sizes.y), number(direction.z, sizes.z)};
		}

		globe::Planet planet;
		double		  radius;
		double		  perRadius;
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
