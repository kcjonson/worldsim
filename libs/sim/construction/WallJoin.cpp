#include "WallJoin.h"

#include <predicates/Predicates.h>

#include <algorithm>
#include <array>

namespace construction {

	namespace {

		// The meeting of two walls, given which ends of the first may count as landing on the second's interior.
		WallContact meet(
			const geometry::Vec2i64& start,
			const geometry::Vec2i64& end,
			const geometry::Vec2i64& otherStart,
			const geometry::Vec2i64& otherEnd,
			bool					 startMayLand,
			bool					 endMayLand
		) {
			const geometry::SegmentRelation exact = geometry::intersectSegments(start, end, otherStart, otherEnd).relation;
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
			const auto isOtherEnd = [&](const geometry::Vec2i64& point) { return point == otherStart || point == otherEnd; };
			if (isOtherEnd(start) || (startMayLand && restsOnWallInterior(start, otherStart, otherEnd))) {
				add(start);
			}
			if (isOtherEnd(end) || (endMayLand && restsOnWallInterior(end, otherStart, otherEnd))) {
				add(end);
			}
			for (const geometry::Vec2i64& otherPoint : {otherStart, otherEnd}) {
				if (otherPoint == start || otherPoint == end || restsOnWallInterior(otherPoint, start, end)) {
					add(otherPoint);
				}
			}

			if (count == 1) {
				return {.meeting = WallMeeting::Joined, .at = points[0]};
			}
			if (count > 1) {
				return {.meeting = WallMeeting::Overlapping};
			}
			// No meeting point. A crossing is still one; an exact touch within the tolerance of an end is a near
			// miss, left to the bands.
			return {.meeting = exact == geometry::SegmentRelation::ProperCrossing ? WallMeeting::Crossing : WallMeeting::Apart};
		}

	} // namespace

	bool restsOnWallInterior(const geometry::Vec2i64& point, const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
		const geometry::Int128	tolerance(kWallJoinToleranceSquaredMillimeters);
		const geometry::Vec2i64 offset = point - start;
		const geometry::Vec2i64 fromEnd = point - end;
		if (geometry::dot(offset, offset) <= tolerance || geometry::dot(fromEnd, fromEnd) <= tolerance) {
			return false;
		}
		const geometry::Vec2i64 along = end - start;
		const geometry::Int128	lengthSquared = geometry::dot(along, along);
		const geometry::Int128	foot = geometry::dot(offset, along);
		if (foot <= geometry::Int128(0) || foot >= lengthSquared) {
			return false;
		}
		// Distance squared from the line is cross^2 / |along|^2; compared without dividing.
		geometry::Int128 across = geometry::cross(along, offset);
		if (across.sign() < 0) {
			across = -across;
		}
		return geometry::Int128::compareSquareToProduct(across, tolerance, lengthSquared) <= 0;
	}

	SegmentId wallUnderEnd(const ConstructionWorld& world, const geometry::Vec2i64& end) {
		if (world.vertexAt(end) != kInvalidVertex) {
			return kInvalidSegment;
		}
		SegmentId resting = kInvalidSegment;
		int		  restingCount = 0;
		for (const WallSegment& wall : world.segments()) {
			const Vertex* from = world.getVertex(wall.v0);
			const Vertex* to = world.getVertex(wall.v1);
			if (from == nullptr || to == nullptr || !restsOnWallInterior(end, from->pos, to->pos)) {
				continue;
			}
			if (geometry::orientation(from->pos, to->pos, end) == geometry::Orientation::Collinear) {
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
		return meet(start, end, otherStart, otherEnd, true, true);
	}

	std::vector<WallContact> meetWalls(const ConstructionWorld& world, const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
		const SegmentId			 underStart = wallUnderEnd(world, start);
		const SegmentId			 underEnd = wallUnderEnd(world, end);
		std::vector<WallContact> contacts;
		contacts.reserve(world.segments().size());
		for (const WallSegment& wall : world.segments()) {
			const Vertex* from = world.getVertex(wall.v0);
			const Vertex* to = world.getVertex(wall.v1);
			WallContact	  contact;
			if (from != nullptr && to != nullptr) {
				contact = meet(start, end, from->pos, to->pos, underStart == wall.id, underEnd == wall.id);
			}
			contact.wall = wall.id;
			contacts.push_back(contact);
		}
		return contacts;
	}

} // namespace construction
