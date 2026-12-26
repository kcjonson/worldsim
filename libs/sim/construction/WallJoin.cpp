#include "WallJoin.h"

#include "LeastDistance.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>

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

		std::optional<WallPiece> storedPiece(const ConstructionWorld& world, const world::Frame& frame, const WallSegment& wall) {
			assert(wall.lineStart != wall.lineEnd && "a stored wall's drawn line is set where the wall is made");
			const std::optional<WallInFrame> stored = inFrame(frame, world, wall);
			if (!stored) {
				return std::nullopt;
			}
			return WallPiece{stored->start, stored->end, stored->lineStart, stored->lineEnd};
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

	bool restsOnWallInterior(const geometry::Vec2i64& point, const ConstructionWorld& world, const world::Frame& frame, const WallSegment& wall) {
		const std::optional<WallPiece> piece = storedPiece(world, frame, wall);
		return piece && restsOn(point, *piece);
	}

	SegmentId wallUnderEnd(const ConstructionWorld& world, const world::Frame& frame, const geometry::Vec2i64& end) {
		if (world.vertexAt(frame.point(end)) != kInvalidVertex) {
			return kInvalidSegment;
		}
		SegmentId resting = kInvalidSegment;
		int		  restingCount = 0;
		for (const WallSegment& wall : world.segments()) {
			const std::optional<WallPiece> piece = storedPiece(world, frame, wall);
			if (!piece || !restsOn(end, *piece)) {
				continue;
			}
			if (geometry::orientation(piece->lineStart, piece->lineEnd, end) == geometry::Orientation::Collinear) {
				return wall.id;
			}
			resting = wall.id;
			++restingCount;
		}
		return restingCount == 1 ? resting : kInvalidSegment;
	}

	std::optional<geometry::Vec2d> meetsFace(
		const geometry::Vec2i64& from, const geometry::Vec2i64& end, std::int64_t halfThicknessMm, const WallInFrame& other,
		std::int64_t otherHalfThicknessMm
	) {
		const auto toDouble = [](const geometry::Vec2i64& millimeters) {
			return geometry::Vec2d{static_cast<double>(millimeters.x), static_cast<double>(millimeters.y)};
		};
		const auto dot = [](const geometry::Vec2d& first, const geometry::Vec2d& second) { return first.x * second.x + first.y * second.y; };
		const geometry::Vec2d line = toDouble(other.lineEnd - other.lineStart);
		const double		  lineLength = geometry::length(line);
		const geometry::Vec2d toEnd = toDouble(end - other.lineStart);
		if (lineLength == 0.0) {
			return std::nullopt;
		}
		const geometry::Vec2d along = line * (1.0 / lineLength);
		// Square to the line, toward the side the wall comes from.
		geometry::Vec2d away{-along.y, along.x};
		if (dot(toDouble((from == end ? end : from) - other.lineStart), away) < 0.0) {
			away = -away;
		}
		const geometry::Vec2d run = from == end ? -away : toDouble(end - from) * (1.0 / geometry::length(toDouble(end - from)));
		const double		  closing = -dot(run, away);
		constexpr double kDegreesOfARadian = 57.295779513082323;
		// A degree short of the sharpest join, so a wall right at it still joins.
		if (std::asin(std::clamp(closing, -1.0, 1.0)) * kDegreesOfARadian <
			assets::ConstructionRegistry::Get().constraints().minWallJunctionAngleDegrees - 1.0) {
			return std::nullopt;
		}
		// The cap's nearer corner: half the thickness along the cap, which leans to the line by the angle of the run.
		const double reached = dot(toEnd, away) - static_cast<double>(halfThicknessMm) * std::abs(dot(run, along));
		if (std::abs(reached - static_cast<double>(otherHalfThicknessMm)) > static_cast<double>(kLeastDistanceSlackMm)) {
			return std::nullopt;
		}
		const geometry::Vec2d met = toEnd + run * (dot(toEnd, away) / closing);
		const double		  place = dot(met, along);
		const double		  first = dot(toDouble(other.start - other.lineStart), along);
		const double		  last = dot(toDouble(other.end - other.lineStart), along);
		const double		  onWall = std::clamp(place, std::min(first, last), std::max(first, last));
		// Past the wall's end the cap still touches the face for half its own width.
		if (std::abs(place - onWall) >= static_cast<double>(halfThicknessMm) / closing) {
			return std::nullopt;
		}
		return along * onWall;
	}

	std::optional<FaceMeeting> faceUnderEnd(
		const ConstructionWorld& world, const world::Frame& frame, const geometry::Vec2i64& from, const geometry::Vec2i64& end,
		std::int64_t halfThicknessMm, FoundationId host
	) {
		if (world.vertexAt(frame.point(end)) != kInvalidVertex || wallUnderEnd(world, frame, end) != kInvalidSegment) {
			return std::nullopt;
		}
		std::optional<FaceMeeting> nearest;
		double					   nearestDistance = std::numeric_limits<double>::max();
		for (const WallSegment& wall : world.segments()) {
			if (wall.hostFoundation != host) {
				continue;
			}
			const assets::ThicknessPreset*	 preset = assets::ConstructionRegistry::Get().getThicknessPreset(wall.material, wall.thicknessPreset);
			const std::optional<WallInFrame> other = inFrame(frame, world, wall);
			if (preset == nullptr || !other) {
				continue;
			}
			const std::optional<geometry::Vec2d> met = meetsFace(from, end, halfThicknessMm, *other, preset->halfThicknessMm);
			if (!met) {
				continue;
			}
			const geometry::Vec2i64 toEnd = end - other->lineStart;
			const double distance = geometry::length(*met - geometry::Vec2d{static_cast<double>(toEnd.x), static_cast<double>(toEnd.y)});
			if (distance < nearestDistance) {
				nearestDistance = distance;
				nearest = FaceMeeting{.wall = wall.id, .offsetMillimeters = *met};
			}
		}
		return nearest;
	}

	WallContact meetWall(
		const geometry::Vec2i64& start, const geometry::Vec2i64& end, const geometry::Vec2i64& otherStart, const geometry::Vec2i64& otherEnd
	) {
		return meet(start, end, pieceOf(otherStart, otherEnd), true, true);
	}

	std::vector<WallContact>
	meetWalls(const ConstructionWorld& world, const world::Frame& frame, const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
		const SegmentId			 underStart = wallUnderEnd(world, frame, start);
		const SegmentId			 underEnd = wallUnderEnd(world, frame, end);
		std::vector<WallContact> contacts;
		contacts.reserve(world.segments().size());
		for (const WallSegment& wall : world.segments()) {
			const std::optional<WallPiece> other = storedPiece(world, frame, wall);
			WallContact					   contact;
			if (other) {
				contact = meet(start, end, *other, underStart == wall.id, underEnd == wall.id);
			}
			contact.wall = wall.id;
			contacts.push_back(contact);
		}
		return contacts;
	}

} // namespace construction
