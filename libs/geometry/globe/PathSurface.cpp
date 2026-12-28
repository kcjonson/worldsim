#include "PathSurface.h"
#include "Spots.h"

#include <math/DeterministicMath.h>

#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <tuple>

namespace geometry::nav::search {

	using globe::PlainVector3;
	using Surface = PathSurface<globe::NavView>;

	namespace {

		PlainVector3 plain(const glm::dvec3& numbers) {
			return {numbers.x, numbers.y, numbers.z};
		}

		PlainVector3 unit(const PlainVector3& direction) {
			return direction * (1.0 / lengthOf(direction));
		}

	} // namespace

	Surface::PathSurface(const globe::NavView& mesh, const globe::Place& start)
		: planet(mesh.mesh->globe()),
		  origin(directionOf(start)),
		  radius(static_cast<double>(planet.radiusMillimeters())),
		  perRadius(1.0 / radius),
		  perSquare(perRadius * perRadius),
		  nearReach(radius * kNearShare) {
		const globe::Frame frame(planet, start);
		east = plain(frame.east());
		north = plain(-frame.south());
		up = plain(frame.up());
		originHeight = dot(PlainVector3(origin), up);
	}

	std::int32_t Surface::locate(const globe::NavView& mesh, const globe::Place& place) const {
		const std::int32_t holding = mesh.locate(place);
		if (holding >= 0 && isFloorFace(mesh.triangle(holding))) {
			return holding;
		}
		using Corners = std::array<globe::Place, 3>;
		std::int32_t					  best = holding;
		std::tuple<bool, double, Corners> bestRank{
			true, holding >= 0 ? -1.0 : std::numeric_limits<double>::infinity(), {place, place, place}
		};
		const PlainVector3	  spot = spotOf(planet, place);
		const globe::SpaceBox round = boxAt(planet, directionOf(place)).grown(static_cast<std::int64_t>(kRoundingMillimeters) + 1);
		for (const std::int32_t triangle : mesh.mesh->trianglesNear(round)) {
			const NavTriangle& face = mesh.triangle(triangle);
			Corners			   corners{mesh.vertex(face.v[0]), mesh.vertex(face.v[1]), mesh.vertex(face.v[2])};
			double			   away = std::numeric_limits<double>::infinity();
			for (std::size_t edge = 0; edge < 3; ++edge) {
				const globe::SpotLine side{spotOf(planet, corners[edge]), spotOf(planet, corners[(edge + 1) % 3])};
				away = std::min(away, side.distanceTo(spot));
			}
			if (away > kRoundingMillimeters) {
				continue;
			}
			std::ranges::sort(corners);
			// The nearest, so that a crack beyond an obstacle isn't taken for the open side.
			const std::tuple rank{!isFloorFace(face), away, corners};
			if (rank < bestRank) {
				best = triangle;
				bestRank = rank;
			}
		}
		return best;
	}

	Surface::Spot Surface::farSpot(const globe::Place& place) const {
		isNear = false;
		const PlainVector3 gap(directionOf(place) - origin);
		const double	   height = originHeight + dot(gap, up);
		const double	   toEast = dot(gap, east);
		const double	   toNorth = dot(gap, north);
		const double	   aside = std::max(std::abs(toEast), std::abs(toNorth));
		if (height >= aside) {
			const double scale = radius / height;
			return {toEast * scale, toNorth * scale, 1.0};
		}
		const double scale = radius / aside;
		return {toEast * scale, toNorth * scale, height / aside};
	}

	globe::Place Surface::rounded(const Spot& spot) const {
		const PlainVector3 direction = up * (spot.z * radius) + (east * spot.x + north * spot.y);
		return placeToward(planet, glm::dvec3(direction.x, direction.y, direction.z));
	}

	Surface::Angle Surface::angleBetween(const Spot& a, const Spot& b) const {
		const Spot gap = b - a;
		if (a.z + b.z == 2.0) {
			const double turned = flatCross(a, gap);
			return {std::sqrt((flatDot(gap, gap) + turned * turned * perSquare) * perSquare), 1.0 + flatDot(a, b) * perSquare};
		}
		const PlainVector3 first = inSpace(a);
		return {lengthOf(cross(first, inSpace(gap))), dot(first, inSpace(b))};
	}

	double Surface::distanceInSpace(const Spot& a, const Spot& b) const {
		const Angle angle = angleBetween(a, b);
		if (angle.sine < angle.cosine * 1e-3) {
			const double tangent = angle.sine / angle.cosine;
			const double squared = tangent * tangent;
			return tangent * (1.0 - squared * (1.0 / 3.0 - squared * (1.0 / 5.0))) * radius;
		}
		return foundation::det_math::atan2(angle.sine, angle.cosine) * radius;
	}

	double Surface::leanInSpace(const Spot& a, const Spot& b, const Spot& c) const {
		return dot(a, cross(b - a, c - a));
	}

	Surface::Spot Surface::pulledInSpace(const Spot& from, const Spot& to, double offset, bool half) const {
		const Angle angle = angleBetween(from, to);
		const auto	tangentOf = [this](double length) {
			 const double turned = length * perRadius;
			 return turned + turned * turned * turned * (1.0 / 3.0);
		};
		const double tangent = tangentOf(offset);
		if (half) {
			if (angle.sine <= tangentOf(offset * 2.0) * angle.cosine) {
				return onCube(from + to); // the same spot from either end
			}
		} else if (angle.sine <= tangent * angle.cosine) {
			return to;
		}
		// The spot from + gap * share is this far round from `from`.
		const double squared = flatDot(from, from) * perSquare + from.z * from.z;
		return onCube(from + (to - from) * (tangent * squared / (angle.sine - tangent * (angle.cosine - squared))));
	}

