#pragma once

#include "../nav/PathSearch.h"
#include "Frame.h"
#include "PatchableMesh.h"
#include "PlacePredicates.h"
#include "PlainVector.h"
#include "Spots.h"

#include <glm/ext/vector_int3_sized.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>

// The ground a path is searched for on, as the string-pull reads it. Internal to geometry.

namespace geometry::nav::search {

	// A spot is where the line from the planet's centre through a place meets a cube round the planet: not the one places are
	// on, but one turned so that the search's start is in the middle of a side. On that side, which is all the ground an eighth
	// of the way round, straight walks are straight lines: x is east and y north, in millimetres, and z is 1. Beyond it z is
	// less, and x and y are up to the planet's radius.
	//
	// Until a search has read a corner more than kNearShare of the radius from its start (some 6 km on Earth), it does flat
	// sums, with a length put right for how far out it is. From then on it does them in space, in PathSurface.cpp: a call away,
	// so that the flat ones stay small enough to be inlined. Both are good to a hundred-thousandth of a millimetre.
	template <>
	struct PathSurface<globe::NavView> {
		using Point = globe::Place;
		using Spot = globe::PlainVector3;

		// Where it crosses an edge of the cube.
		static constexpr bool kDoorCornersAreFree = true;
		// Three radii of a colonist are exactly a 0.9 m door, so a corner in it is a radius from one side or a diameter from the
		// other, but only as drawn: rounding moves each side by up to 0.44 mm at an edge of the cube, so they can be 0.87 mm
		// closer.
		static constexpr std::int64_t kFreeCornerSlackMm = 1;

		PathSurface(const globe::NavView& mesh, const globe::Place& start);

		// The triangle that holds a place, but one of floor if that isn't and rounding may have moved the place out of it.
		std::int32_t locate(const globe::NavView& mesh, const globe::Place& place) const;

		Spot spot(const globe::Place& place) const {
			const globe::PlainVector3 gap(directionOf(place) - origin);
			const double			  scale = radius / (originHeight + dot(gap, up));
			const Spot				  flat{dot(gap, east) * scale, dot(gap, north) * scale, 1.0};
			if (scale > 0.0 && std::max(std::abs(flat.x), std::abs(flat.y)) <= nearReach) {
				return flat;
			}
			return farSpot(place);
		}
		// Gives back the place a spot was made from.
		globe::Place rounded(const Spot& spot) const;
		static bool	 same(const Spot& a, const Spot& b) { return a == b; }

		double distance(const Spot& a, const Spot& b) const {
			if (!isNear) {
				return distanceInSpace(a, b);
			}
			const Spot	 gap = b - a;
			const double turned = flatCross(a, gap);
			const double squared = flatDot(gap, gap) + turned * turned * perSquare;
			return std::sqrt(squared) * (1.0 - (flatDot(a, b) + squared * (1.0 / 3.0)) * perSquare);
		}

		double lean(const Spot& a, const Spot& b, const Spot& c) const { return isNear ? flatCross(b - a, c - a) : leanInSpace(a, b, c); }
		double turn(const Spot& a, const Spot& b, const Spot& c) const { return lean(a, b, c); }

		// `offset` from `from` toward `to`, and no further than `to`, or than the middle with `half`.
		Spot pulledIn(const Spot& from, const Spot& to, double offset, bool half) const {
			if (!isNear) {
				return pulledInSpace(from, to, offset, half);
			}
			const double length = distance(from, to);
			if (half && length <= offset * 2.0) {
				return (from + to) * 0.5; // the same spot from either end
			}
			return length <= offset ? to : from + (to - from) * (offset / length);
		}

		// The walk's length is convex along [a, b] while both ends of that are within a quarter of the way round of both ends
		// of the walk, however far apart those two are.
		Spot shortestCrossing(const Spot& a, const Spot& b, const Spot& from, const Spot& target) const {
			if (!isNear) {
				return crossingInSpace(a, b, from, target);
			}
			const Spot	 way = b - a;
			const double squared = flatDot(way, way);
			if (squared <= 0.0) {
				return a;
			}
			const double fromSide = flatCross(way, from - a);
			if (fromSide == 0.0) {
				return a + way * std::clamp(flatDot(from - a, way) / squared, 0.0, 1.0);
			}
			Spot		 aim = target;
			const double targetSide = flatCross(way, target - a);
			if ((fromSide > 0.0) == (targetSide > 0.0)) {
				const double back = 2.0 * targetSide / squared;
				aim = {target.x + way.y * back, target.y - way.x * back, 1.0};
			}
			const Spot	 walk = aim - from;
			const double across = flatCross(way, walk);
			return a + way * (across != 0.0 ? std::clamp(flatCross(from - a, walk) / across, 0.0, 1.0) : 0.5);
		}

