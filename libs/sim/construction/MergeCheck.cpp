#include "MergeCheck.h"

#include "ConstructionValidator.h"
#include "OpeningGeometry.h"
#include "RoomDetection.h"
#include "SeamClosure.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace construction {

	namespace {

		using geometry::Vec2d;
		using geometry::Vec2i64;

		struct Line {
			Vec2i64		 start;
			Vec2i64		 end;
			std::int64_t half = 0;
		};

		Line lineOf(const ConstructionWorld& world, const WallSegment& wall) {
			return {world.getVertex(wall.v0)->millimeters, world.getVertex(wall.v1)->millimeters, halfThicknessMm(wall)};
		}

		// As far as a wall goes over to stand for another, or runs on to join it: two walls flush with either side of a line.
		std::int64_t joinReach(std::int64_t half, std::int64_t otherHalf) {
			return half + otherHalf + 2 * snap_guides::kFlushInsetSafetyMm + kFloorGapClosedMm;
		}

		bool liesAlong(const Line& piece, const Line& whole, std::int64_t reach) {
			return geometry::withinDistanceOfSegment(piece.start, whole.start, whole.end, reach) &&
				   geometry::withinDistanceOfSegment(piece.end, whole.start, whole.end, reach);
		}

		double lengthOf(const Line& line) {
			const Vec2d run = world::differenceMillimeters(line.start, line.end);
			return std::hypot(run.x, run.y);
		}

		// The pairs of walls of `structure` with a gap between them too narrow to walk through and nothing closing it. Two on
		// foundations that don't touch keep between them what the foundations do, and count only in what stood before the
		// merge; after it, a gap drawn at the clearance may be as much narrower as a join moves a wall's end.
		std::vector<std::pair<Line, Line>>
		gapsIn(const ConstructionWorld& world, const StructureGroup& structure, const std::vector<const WallSegment*>& walls, bool merged) {
			assets::ConstraintConfig constraints = assets::ConstructionRegistry::Get().constraints();
			if (merged) {
				constraints.minParallelClearanceMm -= kFloorGapClosedMm;
			}
			std::vector<AddedWall> judged;
			for (const WallSegment* wall : walls) {
				const Line line = lineOf(world, *wall);
				judged.push_back({.start = line.start, .end = line.end, .halfThicknessMm = line.half, .host = wall->hostFoundation});
			}
			const ConstructionValidator judge(constraints, world, structure.frame);
			auto						pairs = judge.checkWallClearance(world, judged).gaps;
			if (merged) {
				std::erase_if(pairs, [&world](const auto& pair) {
					return world.getSegment(pair.first)->hostFoundation != world.getSegment(pair.second)->hostFoundation;
				});
			}
			const auto across = judge.checkClearanceAcrossSeams(world, judged).gaps;
			const auto unclosed = seamState(world, structure, SeamWalls::Every, constraints.minParallelClearanceMm).unclosed;
			pairs.insert(pairs.end(), across.begin(), across.end());
			pairs.insert(pairs.end(), unclosed.begin(), unclosed.end());
			std::vector<std::pair<Line, Line>> gaps;
			for (const auto& [first, second] : pairs) {
				gaps.emplace_back(lineOf(world, *world.getSegment(first)), lineOf(world, *world.getSegment(second)));
			}
			return gaps;
		}

		std::vector<const WallSegment*> wallsOf(const ConstructionWorld& world, const StructureGroup& structure) {
			std::vector<const WallSegment*> walls;
			for (const SegmentId id : structure.walls) {
				walls.push_back(world.getSegment(id));
			}
			return walls;
		}

		// The rooms there are, and those there will be once every wall stands.
		std::pair<std::size_t, std::size_t> roomsIn(const ConstructionWorld& world, StructureId structure) {
			const auto count = [structure](const ConstructionWorld& read) {
				const StructureGroup& group = *std::ranges::find(read.structures(), structure, &StructureGroup::id);
				return detectRooms(read, group, seamClosures(read, group, SeamWalls::Built), kInvalidSegment).size();
			};
			const std::size_t standing = count(world);
			if (std::ranges::all_of(world.segments(), [structure](const WallSegment& wall) { return wall.structure != structure || isBuilt(wall); })) {
				return {standing, standing};
			}
			ConstructionWorld	   finished = world;
			std::vector<SegmentId> walls;
			for (const WallSegment& wall : world.segments()) {
				walls.push_back(wall.id);
			}
			for (const SegmentId wall : walls) {
				finished.setSegmentState(wall, FoundationState::Built);
			}
			return {standing, count(finished)};
		}

	} // namespace

	bool mergeLosesNothing(const ConstructionWorld& before, const ConstructionWorld& after, StructureId of) {
		const StructureGroup& structure = *std::ranges::find(after.structures(), of, &StructureGroup::id);
		const StructureGroup& stood = *std::ranges::find(before.structures(), of, &StructureGroup::id);
		if (structure.walls.empty() && stood.walls.empty()) {
			return true;
		}
		const std::vector<const WallSegment*> walls = wallsOf(after, structure);
		const std::vector<const WallSegment*> wallsBefore = wallsOf(before, stood);

		const auto sameOutline = [](const Foundation& was, const Foundation& is) {
			return was.ringMillimeters == is.ringMillimeters && was.holesMillimeters == is.holesMillimeters;
		};
		const auto onFloor = [&](const WallSegment& wall, const Line& line) {
			const Foundation* floor = after.get(wall.hostFoundation);
			const Foundation* was = before.get(wall.hostFoundation);
			return floor == nullptr || (was != nullptr && sameOutline(*was, *floor)) ||
				   bandContainedInRing(line.start, line.end, line.half - kRoundingMm, floor->region());
		};
		for (const WallSegment* wall : walls) {
			const Line line = lineOf(after, *wall);
			if (line.start == line.end || !onFloor(*wall, line)) {
				return false;
			}
			for (const WallSegment* other : walls) {
				if (other->id <= wall->id) {
					continue;
				}
				const Line otherLine = lineOf(after, *other);
				const auto relation = geometry::intersectSegments(line.start, line.end, otherLine.start, otherLine.end).relation;
				if (relation == geometry::SegmentRelation::ProperCrossing || relation == geometry::SegmentRelation::CollinearOverlap) {
					return false;
				}
			}
		}
		for (const WallSegment* wall : wallsBefore) {
			const Line line = lineOf(before, *wall);
			const Vec2d run = world::differenceMillimeters(line.start, line.end);
			const Vec2i64 middle = world::rounded(line.start, {run.x * 0.5, run.y * 0.5});
			if (std::ranges::none_of(walls, [&](const WallSegment* now) {
					const Line stands = lineOf(after, *now);
					return geometry::withinDistanceOfSegment(middle, stands.start, stands.end, joinReach(line.half, stands.half));
				})) {
				return false;
			}
		}

		// Two that a short wall of a merge joins end to end, side by side no further than it reaches, are as shut there as
		// two that meet at a corner.
		const auto joinedAtTheirEnds = [&](const Line& first, const Line& second) {
			const auto endsAt = [](const Line& line, const Vec2i64& place) { return line.start == place || line.end == place; };
			if (std::ranges::none_of(walls, [&](const WallSegment* wall) {
					const Line link = lineOf(after, *wall);
					return wall->madeByMerge && ((endsAt(first, link.start) && endsAt(second, link.end)) || (endsAt(first, link.end) && endsAt(second, link.start)));
				})) {
				return false;
			}
			const Vec2d	 run = world::differenceMillimeters(first.start, first.end);
			const double length = lengthOf(first);
			const auto	 along = [&](const Vec2i64& point) {
				  const Vec2d offset = world::differenceMillimeters(first.start, point);
				  return (offset.x * run.x + offset.y * run.y) / length;
			};
			const auto [low, high] = std::minmax({along(second.start), along(second.end)});
			return std::min(high, length) - std::max(low, 0.0) <= static_cast<double>(joinReach(first.half, second.half));
		};

		std::optional<std::vector<std::pair<Line, Line>>> gapsBefore;
		for (const auto& [first, second] : gapsIn(after, structure, walls, true)) {
			const auto was = [&](const std::pair<Line, Line>& gap) {
				const auto same = [](const Line& now, const Line& then) { return liesAlong(now, then, joinReach(now.half, then.half)); };
				// One now run on to the end of a wall that had the gap comes to it there.
				const auto stood = [&same](const Line& now, const Line& then) {
					const std::int64_t reach = joinReach(now.half, then.half);
					return same(now, then) || geometry::withinDistanceOfSegment(now.start, then.start, then.end, reach) ||
						   geometry::withinDistanceOfSegment(now.end, then.start, then.end, reach);
				};
				return (same(first, gap.first) && stood(second, gap.second)) || (stood(first, gap.first) && same(second, gap.second)) ||
					   (same(first, gap.second) && stood(second, gap.first)) || (stood(first, gap.second) && same(second, gap.first));
			};
			// The short walls a merge puts in fill what is between others: beside one is no way through.
			const bool filled = lengthOf(first) <= 2.0 * static_cast<double>(joinReach(first.half, first.half)) ||
								lengthOf(second) <= 2.0 * static_cast<double>(joinReach(second.half, second.half));
			if (filled || joinedAtTheirEnds(first, second)) {
				continue;
			}
			if (!gapsBefore) {
				gapsBefore = gapsIn(before, stood, wallsBefore, false);
			}
			if (std::ranges::none_of(*gapsBefore, was)) {
				return false;
			}
		}

		const auto [standing, planned] = roomsIn(after, structure.id);
		const auto [standingBefore, plannedBefore] = roomsIn(before, stood.id);
		if (standing < standingBefore || planned != plannedBefore) {
			return false;
		}

		const assets::ConstraintConfig& constraints = assets::ConstructionRegistry::Get().constraints();
		// A door taken at the least margin may have lost a rounding more since, and the little that a short wall leaning over
		// the corner takes: the door stands where it did. Before is judged by the same, so merges one after another take no
		// more between them than one may.
		constexpr std::int64_t kLeanMm = 20;
		assets::ConstraintConfig rounded = constraints;
		rounded.openingMarginMeters -= static_cast<float>(kRoundingMm + kLeanMm) / static_cast<float>(geometry::kMillimetersPerMeter);
		const ConstructionValidator		judge(rounded, after, structure.frame);
		const ConstructionValidator		judgeBefore(rounded, before, stood.frame);
		return after.openings().size() == before.openings().size() && std::ranges::all_of(after.openings(), [&](const Opening& opening) {
			const auto holds = [&](const ConstructionValidator& judging, const ConstructionWorld& world) {
				const Opening& there = *world.getOpening(opening.id);
				return holdsAfterSplit(
					judging.validateOpening(there.segment, there.t, there.type, there.material, there.thicknessPreset, there.id), static_cast<double>(rounded.openingMarginMeters)
				);
			};
			return after.getSegment(opening.segment)->structure != structure.id || holds(judge, after) || !holds(judgeBefore, before);
		});
	}

} // namespace construction