	Surface::Spot Surface::crossingInSpace(const Spot& a, const Spot& b, const Spot& from, const Spot& target) const {
		const PlainVector3 first = inSpace(a);
		const PlainVector3 last = inSpace(b);
		const PlainVector3 walker = inSpace(from);
		const PlainVector3 goal = inSpace(target);
		const PlainVector3 normal = cross(first, last - first);
		const double	   squared = dot(normal, normal);
		if (squared <= 0.0) {
			return a;
		}
		const double fromSide = dot(normal, walker - first);
		const double targetSide = dot(normal, goal - first);
		const auto	 at = [&](double before, double after) {
			  if (before > 0.0 && after > 0.0) {
				  return a + (b - a) * (before / (before + after));
			  }
			  return after > before ? a : b;
		};
		// On the line, to within what a double can tell: the spot of [a, b] nearest `from`.
		if (std::abs(fromSide) <= 0x1p-48 * std::sqrt(squared * dot(walker - first, walker - first))) {
			return at(dot(normal, cross(first, walker)), dot(normal, cross(walker, last)));
		}
		const PlainVector3 aim = (fromSide > 0.0) == (targetSide > 0.0) ? goal - normal * (2.0 * targetSide / squared) : goal;
		const double	   turned = fromSide > 0.0 ? -1.0 : 1.0;
		const auto		   side = [&](const PlainVector3& end) {
			return dot(walker, cross(aim - walker, end - walker));
		};
		return at(turned * side(first), -turned * side(last));
	}

	bool Surface::isPastSight(const Spot& apex, const Spot& a, const Spot& b, const Spot& target) const {
		const auto isPast = [this](const Spot& one, const Spot& other) {
			return dot(inSpace(one), inSpace(other)) <= 0.0;
		};
		return isPast(apex, a) || isPast(apex, b) || isPast(target, a) || isPast(target, b);
	}

	Surface::Spot Surface::onCube(const Spot& direction) const {
		const double aside = std::max(std::abs(direction.x), std::abs(direction.y));
		if (direction.z * radius >= aside) {
			return {direction.x / direction.z, direction.y / direction.z, 1.0};
		}
		const double scale = radius / aside;
		return {direction.x * scale, direction.y * scale, direction.z * scale};
	}

	// Its plane holds the planet's centre, so `left` is what has these dot products with the two directions. It is put together
	// from three square to one another at the first: the ends are too near each other for a difference of theirs to be one.
	Surface::Leg Surface::legBetween(const Spot& a, double aLeft, const Spot& b, double bLeft) const {
		const PlainVector3 first = unit(inSpace(a));
		const PlainVector3 last = unit(inSpace(b));
		const PlainVector3 gap = last - first;
		const PlainVector3 across = cross(first, gap);
		const double	   sine = lengthOf(across);
		if (sine <= 0.0) {
			return {a, b, {}, {}, {}};
		}
		const double	   firstLeft = aLeft * perRadius;
		const double	   lastLeft = bLeft * perRadius;
		const double	   bow = dot(gap, gap) * 0.5; // one less the cosine between them
		const double	   aheadLeft = (lastLeft - firstLeft + firstLeft * bow) / sine;
		const double	   acrossLeft = std::sqrt(std::max(0.0, 1.0 - firstLeft * firstLeft - aheadLeft * aheadLeft));
		const PlainVector3 left =
			unit(first * firstLeft + cross(across, first) * (aheadLeft / sine) + across * (acrossLeft / sine));
		const PlainVector3 from = unit(first - left * firstLeft);
		const PlainVector3 to = unit(last - left * lastLeft);
		return {fromSpace(from), fromSpace(to), cross(left, from), cross(left, to), left};
	}

	Surface::Beside Surface::beside(const Leg& leg, const Spot& spot) const {
		const PlainVector3 there = unit(inSpace(spot));
		return {dot(leg.ahead, there) * radius, dot(leg.aheadAtEnd, there) * radius, dot(leg.left, there) * radius};
	}

	Surface::Turn Surface::turnBetween(const Spot& center, const Heading& heading, const Heading& other) const {
		return {dot(unit(inSpace(center)), cross(heading, other)), dot(heading, other)};
	}

	Surface::Spot Surface::turned(const Spot& center, const Spot& spot, double cosine, double sine) const {
		const PlainVector3 axis = unit(inSpace(center));
		const PlainVector3 arm = unit(inSpace(spot)) - axis;
		return fromSpace(axis + arm * cosine + cross(axis, arm) * sine);
	}

	bool Surface::onLine(const globe::Place& a, const globe::Place& b, const globe::Place& place) {
		const globe::Planet planet(std::max({std::abs(place.x), std::abs(place.y), std::abs(place.z)}));
		return globe::SpotLine{spotOf(planet, a), spotOf(planet, b)}.distanceTo(spotOf(planet, place)) <= kRoundingMillimeters;
	}

	bool Surface::runsOn(const globe::Place& a, const globe::Place& b, const globe::Place& place) {
		if (sideOf(a, b, place) != globe::Side::On) {
			return false;
		}
		const PlainVector3 first(directionOf(a));
		const PlainVector3 middle(directionOf(b));
		const PlainVector3 last(directionOf(place));
		return dot(cross(first, middle - first), cross(middle, last - middle)) > 0.0;
	}

} // namespace geometry::nav::search