		bool pastSight(const Spot& apex, const Spot& a, const Spot& b, const Spot& target) const {
			return !isNear && isPastSight(apex, a, b, target);
		}

		static int side(const globe::Place& a, const globe::Place& b, const globe::Place& place) {
			const globe::Side side = globe::sideOf(a, b, place);
			return side == globe::Side::On ? 0 : (side == globe::Side::Left ? 1 : -1);
		}
		// Marks and arms are in space, from the planet's centre in millimetres.
		Spot		  markOf(const globe::Place& place) const { return globe::spotOf(planet, place); }
		globe::Place  placeAt(const Spot& mark) const { return globe::placeToward(planet, glm::dvec3(mark.x, mark.y, mark.z)); }
		static double away(const Spot& mark, const Spot& a, const Spot& b) { return globe::SpotLine{a, b}.distanceTo(mark); }
		Spot		  armTo(const Spot& center, const Spot& mark) const {
			 const Spot gap = mark - center;
			 return gap - center * (globe::dot(gap, center) * perSquare);
		}
		Spot		  turnedLeft(const Spot& center, const Spot& arm) const { return globe::cross(center, arm) * perRadius; }
		static double dot(const Spot& a, const Spot& b) { return globe::dot(a, b); }

		// Or off it by no more than rounding.
		static bool onLine(const globe::Place& a, const globe::Place& b, const globe::Place& place);
		static bool runsOn(const globe::Place& a, const globe::Place& b, const globe::Place& place);

		static std::uint64_t
		tieKey(const std::array<globe::Place, 3>& corners, const std::array<globe::Place, 2>& entry, const Spot& apex) {
			const glm::i64vec3 cornerSum = directionOf(corners[0]) + directionOf(corners[1]) + directionOf(corners[2]);
			const glm::i64vec3 entrySum = directionOf(entry[0]) + directionOf(entry[1]);
			std::uint64_t	   key = 0;
			for (int axis = 0; axis < 3; ++axis) {
				key = mixKey(key, static_cast<std::uint64_t>(cornerSum[axis]));
				key = mixKey(key, static_cast<std::uint64_t>(entrySum[axis]));
			}
			return mixKey(mixKey(key, std::bit_cast<std::uint64_t>(apex.x)), std::bit_cast<std::uint64_t>(apex.y));
		}

	  private:
		static constexpr double kNearShare = 1.0 / 1000.0;

		// How far from an edge a place on it as drawn can be. Rounding to a place moves a spot by half a millimetre each way at
		// most, 0.71 mm in all, and it is done three times: to the place itself, to the edge's ends, and to where the edge is
		// cut. It is done once more where the edge crosses an edge of the cube, but each moves things by 0.44 mm at most there.
		static constexpr double kRoundingMillimeters = 3.0 * std::numbers::sqrt2 / 2.0;

		static double flatDot(const Spot& a, const Spot& b) { return a.x * b.x + a.y * b.y; }
		static double flatCross(const Spot& a, const Spot& b) { return a.x * b.y - a.y * b.x; }

		Spot   farSpot(const globe::Place& place) const;
		double distanceInSpace(const Spot& a, const Spot& b) const;
		double leanInSpace(const Spot& a, const Spot& b, const Spot& c) const;
		Spot   pulledInSpace(const Spot& from, const Spot& to, double offset, bool half) const;
		Spot   crossingInSpace(const Spot& a, const Spot& b, const Spot& from, const Spot& target) const;
		bool   isPastSight(const Spot& apex, const Spot& a, const Spot& b, const Spot& target) const;

		struct Angle {
			double sine;
			double cosine;
		};
		// Both times the two spots' lengths.
		Angle				angleBetween(const Spot& a, const Spot& b) const;
		globe::PlainVector3 inSpace(const Spot& spot) const { return {spot.x * perRadius, spot.y * perRadius, spot.z}; }
		Spot				onCube(const Spot& direction) const;

		globe::Planet		planet;
		glm::i64vec3		origin;
		globe::PlainVector3 east;
		globe::PlainVector3 north;
		globe::PlainVector3 up;
		double				originHeight = 0.0;
		double				radius;
		double				perRadius;
		double				perSquare;
		double				nearReach;

		mutable bool isNear = true; // every spot made so far
	};

} // namespace geometry::nav::search
