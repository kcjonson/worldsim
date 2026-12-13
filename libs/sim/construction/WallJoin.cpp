#include "WallJoin.h"

#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace construction {

	namespace {

		// A wall piece from `start` to `end`, on the line it was drawn as.
		struct WallPiece {
			geometry::Vec2i64 start;
			geometry::Vec2i64 end;
			geometry::Vec2i64 lineStart;
			geometry::Vec2i64 lineEnd;
		};

		WallPiece pieceOf(const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
			return {start, end, start, end};
		}

		bool restsOn(const geometry::Vec2i64& point, const WallPiece& piece) {
			const geometry::Int128	tolerance(kWallJoinToleranceSquaredMillimeters);
			const geometry::Vec2i64 fromStart = point - piece.start;
			const geometry::Vec2i64 fromEnd = point - piece.end;
			if (geometry::dot(fromStart, fromStart) <= tolerance || geometry::dot(fromEnd, fromEnd) <= tolerance) {
				return false;
			}
			// The foot on the drawn line falls strictly between the feet of the piece's ends.
			const geometry::Vec2i64 along = piece.lineEnd - piece.lineStart;
			const geometry::Int128	lengthSquared = geometry::dot(along, along);
			const geometry::Int128	foot = geometry::dot(point - piece.lineStart, along);
			const geometry::Int128	footOfStart = geometry::dot(piece.start - piece.lineStart, along);
			const geometry::Int128	footOfEnd = geometry::dot(piece.end - piece.lineStart, along);
			const geometry::Int128	low = footOfStart < footOfEnd ? footOfStart : footOfEnd;
			const geometry::Int128	high = footOfStart < footOfEnd ? footOfEnd : footOfStart;
			if (foot <= low || foot >= high) {
				return false;
			}
			// Distance squared from the line is cross^2 / |along|^2; compared without dividing.
			geometry::Int128 across = geometry::cross(along, point - piece.lineStart);
			if (across.sign() < 0) {
				across = -across;
			}
			return geometry::Int128::compareSquareToProduct(across, tolerance, lengthSquared) <= 0;
		}

		WallPiece storedPiece(const ConstructionWorld& world, const WallSegment& wall, bool& found) {
			const Vertex* from = world.getVertex(wall.v0);
			const Vertex* to = world.getVertex(wall.v1);
			found = from != nullptr && to != nullptr;
			if (!found) {
				return {};
			}
			assert(wall.lineStart != wall.lineEnd && "a stored wall's drawn line is set where the wall is made");
			return {from->pos, to->pos, wall.lineStart, wall.lineEnd};
		}

		// The meeting of a new wall with a wall `other`, given which ends of the new wall may count as landing on
		// the other's interior.
		WallContact meet(const geometry::Vec2i64& start, const geometry::Vec2i64& end, const WallPiece& other, bool startMayLand, bool endMayLand) {
			const geometry::SegmentRelation exact = geometry::intersectSegments(start, end, other.start, other.end).relation;
			if (exact == geometry::SegmentRelation::CollinearOverlap) {
				return {.meeting = WallMeeting::Overlapping};
			}

			std::array<geometry::Vec2i64, 4> points{};
			std::size_t						 count = 0;
			const auto						 add = [&points, &count](const geometry::Vec2i64& point) {
				  if (std::find(points.begin(), points.begin() + static_cast<std::ptrdiff_t>(count), point) ==
					  points.begin() + static_cast<std::ptrdiff_t>(count)) {
					  points[count++] = point;
				  }
			};
			const auto isOtherEnd = [&other](const geometry::Vec2i64& point) { return point == other.start || point == other.end; };
			if (isOtherEnd(start) || (startMayLand && restsOn(start, other))) {
				add(start);
			}
			if (isOtherEnd(end) || (endMayLand && restsOn(end, other))) {
				add(end);
			}
			const WallPiece self = pieceOf(start, end);
			for (const geometry::Vec2i64& otherPoint : {other.start, other.end}) {
				if (otherPoint == start || otherPoint == end || restsOn(otherPoint, self)) {
					add(otherPoint);
				}
			}

			if (count == 1) {
				return {.meeting = WallMeeting::Joined, .meetingPoint = points[0]};
			}
			if (count > 1) {
				return {.meeting = WallMeeting::Overlapping};
			}
			// No meeting point. A crossing is still one; an exact touch within the tolerance of an end is a near
			// miss, left to the bands.
			return {.meeting = exact == geometry::SegmentRelation::ProperCrossing ? WallMeeting::Crossing : WallMeeting::Apart};
		}

	} // namespace

	double wallAngleRoundingDegrees(std::int64_t shortestWallMillimeters) {
		const double endsApart = std::numbers::sqrt2;
		const double shortestDrawn = static_cast<double>(shortestWallMillimeters) - endsApart;
		const double turn = shortestDrawn > endsApart ? std::asin(endsApart / shortestDrawn) : std::numbers::pi / 2.0;
		return 2.0 * turn * 180.0 / std::numbers::pi;
	}

	bool restsOnWallInterior(const geometry::Vec2i64& point, const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
		return restsOn(point, pieceOf(start, end));
	}

	bool restsOnWallInterior(const geometry::Vec2i64& point, const ConstructionWorld& world, const WallSegment& wall) {
		bool			found = false;
		const WallPiece piece = storedPiece(world, wall, found);
		return found && restsOn(point, piece);
	}

	SegmentId wallUnderEnd(const ConstructionWorld& world, const geometry::Vec2i64& end) {
		if (world.vertexAt(end) != kInvalidVertex) {
			return kInvalidSegment;
		}
		SegmentId resting = kInvalidSegment;
		int		  restingCount = 0;
		for (const WallSegment& wall : world.segments()) {
			if (!restsOnWallInterior(end, world, wall)) {
				continue;
			}
			if (geometry::orientation(wall.lineStart, wall.lineEnd, end) == geometry::Orientation::Collinear) {
				return wall.id;
			}
			resting = wall.id;
			++restingCount;
		}
		return restingCount == 1 ? resting : kInvalidSegment;
	}

	WallContact meetWall(
		const geometry::Vec2i64& start, const geometry::Vec2i64& end, const geometry::Vec2i64& otherStart, const geometry::Vec2i64& otherEnd
	) {
		return meet(start, end, pieceOf(otherStart, otherEnd), true, true);
	}

	std::vector<WallContact> meetWalls(const ConstructionWorld& world, const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
		const SegmentId			 underStart = wallUnderEnd(world, start);
		const SegmentId			 underEnd = wallUnderEnd(world, end);
		std::vector<WallContact> contacts;
		contacts.reserve(world.segments().size());
		for (const WallSegment& wall : world.segments()) {
			bool			found = false;
			const WallPiece other = storedPiece(world, wall, found);
			WallContact		contact;
			if (found) {
				contact = meet(start, end, other, underStart == wall.id, underEnd == wall.id);
			}
			contact.wall = wall.id;
			contacts.push_back(contact);
		}
		return contacts;
	}

} // namespace construction
