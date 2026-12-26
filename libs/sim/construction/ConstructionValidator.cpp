#include "ConstructionValidator.h"

#include "BuildableGround.h"
#include "ConstructionWorld.h"
#include "ItemClearance.h"
#include "LeastDistance.h"
#include "OpeningGeometry.h"
#include "SeamClosure.h"
#include "SnapEngine.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"
#include "WallJoin.h"

#include "../ecs/components/StructureBlueprint.h"

#include <assets/ConstructionRegistry.h>

#include <boolean/RingBoolean.h>
#include <offset/WallOffset.h>
#include <polygon/ChainSplice.h>
#include <polygon/Polygon.h>
#include <polygon/Region.h>
#include <predicates/Predicates.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace construction {

	namespace {

		// The angle (degrees) between directions `u` and `v`. Float math from integer mm vectors; thresholds are
		// coarse (~30 deg) so this matches geometry::minInteriorAngle. Returns 0 for a zero direction.
		double angleBetweenDegrees(const geometry::Vec2i64& u, const geometry::Vec2i64& v) {
			const double ux = static_cast<double>(u.x);
			const double uy = static_cast<double>(u.y);
			const double vx = static_cast<double>(v.x);
			const double vy = static_cast<double>(v.y);
			const double lenU = std::sqrt(ux * ux + uy * uy);
			const double lenV = std::sqrt(vx * vx + vy * vy);
			if (lenU == 0.0 || lenV == 0.0) {
				return 0.0;
			}
			double cosA = (ux * vx + uy * vy) / (lenU * lenV);
			cosA = std::clamp(cosA, -1.0, 1.0);
			return std::acos(cosA) * (180.0 / std::numbers::pi);
		}

		// Interior angle (degrees) at vertex `b` formed by edges (a->b) and (b->c).
		double cornerAngleDegrees(const geometry::Vec2i64& a, const geometry::Vec2i64& b, const geometry::Vec2i64& c) {
			return angleBetweenDegrees(a - b, c - b);
		}

		double lengthOf(const geometry::Vec2i64& run) {
			return std::sqrt(geometry::dot(run, run).toDouble());
		}

		// Whether the run from `from` to `to` is shorter than `leastMm` as drawn.
		bool shorterThan(const geometry::Vec2i64& from, const geometry::Vec2i64& to, std::int64_t leastMm) {
			const geometry::Vec2i64 run = to - from;
			return geometry::dot(run, run) < geometry::Int128::product(leastMeasuredMm(leastMm), leastMeasuredMm(leastMm));
		}

		// Whether a corner or junction of `angleDegrees` is tighter than the junction angle, allowing for what
		// rounding to the millimetre can turn it by (wallAngleRoundingDegrees). A chain's own corners and the
		// junctions it makes with other walls are held to this one test.
		bool tighterThanJunction(double angleDegrees, const assets::ConstraintConfig& constraints) {
			return angleDegrees <
				   static_cast<double>(constraints.minWallJunctionAngleDegrees) - wallAngleRoundingDegrees(constraints.minSegmentLengthMm);
		}

		// The smallest angle at `joint` between the new wall from `start` to `end` and the stored wall `other`,
		// whose piece from `otherStart` to `otherEnd` they meet on. Each wall reaches out of the joint along the
		// line it was drawn as, toward each of its ends that is not the joint itself (one arm at an end, two where
		// the joint splits it): a piece a few centimetres long between earlier junctions leans by up to the join
		// tolerance at each end, and measuring on it would turn the angle by as much as a degree or two.
		double joinAngleDegrees(
			const geometry::Vec2i64& start,
			const geometry::Vec2i64& end,
			const WallInFrame&		 other,
			const geometry::Vec2i64& otherStart,
			const geometry::Vec2i64& otherEnd,
			const geometry::Vec2i64& joint
		) {
			std::array<geometry::Vec2i64, 2> arms{};
			std::size_t						 armCount = 0;
			if (end != joint) {
				arms[armCount++] = end - start;
			}
			if (start != joint) {
				arms[armCount++] = start - end;
			}
			const geometry::Vec2i64 along = other.lineEnd - other.lineStart;
			const geometry::Int128	footOfJoint = geometry::dot(joint - other.lineStart, along);
			double					smallest = 180.0;
			for (const geometry::Vec2i64& otherEndpoint : {otherStart, otherEnd}) {
				if (otherEndpoint == joint) {
					continue;
				}
				const bool				forward = footOfJoint < geometry::dot(otherEndpoint - other.lineStart, along);
				const geometry::Vec2i64 otherArm = forward ? along : geometry::Vec2i64{} - along;
				for (std::size_t index = 0; index < armCount; ++index) {
					smallest = std::min(smallest, angleBetweenDegrees(arms[index], otherArm));
				}
			}
			return smallest;
		}

		// True if the two bands' interiors intersect: a proper edge crossing /
		// collinear overlap between them, or a corner of one strictly inside the
		// other. Rings are CCW 4-corner bands (geometry::band output).
		bool bandsOverlap(const geometry::Ring& p, const geometry::Ring& q) {
			const std::size_t np = p.size();
			const std::size_t nq = q.size();
			for (std::size_t i = 0; i < np; ++i) {
				const auto& a0 = p[i];
				const auto& a1 = p[(i + 1) % np];
				for (std::size_t k = 0; k < nq; ++k) {
					const auto& b0 = q[k];
					const auto& b1 = q[(k + 1) % nq];
					const auto	rel = geometry::intersectSegments(a0, a1, b0, b1).relation;
					if (rel == geometry::SegmentRelation::ProperCrossing || rel == geometry::SegmentRelation::CollinearOverlap) {
						return true;
					}
				}
			}
			// No edge crossing: one band may still sit fully inside the other.
			for (const auto& c : p) {
				if (geometry::pointInPolygon(c, q) == geometry::PointInPolygon::Inside) {
					return true;
				}
			}
			for (const auto& c : q) {
				if (geometry::pointInPolygon(c, p) == geometry::PointInPolygon::Inside) {
					return true;
				}
			}
			return false;
		}

		// Whether walls hosted on `host` and on `other` stand on either side of a seam.
		bool acrossASeam(const ConstructionWorld& world, const world::Frame& frame, FoundationId host, FoundationId other) {
			const Foundation* first = world.get(host);
			const Foundation* second = world.get(other);
			return first != nullptr && second != nullptr && areSeamPartners(frame, world, *first, *second);
		}

		// Whether any of `added` comes within `clearanceMm` of a wall of `world` across a seam. The foundations meeting
		// come first, from their boxes, so a world where none of the added walls' foundations meets another reads no
		// wall; then only the walls on the foundations that do.
		bool nearAWallAcrossASeam(
			const ConstructionWorld& world, const world::Frame& frame, const std::vector<AddedWall>& added, std::int64_t clearanceMm
		) {
			const SeamNeighbourhood neighbourhood(world, piecesInReach(world, frame), 0);
			if (std::ranges::all_of(added, [&neighbourhood](const AddedWall& wall) {
					return neighbourhood.partnersOf(wall.host).empty();
				})) {
				return false;
			}
			std::vector<geometry::Ring> spans;
			spans.reserve(added.size());
			for (const AddedWall& wall : added) {
				spans.push_back(
					wall.halfThicknessMm > 0 ? geometry::band(wall.start, wall.end, wall.halfThicknessMm)
											 : geometry::Ring{wall.start, wall.end}
				);
			}
			const auto& registry = assets::ConstructionRegistry::Get();
			for (const WallSegment& other : world.segments()) {
				const auto across = [&](const AddedWall& wall) {
					return std::ranges::binary_search(neighbourhood.partnersOf(wall.host), other.hostFoundation);
				};
				if (std::ranges::none_of(added, across)) {
					continue;
				}
				const std::optional<geometry::Vec2i64> first = vertexInFrame(frame, world, other.v0);
				const std::optional<geometry::Vec2i64> second = vertexInFrame(frame, world, other.v1);
				const assets::ThicknessPreset*		   preset = registry.getThicknessPreset(other.material, other.thicknessPreset);
				if (!first || !second || preset == nullptr || preset->halfThicknessMm <= 0) {
					continue;
				}
				const geometry::Ring band = geometry::band(*first, *second, preset->halfThicknessMm);
				for (std::size_t index = 0; index < added.size(); ++index) {
					if (across(added[index]) && bandsCloserThan(spans[index], band, clearanceMm)) {
						return true;
					}
				}
			}
			return false;
		}

		// Whether `point` lies within a flush wall's reach (`halfThicknessMm`, the flush inset's safety, and the seam
		// slack) of the outline of `neighbour`, a foundation meeting `host` at a seam.
		bool endWithinFlushReachOf(
			const ConstructionWorld& world,
			const world::Frame&		 frame,
			const geometry::Vec2i64& point,
			std::int64_t			 halfThicknessMm,
			FoundationId			 host,
			FoundationId			 neighbour
		) {
			const Foundation* own = world.get(host);
			const Foundation*  other = world.get(neighbour);
			const std::int64_t reach = halfThicknessMm + snap_guides::kFlushInsetSafetyMm + kSeamSlackMm;
			if (own == nullptr || other == nullptr || !areSeamPartners(frame, world, *own, *other)) {
				return false;
			}
			const std::optional<geometry::RegionPolygon> outline = inFrame(frame, world, *other);
			return outline && geometry::vertexTouchesRegion(point, *outline, reach);
		}

		// The cap of a wall `halfThicknessMm` thick ending at `end`, coming from `start`: the band's two corners there.
		geometry::Ring endCap(const geometry::Vec2i64& end, const geometry::Vec2i64& start, std::int64_t halfThicknessMm) {
			const geometry::Ring band = geometry::band(start, end, halfThicknessMm);
			geometry::Ring		 cap;
			for (const geometry::Vec2i64& corner : band) {
				if (geometry::dot(corner - end, corner - end) < geometry::dot(corner - start, corner - start)) {
					cap.push_back(corner);
				}
			}
			return cap;
		}

		// A wall of the world after a commit, as the clearance rule reads it. An end is free when no other wall meets it.
		struct JudgedWall {
			const WallSegment*			 wall = nullptr;
			geometry::Vec2i64			 start;
			geometry::Vec2i64			 end;
			geometry::Vec2i64			 lineDirection; // of the wall it was drawn as
			std::int64_t				 halfThicknessMm = 0;
			geometry::Ring				 band;
			std::vector<geometry::Vec2d> points; // where its outer faces run on to at the corners it makes
			bool						 startFree = false;
			bool						 endFree = false;
			bool						 added = false;
		};

		// Whether the centre lines from `firstStart` to `firstEnd` and from `secondStart` to `secondEnd` come within
		// `distanceMm` of each other.
		bool centreLinesWithin(
			const geometry::Vec2i64& firstStart,
			const geometry::Vec2i64& firstEnd,
			const geometry::Vec2i64& secondStart,
			const geometry::Vec2i64& secondEnd,
			std::int64_t			 distanceMm
		) {
			return geometry::intersectSegments(firstStart, firstEnd, secondStart, secondEnd).relation != geometry::SegmentRelation::Disjoint ||
				   geometry::withinDistanceOfSegment(firstStart, secondStart, secondEnd, distanceMm) ||
				   geometry::withinDistanceOfSegment(firstEnd, secondStart, secondEnd, distanceMm) ||
				   geometry::withinDistanceOfSegment(secondStart, firstStart, firstEnd, distanceMm) ||
				   geometry::withinDistanceOfSegment(secondEnd, firstStart, firstEnd, distanceMm);
		}

		// Whether two bands touch, to within the rounding of a millimetre point: no ground opens between them there.
		bool touching(const geometry::Ring& first, const geometry::Ring& second) {
			return bandsCloserThan(first, second, kSeamSlackMm);
		}

		using Corners = std::array<geometry::Vec2d, 4>;

		// Where two walls' faces come nearest, and how far apart they are there: less than nothing where the walls stand in
		// one another.
		struct Nearest {
			geometry::Vec2d at;
			double			apart = 0.0;
		};

		double cross(const geometry::Vec2d& first, const geometry::Vec2d& second) {
			return first.x * second.y - first.y * second.x;
		}

		geometry::Vec2d toDouble(const geometry::Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		// The band of `wall` grown by `growMm` all round, counter-clockwise.
		Corners grownBand(const JudgedWall& wall, double growMm) {
			const geometry::Vec2d start = toDouble(wall.start);
			const geometry::Vec2d end = toDouble(wall.end);
			const double		  length = geometry::length(end - start);
			const geometry::Vec2d along = length > 0.0 ? (end - start) * (1.0 / length) : geometry::Vec2d{1.0, 0.0};
			const geometry::Vec2d across{-along.y, along.x};
			const double		  half = static_cast<double>(wall.halfThicknessMm) + growMm;
			const geometry::Vec2d from = start - along * growMm;
			const geometry::Vec2d to = end + along * growMm;
			return {from - across * half, to - across * half, to + across * half, from + across * half};
		}

		// The stretch of the run from `from` to `to`, as fractions of it, inside the counter-clockwise convex `corners`.
		std::optional<std::pair<double, double>> insideConvex(const geometry::Vec2d& from, const geometry::Vec2d& to, const Corners& corners) {
			double				  enter = 0.0;
			double				  leave = 1.0;
			const geometry::Vec2d run = to - from;
			for (std::size_t index = 0; index < corners.size(); ++index) {
				const geometry::Vec2d edge = corners[(index + 1) % corners.size()] - corners[index];
				const double		  offset = cross(edge, from - corners[index]);
				const double		  change = cross(edge, run);
				if (change == 0.0) {
					if (offset < 0.0) {
						return std::nullopt;
					}
					continue;
				}
				const double fraction = -offset / change;
				if (change > 0.0) {
					enter = std::max(enter, fraction);
				} else {
					leave = std::min(leave, fraction);
				}
				if (enter > leave) {
					return std::nullopt;
				}
			}
			return std::pair{enter, leave};
		}

		geometry::Vec2d nearestOnSegment(const geometry::Vec2d& point, const geometry::Vec2d& start, const geometry::Vec2d& end) {
			const geometry::Vec2d run = end - start;
			const double		  squared = run.x * run.x + run.y * run.y;
			if (squared == 0.0) {
				return start;
			}
			const double fraction = std::clamp(((point.x - start.x) * run.x + (point.y - start.y) * run.y) / squared, 0.0, 1.0);
			return start + run * fraction;
		}

		Nearest nearestBetween(const geometry::Ring& first, const geometry::Ring& second) {
			// The widest of the gaps between them across each of their sides: they are convex, so none means they overlap.
			double across = std::numeric_limits<double>::lowest();
			for (const auto& [sides, points] : {std::pair{&first, &second}, std::pair{&second, &first}}) {
				for (std::size_t side = 0; side < sides->size(); ++side) {
					const geometry::Vec2d start = toDouble((*sides)[side]);
					const geometry::Vec2d run = toDouble((*sides)[(side + 1) % sides->size()]) - start;
					const double		  length = geometry::length(run);
					if (length == 0.0) {
						continue;
					}
					double least = std::numeric_limits<double>::max();
					for (const geometry::Vec2i64& point : *points) {
						least = std::min(least, -cross(run, toDouble(point) - start) / length);
					}
					across = std::max(across, least);
				}
			}
			Nearest nearest{.at = {}, .apart = std::numeric_limits<double>::max()};
			for (const auto& [points, sides] : {std::pair{&first, &second}, std::pair{&second, &first}}) {
				for (const geometry::Vec2i64& corner : *points) {
					const geometry::Vec2d point = toDouble(corner);
					for (std::size_t side = 0; side < sides->size(); ++side) {
						const geometry::Vec2d on = nearestOnSegment(point, toDouble((*sides)[side]), toDouble((*sides)[(side + 1) % sides->size()]));
						if (const double apart = geometry::length(on - point); apart < nearest.apart) {
							nearest = {.at = (on + point) * 0.5, .apart = apart};
						}
					}
				}
			}
			if (across < 0.0) {
				nearest.apart = across;
			}
			return nearest;
		}

		// Where the outline of `band` comes nearest `point`.
		Nearest apartFrom(const geometry::Vec2d& point, const geometry::Ring& band) {
			Nearest nearest{.at = {}, .apart = std::numeric_limits<double>::max()};
			for (std::size_t side = 0; side < band.size(); ++side) {
				const geometry::Vec2d on = nearestOnSegment(point, toDouble(band[side]), toDouble(band[(side + 1) % band.size()]));
				if (const double apart = geometry::length(on - point); apart < nearest.apart) {
					nearest = {.at = on, .apart = apart};
				}
			}
			return nearest;
		}

		// How far the left face of a wall leaving a corner along `way` runs on past it, to meet the right face of the wall
		// leaving along `next`, which is the next one round to the left: none where they turn that side inward.
		double cornerReach(const geometry::Vec2d& way, double half, const geometry::Vec2d& next, double nextHalf) {
			const double sine = cross(way, next);
			if (sine >= 0.0) {
				return 0.0;
			}
			const double cosine = way.x * next.x + way.y * next.y;
			// Two that run nearly straight on, one thicker, meet in a step and make no point.
			constexpr double kNearlyStraightCosine = -0.9;
			const double	 reach = -((cosine < kNearlyStraightCosine ? half : nextHalf) + half * cosine) / sine;
			return std::clamp(reach, 0.0, geometry::kDefaultMiterLimit * half);
		}

		// Points along a band's outline are this far apart at most when the ground beside it is searched for open ground.
		constexpr double kOutlineStepMm = 25.0;

		// Whether a wall of `others` stands in all the open ground narrower than `measuredMm` between the bands of
		// `first` and `second`. The ground is searched along the shortest run from each point along either band's
		// outline to the other band: a run that short is walled when more than the seam slack of it lies in another
		// wall's band, grown by the slack so two walls touching leave no crack between them. With no run that short
		// found, nothing is known walled.
		bool groundBetweenIsWalled(const JudgedWall& first, const JudgedWall& second, const std::vector<Corners>& others, std::int64_t measuredMm) {
			if (others.empty()) {
				return false;
			}
			const double slack = static_cast<double>(kSeamSlackMm);
			const double measured = static_cast<double>(measuredMm);
			bool		 found = false;
			std::vector<std::pair<double, double>> inside;
			for (const auto& [from, to] : {std::pair{&first, &second}, std::pair{&second, &first}}) {
				const geometry::Ring& outline = from->band;
				const geometry::Ring& target = to->band;
				for (std::size_t edge = 0; edge < outline.size(); ++edge) {
					const geometry::Vec2d edgeStart = toDouble(outline[edge]);
					const geometry::Vec2d edgeEnd = toDouble(outline[(edge + 1) % outline.size()]);
					const double		  edgeLength = geometry::length(edgeEnd - edgeStart);
					const int			  steps = std::max(1, static_cast<int>(std::ceil(edgeLength / kOutlineStepMm)));
					// Only the stretch of the edge alongside the other band, within the measured distance of its corners
					// along the edge, can be nearer it than that: the samples past it are never a gap.
					int firstStep = 0;
					int lastStep = steps;
					if (edgeLength > 0.0) {
						const geometry::Vec2d along = (edgeEnd - edgeStart) * (1.0 / edgeLength);
						double				  low = std::numeric_limits<double>::max();
						double				  high = std::numeric_limits<double>::lowest();
						for (const geometry::Vec2i64& corner : target) {
							const geometry::Vec2d offset = toDouble(corner) - edgeStart;
							const double		  at = offset.x * along.x + offset.y * along.y;
							low = std::min(low, at);
							high = std::max(high, at);
						}
						const double stepLength = edgeLength / steps;
						firstStep = std::max(0, static_cast<int>(std::floor((low - measured) / stepLength)));
						lastStep = std::min(steps, static_cast<int>(std::ceil((high + measured) / stepLength)));
					}
					for (int step = firstStep; step <= lastStep; ++step) {
						const geometry::Vec2d point = edgeStart + (edgeEnd - edgeStart) * (static_cast<double>(step) / steps);
						geometry::Vec2d		  nearest = toDouble(target[0]);
						double				  distance = std::numeric_limits<double>::max();
						for (std::size_t side = 0; side < target.size(); ++side) {
							const geometry::Vec2d candidate =
								nearestOnSegment(point, toDouble(target[side]), toDouble(target[(side + 1) % target.size()]));
							if (const double reach = geometry::length(candidate - point); reach < distance) {
								distance = reach;
								nearest = candidate;
							}
						}
						if (distance <= slack || distance >= measured) {
							continue;
						}
						found = true;
						inside.clear();
						for (const Corners& other : others) {
							if (const auto stretch = insideConvex(point, nearest, other)) {
								inside.push_back(*stretch);
							}
						}
						std::ranges::sort(inside);
						double covered = 0.0;
						double reached = 0.0;
						for (const auto& [enter, leave] : inside) {
							if (leave > reached) {
								covered += leave - std::max(enter, reached);
								reached = leave;
							}
						}
						if (covered * distance <= slack) {
							return false;
						}
					}
				}
			}
			return found;
		}

		// The clearance rule over the walls near the walls a commit added, every answer worked out once per judgement:
		// which walls come within the clearance of each other, where each two join, which free ends close a seam, and which foundations meet at one.
		class ClearanceJudgement {
		  public:
			ClearanceJudgement(const ConstructionWorld& world, const world::Frame& frame, const assets::ConstraintConfig& constraints)
				: world_(world),
				  frame_(frame),
				  constraints_(constraints),
				  clearance_(constraints.minParallelClearanceMm) {}

			std::vector<JudgedWall>				  walls;
			std::vector<std::vector<std::size_t>> nearby; // per added wall, the walls whose centre lines come within reach of it

			// Files every wall under the grid cells its centre line's box covers, once the walls are in.
			void index() {
				for (std::size_t wall = 0; wall < walls.size(); ++wall) {
					forEachCell(walls[wall].start, walls[wall].end, 0, [&](std::int64_t key) { cells_[key].push_back(wall); });
					thickestHalfMm_ = std::max(thickestHalfMm_, walls[wall].halfThicknessMm);
				}
				seen_.assign(walls.size(), 0);
			}

			// The walls other than `wall` whose centre lines come within reach of its own for a gap of `gapMm`: only those
			// filed under the cells near it are measured.
			std::vector<std::size_t> withinReachOf(std::size_t wall, std::int64_t gapMm) {
				std::vector<std::size_t> found;
				++stamp_;
				const std::int64_t grow = walls[wall].halfThicknessMm + thickestHalfMm_ + gapMm;
				forEachCell(walls[wall].start, walls[wall].end, grow, [&](std::int64_t key) {
					const auto cell = cells_.find(key);
					if (cell == cells_.end()) {
						return;
					}
					for (const std::size_t other : cell->second) {
						if (other == wall || seen_[other] == stamp_) {
							continue;
						}
						seen_[other] = stamp_;
						if (withinReach(wall, other, gapMm)) {
							found.push_back(other);
						}
					}
				});
				return found;
			}

			const geometry::Ring& bandOf(std::size_t index) {
				JudgedWall& wall = walls[index];
				if (wall.band.empty()) {
					wall.band = geometry::band(wall.start, wall.end, wall.halfThicknessMm);
					findPoints(wall);
				}
				return wall.band;
			}

			// Whether the centre lines of `first` and `second` come close enough for their bands to be within `gapMm`.
			bool withinReach(std::size_t first, std::size_t second, std::int64_t gapMm) const {
				const JudgedWall& one = walls[first];
				const JudgedWall& other = walls[second];
				return centreLinesWithin(one.start, one.end, other.start, other.end, one.halfThicknessMm + other.halfThicknessMm + gapMm);
			}

			// Whether walls `first` and `second` leave open ground narrower than the clearance between them. Bands that
			// close the clearance are a pocket or a slot unless the gap is walled or a corner. Walled: a wall stands in
			// every run of open ground that short between them, as a third wall standing between two partitions that
			// meet it from either side. A corner: they meet at the junction angle or more (two walls side by side are a
			// slot whatever joins them), and either touch or reach each other along walls that join there, beside the gap,
			// with neither having a free end within the clearance of the other (an end stopping short of a wall leaves a
			// slit, and on one floor so does an end that touches it and joins nothing). Joined further off, round the far side of a room, the gap is as open as any. An end that
			// may close a seam against a neighbour's wall is the seam rule's.
			bool gap(std::size_t first, std::size_t second) {
				const JudgedWall&  one = walls[first];
				const JudgedWall&  other = walls[second];
				const std::int64_t measured = leastMeasuredMm(clearance_);
				const bool		   bandsNear = bandsCloserThan(bandOf(first), bandOf(second), measured);
				if (!bandsNear && one.points.empty() && other.points.empty()) {
					return false;
				}
				std::vector<std::size_t> between;
				for (const std::size_t index : nearby[first]) {
					if (index != second && near(first, index) && near(second, index)) {
						between.push_back(index);
					}
				}
				std::vector<Corners> others;
				others.reserve(between.size());
				for (const std::size_t index : between) {
					others.push_back(grownBand(walls[index], static_cast<double>(kSeamSlackMm)));
				}
				if (pointReaches(first, second, between, others, measured) || pointReaches(second, first, between, others, measured)) {
					return true;
				}
				if (!bandsNear || groundBetweenIsWalled(one, other, others, measured)) {
					return false;
				}
				const double angle = angleBetweenDegrees(
					one.lineDirection, other.lineDirection
				);
				if (tighterThanJunction(std::min(angle, 180.0 - angle), constraints_) && alongside(one, other)) {
					return !backToBack(first, second);
				}
				// Asked before whether they touch: on one floor an end that comes to a wall joins it (faceUnderEnd), so one that
				// only touches is as open as any other.
				const bool	  endStopsShort = freeEndWithin(first, second, measured) || freeEndWithin(second, first, measured);
				if (endStopsShort && one.wall->hostFoundation == other.wall->hostFoundation) {
					return true;
				}
				const Nearest nearest = nearestBetween(one.band, other.band);
				if (std::abs(nearest.apart) <= static_cast<double>(kSeamSlackMm) || touchingPoint(first, second)) {
					return false;
				}
				if (endStopsShort) {
					return true;
				}
				return !linkedBeside(nearest.at, first, second, std::move(between));
			}

			// Whether two walls stand face to face either side of a seam, each flush with it, over all they share of its
			// length: the seam closes what the flush inset leaves between them.
			bool backToBack(std::size_t first, std::size_t second) {
				if (!meetAtASeam(walls[first].wall->hostFoundation, walls[second].wall->hostFoundation)) {
					return false;
				}
				const std::int64_t reach =
					walls[first].halfThicknessMm + walls[second].halfThicknessMm + 2 * snap_guides::kFlushInsetSafetyMm + kSeamSlackMm;
				for (const auto& [ends, line] : {std::pair{&walls[first], &walls[second]}, std::pair{&walls[second], &walls[first]}}) {
					const geometry::Vec2i64 run = line->end - line->start;
					for (const geometry::Vec2i64& end : {ends->start, ends->end}) {
						const bool alongside = geometry::dot(end - line->start, run).sign() > 0 && geometry::dot(end - line->end, run).sign() < 0;
						if (alongside && !geometry::withinDistanceOfSegment(end, line->start, line->end, reach)) {
							return false;
						}
					}
				}
				return true;
			}

			bool meetAtASeam(FoundationId first, FoundationId second) {
				const auto key = std::minmax(first, second);
				const auto found = seams_.find(key);
				if (found != seams_.end()) {
					return found->second;
				}
				return seams_[key] = acrossASeam(world_, frame_, first, second);
			}

		  private:
			// Whether the bands of `first` and `second` come within the clearance.
			bool near(std::size_t first, std::size_t second) {
				const auto key = std::minmax(first, second);
				const auto found = near_.find(key);
				if (found != near_.end()) {
					return found->second;
				}
				return near_[key] = withinReach(first, second, clearance_) && bandsCloserThan(bandOf(first), bandOf(second), clearance_);
			}

			// Where two walls join: at a corner they share, where their bands touch, at the free end of one that closes a
			// seam against the other, or by a short wall a merge put in. None where nothing joins them.
			const std::optional<geometry::Vec2d>& jointOf(std::size_t first, std::size_t second) {
				const auto key = std::minmax(first, second);
				const auto found = joints_.find(key);
				if (found != joints_.end()) {
					return found->second;
				}
				std::optional<geometry::Vec2d>& joint = joints_[key];
				const JudgedWall&				one = walls[first];
				const JudgedWall&				other = walls[second];
				if (one.wall->v0 == other.wall->v0 || one.wall->v0 == other.wall->v1) {
					joint = toDouble(one.start);
				} else if (one.wall->v1 == other.wall->v0 || one.wall->v1 == other.wall->v1) {
					joint = toDouble(one.end);
				} else if (const std::optional<geometry::Vec2d> closed = closedAt(first, second)) {
					joint = closed;
				} else if (withinReach(first, second, kSeamSlackMm) && touching(bandOf(first), bandOf(second))) {
					joint = nearestBetween(bandOf(first), bandOf(second)).at;
				} else if (const std::optional<geometry::Vec2d> point = touchingPoint(first, second)) {
					joint = point;
				} else if (const std::optional<geometry::Vec2i64> linked = linkedByMerge(one, *other.wall)) {
					joint = toDouble(*linked);
				}
				return joint;
			}

			// The end of `one` that a short wall a merge put in joins to an end of `other`.
			std::optional<geometry::Vec2i64> linkedByMerge(const JudgedWall& one, const WallSegment& other) const {
				for (const auto& [end, at] : {std::pair{one.wall->v0, one.start}, std::pair{one.wall->v1, one.end}}) {
					for (const SegmentId id : world_.getVertex(end)->segments) {
						const WallSegment& link = *world_.getSegment(id);
						const VertexId	   far = link.v0 == end ? link.v1 : link.v0;
						if (link.madeByMerge && (far == other.v0 || far == other.v1)) {
							return at;
						}
					}
				}
				return std::nullopt;
			}

			// The point of a corner either wall makes that touches the other wall, or the point of a corner of its.
			std::optional<geometry::Vec2d> touchingPoint(std::size_t first, std::size_t second) {
				// Two flush corners either side of a point the foundations share, each inset from both its edges.
				const double cornersApart = static_cast<double>(kSeamSlackMm + 2 * snap_guides::kFlushInsetSafetyMm);
				for (const auto& [wall, other] : {std::pair{first, second}, std::pair{second, first}}) {
					const geometry::Ring& band = bandOf(other);
					bandOf(wall);
					for (const geometry::Vec2d& point : walls[wall].points) {
						if (apartFrom(point, band).apart <= static_cast<double>(kSeamSlackMm) ||
							std::ranges::any_of(walls[other].points, [&](const geometry::Vec2d& corner) {
								return geometry::length(corner - point) <= cornersApart;
							})) {
							return point;
						}
					}
				}
				return std::nullopt;
			}

			// Whether two walls run alongside one another, back to back across a seam.
			bool faceEachOther(std::size_t first, std::size_t second) {
				const JudgedWall& one = walls[first];
				const JudgedWall& other = walls[second];
				const double	  angle = angleBetweenDegrees(one.lineDirection, other.lineDirection);
				if (!tighterThanJunction(std::min(angle, 180.0 - angle), constraints_)) {
					return false;
				}
				return alongside(one, other) && backToBack(first, second);
			}

			// Whether `one` passes `other` for more than the thinner's half thickness, rather than starting where it stops.
			static bool alongside(const JudgedWall& one, const JudgedWall& other) {
				const geometry::Vec2d run = toDouble(other.end) - toDouble(other.start);
				const double		  length = geometry::length(run);
				const auto			  at = [&](const geometry::Vec2i64& point) {
					   const geometry::Vec2d offset = toDouble(point) - toDouble(other.start);
					   return (offset.x * run.x + offset.y * run.y) / length;
				};
				const auto [low, high] = std::minmax(at(one.start), at(one.end));
				const auto past = static_cast<double>(std::min(one.halfThicknessMm, other.halfThicknessMm));
				return high > past && low < length - past;
			}

			// Whether `first` and `second` reach each other along `between`, walls near both, that join beside `gap`; or one
			// wall joins both, and one of them there: where it ends it is as near the other as what goes on from it.
			bool linkedBeside(const geometry::Vec2d& gap, std::size_t first, std::size_t second, std::vector<std::size_t> between) {
				std::unordered_map<std::size_t, std::size_t> parent;
				const auto									 root = [&parent](std::size_t wall) {
					  std::size_t top = wall;
					  while (parent.contains(top) && parent[top] != top) {
						  top = parent[top];
					  }
					  return top;
				};
				const double beside = static_cast<double>(clearance_ + walls[first].halfThicknessMm + walls[second].halfThicknessMm);
				const auto	 joinBeside = [&](std::size_t one, std::size_t other) {
					  const std::optional<geometry::Vec2d>& joint = jointOf(one, other);
					  return joint && geometry::length(*joint - gap) <= beside;
				};
				if (std::ranges::any_of(between, [&](std::size_t wall) {
						return (joinBeside(wall, first) && jointOf(wall, second)) || (joinBeside(wall, second) && jointOf(wall, first));
					})) {
					return true;
				}
				between.push_back(first);
				between.push_back(second);
				for (std::size_t index = 0; index < between.size(); ++index) {
					for (std::size_t later = index + 1; later < between.size(); ++later) {
						if (joinBeside(between[index], between[later]) || faceEachOther(between[index], between[later])) {
							parent[root(between[index])] = root(between[later]);
						}
					}
				}
				return root(first) == root(second);
			}

			// Whether the point of a corner `wall` makes comes that near `other` with nothing closing the ground between: a
			// corner stands out past the ends of the walls that make it.
			bool pointReaches(std::size_t wall, std::size_t other, const std::vector<std::size_t>& between, const std::vector<Corners>& others, std::int64_t measuredMm) {
				const geometry::Ring& band = bandOf(other);
				for (const geometry::Vec2d& point : walls[wall].points) {
					const auto [nearest, apart] = apartFrom(point, band);
					const geometry::Vec2i64 place{geometry::roundHalfUp(point.x), geometry::roundHalfUp(point.y)};
					const bool				within = geometry::pointInPolygon(place, band) == geometry::PointInPolygon::Inside;
					if (apart <= static_cast<double>(kSeamSlackMm) || (!within && apart >= static_cast<double>(measuredMm))) {
						continue;
					}
					const bool walled = !within && std::ranges::any_of(others, [&](const Corners& third) {
						const auto stretch = insideConvex(point, nearest, third);
						return stretch && (stretch->second - stretch->first) * apart > 2.0 * static_cast<double>(kSeamSlackMm);
					});
					if (!walled && !linkedBeside(point, wall, other, between)) {
						return true;
					}
				}
				return false;
			}

			// The points of the corners `wall` makes with the walls at its ends.
			void findPoints(JudgedWall& wall) const {
				for (const bool atStart : {true, false}) {
					const VertexId		   vertex = atStart ? wall.wall->v0 : wall.wall->v1;
					const geometry::Vec2d  corner = toDouble(atStart ? wall.start : wall.end);
					const geometry::Vec2d  run = toDouble(atStart ? wall.end : wall.start) - corner;
					const geometry::Vec2d  way = run * (1.0 / geometry::length(run));
					// The walls next round to the left and to the right, by the turn to each from this one.
					double			leftTurn = 360.0;
					double			rightTurn = 360.0;
					geometry::Vec2d left;
					geometry::Vec2d right;
					double			leftHalf = 0.0;
					double			rightHalf = 0.0;
					for (const SegmentId id : world_.getVertex(vertex)->segments) {
						const WallSegment* next = id != wall.wall->id ? world_.getSegment(id) : nullptr;
						const auto		   far = next != nullptr ? vertexInFrame(frame_, world_, next->v0 == vertex ? next->v1 : next->v0) : std::nullopt;
						if (!far || toDouble(*far) == corner) {
							continue;
						}
						const geometry::Vec2d nextRun = toDouble(*far) - corner;
						const geometry::Vec2d nextWay = nextRun * (1.0 / geometry::length(nextRun));
						double				  turn = std::atan2(cross(way, nextWay), way.x * nextWay.x + way.y * nextWay.y) * 180.0 / std::numbers::pi;
						turn += turn <= 0.0 ? 360.0 : 0.0;
						if (turn < leftTurn) {
							leftTurn = turn;
							left = nextWay;
							leftHalf = static_cast<double>(construction::halfThicknessMm(*next));
						}
						if (360.0 - turn < rightTurn) {
							rightTurn = 360.0 - turn;
							right = nextWay;
							rightHalf = static_cast<double>(construction::halfThicknessMm(*next));
						}
					}
					if (leftHalf == 0.0) {
						continue;
					}
					const double half = static_cast<double>(wall.halfThicknessMm);
					const auto	 mirrored = [](const geometry::Vec2d& turned) { return geometry::Vec2d{turned.x, -turned.y}; };
					const double onLeft = cornerReach(way, half, left, leftHalf);
					const double onRight = cornerReach(mirrored(way), half, mirrored(right), rightHalf);
					// On the left of the way out of this end, and on the right.
					for (const auto& [side, reach] : {std::pair{1.0, onLeft}, std::pair{-1.0, onRight}}) {
						if (reach <= 0.0) {
							continue;
						}
						wall.points.push_back({corner.x - side * way.y * half - way.x * reach, corner.y + side * way.x * half - way.y * reach});
					}
				}
			}

			// Whether a free end of `wall` is a wall end at `end`, coming from `from`, that may close a seam against
			// `partner`: it lies within a flush wall's reach of the partner's foundation, which meets the wall's at a
			// seam, and the partner's band comes within the clearance of its cap. Whether it does is the seam rule's to
			// judge (checkSeamClosures), so the gap there is not this rule's.
			bool closesAtSeam(std::size_t wall, bool atStart, std::size_t partner) {
				const JudgedWall&		 one = walls[wall];
				const geometry::Vec2i64& end = atStart ? one.start : one.end;
				const geometry::Vec2i64& from = atStart ? one.end : one.start;
				const FoundationId		 partnerHost = walls[partner].wall->hostFoundation;
				return partnerHost != one.wall->hostFoundation &&
					   endWithinFlushReachOf(world_, frame_, end, one.halfThicknessMm, one.wall->hostFoundation, partnerHost) &&
					   bandsCloserThan(endCap(end, from, one.halfThicknessMm), bandOf(partner), clearance_);
			}

			const std::vector<SeamClosure>& closures() {
				if (!closures_) {
					closures_ = seamClosures(world_, piecesInReach(world_, frame_), SeamWalls::Every);
				}
				return *closures_;
			}

			// Where a seam closure joins the two, whichever of the walls at either of its ends they are.
			std::optional<geometry::Vec2d> closedAt(std::size_t first, std::size_t second) {
				if (!meetAtASeam(walls[first].wall->hostFoundation, walls[second].wall->hostFoundation)) {
					return std::nullopt;
				}
				const auto isAt = [](const WallSegment& wall, SegmentId id, VertexId end) {
					return wall.id == id || (end != kInvalidVertex && (wall.v0 == end || wall.v1 == end));
				};
				for (const SeamClosure& closure : closures()) {
					for (const auto& [one, other] : {std::pair{walls[first].wall, walls[second].wall}, std::pair{walls[second].wall, walls[first].wall}}) {
						if (closure.shape != SeamClosureShape::BackToBack && !closure.links.empty() && isAt(*one, closure.wall, closure.end) &&
							isAt(*other, closure.partner, closure.partnerEnd)) {
							return toDouble(closure.links.front().from);
						}
					}
				}
				return std::nullopt;
			}

			// Whether the free end of `wall` at its start, or at its end, may close a seam against any wall near it.
			bool closesAtASeam(std::size_t wall, bool atStart) {
				const auto key = std::pair{wall, atStart};
				const auto found = endsClosing_.find(key);
				if (found != endsClosing_.end()) {
					return found->second;
				}
				const auto	   partners = withinReachOf(wall, clearance_);
				const VertexId end = atStart ? walls[wall].wall->v0 : walls[wall].wall->v1;
				return endsClosing_[key] =
						   std::ranges::any_of(partners, [&](std::size_t partner) { return closesAtSeam(wall, atStart, partner); }) ||
						   std::ranges::any_of(closures(), [&](const SeamClosure& closure) { return closure.end == end || closure.partnerEnd == end; });
			}

			// Whether a free end of `wall` has its cap within `measuredMm` of the band of `other` without closing a seam.
			bool freeEndWithin(std::size_t wall, std::size_t other, std::int64_t measuredMm) {
				const JudgedWall&	  one = walls[wall];
				const geometry::Ring& band = bandOf(other);
				return (one.startFree && bandsCloserThan(endCap(one.start, one.end, one.halfThicknessMm), band, measuredMm) &&
						!closesAtASeam(wall, true)) ||
					   (one.endFree && bandsCloserThan(endCap(one.end, one.start, one.halfThicknessMm), band, measuredMm) &&
						!closesAtASeam(wall, false));
			}

			// Cells a few walls' clearance across, so a query looks at a handful of them.
			static constexpr std::int64_t kCellMm = 2000;
			template <typename Visit> static void forEachCell(const geometry::Vec2i64& start, const geometry::Vec2i64& end, std::int64_t grow, Visit visit) {
				const auto cell = [](std::int64_t mm) { return mm >= 0 ? mm / kCellMm : -((-mm + kCellMm - 1) / kCellMm); };
				const std::int64_t lowX = cell(std::min(start.x, end.x) - grow);
				const std::int64_t highX = cell(std::max(start.x, end.x) + grow);
				const std::int64_t lowY = cell(std::min(start.y, end.y) - grow);
				const std::int64_t highY = cell(std::max(start.y, end.y) + grow);
				for (std::int64_t x = lowX; x <= highX; ++x) {
					for (std::int64_t y = lowY; y <= highY; ++y) {
						visit(static_cast<std::int64_t>((static_cast<std::uint64_t>(x) << 32U) ^ (static_cast<std::uint64_t>(y) & 0xffffffffULL)));
					}
				}
			}

			const ConstructionWorld&							 world_;
			const world::Frame&									 frame_;
			const assets::ConstraintConfig&						 constraints_;
			std::int64_t										 clearance_;
			std::unordered_map<std::int64_t, std::vector<std::size_t>> cells_;
			std::vector<std::uint32_t>							 seen_;
			std::uint32_t										 stamp_ = 0;
			std::int64_t										 thickestHalfMm_ = 0;
			std::map<std::pair<std::size_t, std::size_t>, bool>	 near_;
			std::map<std::pair<std::size_t, std::size_t>, std::optional<geometry::Vec2d>> joints_;
			std::map<std::pair<std::size_t, bool>, bool>		 endsClosing_;
			std::map<std::pair<FoundationId, FoundationId>, bool> seams_;
			std::optional<std::vector<SeamClosure>>				  closures_;
		};

		std::optional<geometry::Ring> bandOf(const ConstructionWorld& world, const world::Frame& frame, const WallSegment& wall) {
			const std::optional<geometry::Vec2i64> start = vertexInFrame(frame, world, wall.v0);
			const std::optional<geometry::Vec2i64> end = vertexInFrame(frame, world, wall.v1);
			const assets::ThicknessPreset*		   preset =
				assets::ConstructionRegistry::Get().getThicknessPreset(wall.material, wall.thicknessPreset);
			if (!start || !end || preset == nullptr || preset->halfThicknessMm <= 0) {
				return std::nullopt;
			}
			return geometry::band(*start, *end, preset->halfThicknessMm);
		}

		// Whether `opening`, with the opening margin either side, comes over the stretch of its wall a seam closure
		// meets, in millimetres along the wall.
		bool openingMeetsSeamClosure(
			const ConstructionWorld&		world,
			const world::Frame&				frame,
			const std::vector<SeamClosure>& closures,
			const Opening&					opening,
			double							marginMeters
		) {
			const WallSegment*			  wall = world.getSegment(opening.segment);
			const assets::OpeningTypeDef* type = assets::ConstructionRegistry::Get().getOpeningType(opening.type);
			if (wall == nullptr || type == nullptr) {
				return false;
			}
			const geometry::Vec2i64 direction = world.getVertex(wall->v1)->millimeters - world.getVertex(wall->v0)->millimeters;
			const double			length = std::sqrt(geometry::dot(direction, direction).toDouble());
			const double			reach = (static_cast<double>(type->widthMeters) / 2.0 + marginMeters) * static_cast<double>(geometry::kMillimetersPerMeter);
			const double			centre = static_cast<double>(opening.t) * length;
			return std::ranges::any_of(closures, [&](const SeamClosure& closure) {
				const std::optional<std::pair<double, double>> stretch = seamClosureStretch(world, frame, closure, wall->id);
				return stretch.has_value() && centre - reach < stretch->second && centre + reach > stretch->first;
			});
		}

		// How far a corner or an edge taken into a larger outline is from where it stood: a merge puts one that touches
		// another on it, and rounds it.
		constexpr double kStoodMm = static_cast<double>(kFoundationTouchToleranceMm + kRoundingMm);

		using Outlines = std::vector<geometry::RegionPolygon>;

		// Whether `matches` holds for any ring of `outlines`.
		template <typename Matches>
		bool anyRing(const Outlines& outlines, const Matches& matches) {
			return std::ranges::any_of(outlines, [&matches](const geometry::RegionPolygon& outline) {
				return std::ranges::any_of(geometry::RegionRings(outline), matches);
			});
		}

		std::vector<std::size_t> edgesNear(const geometry::Ring& outline, const geometry::Vec2d& point) {
			std::vector<std::size_t> edges;
			for (std::size_t edge = 0; edge < outline.size(); ++edge) {
				const geometry::Vec2d on = nearestOnSegment(point, toDouble(outline[edge]), toDouble(outline[(edge + 1) % outline.size()]));
				if (geometry::length(on - point) <= kStoodMm) {
					edges.push_back(edge);
				}
			}
			return edges;
		}

		std::optional<std::size_t> cornerNear(const geometry::Ring& outline, const geometry::Vec2i64& point) {
			for (std::size_t corner = 0; corner < outline.size(); ++corner) {
				if (geometry::length(toDouble(outline[corner]) - toDouble(point)) <= kStoodMm) {
					return corner;
				}
			}
			return std::nullopt;
		}

		// Whether the edges from `corner` to `end` and to `other` run on together as far as the shorter goes.
		bool runsAlong(const geometry::Vec2i64& corner, const geometry::Vec2i64& end, const geometry::Vec2i64& other) {
			const auto within = [&corner](const geometry::Vec2i64& point, const geometry::Vec2i64& far) {
				return geometry::length(nearestOnSegment(toDouble(point), toDouble(corner), toDouble(far)) - toDouble(point)) <= kStoodMm;
			};
			return within(end, other) || within(other, end);
		}

		// Around the holes too.
		double perimeterMeters(const geometry::RegionRings& region) {
			double around = 0.0;
			for (const geometry::Ring& ring : region) {
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					around += lengthOf(ring[(corner + 1) % ring.size()] - ring[corner]);
				}
			}
			return around / static_cast<double>(geometry::kMillimetersPerMeter);
		}

		// Whether one of `stood` has the two corners `first` and `second` next to each other.
		bool spacingStood(const Outlines& stood, const geometry::Vec2i64& first, const geometry::Vec2i64& second) {
			return anyRing(stood, [&](const geometry::Ring& outline) {
				for (std::size_t corner = 0; corner < outline.size(); ++corner) {
					const geometry::Ring pair{outline[corner], outline[(corner + 1) % outline.size()]};
					const auto			 one = cornerNear(pair, first);
					const auto			 other = cornerNear(pair, second);
					if (one && other && *one != *other) {
						return true;
					}
				}
				return false;
			});
		}

		// Whether one of `stood` has the corner at `corner` whose sides run to `before` and `after`.
		bool angleStood(
			const Outlines&			 stood,
			const geometry::Vec2i64& before,
			const geometry::Vec2i64& corner,
			const geometry::Vec2i64& after
		) {
			return anyRing(stood, [&](const geometry::Ring& outline) {
				const std::optional<std::size_t> at = cornerNear(outline, corner);
				if (!at) {
					return false;
				}
				const geometry::Vec2i64& previous = outline[(*at + outline.size() - 1) % outline.size()];
				const geometry::Vec2i64& next = outline[(*at + 1) % outline.size()];
				return (runsAlong(corner, before, previous) && runsAlong(corner, after, next)) ||
					   (runsAlong(corner, before, next) && runsAlong(corner, after, previous));
			});
		}

		// Whether `first` and `second` are on two edges of one of `stood` that don't share a corner, on one of its rings or
		// on two, so that the gap between them is one it already had.
		bool gapStood(const Outlines& stood, const geometry::Vec2d& first, const geometry::Vec2d& second) {
			const auto acrossOneRing = [&](const geometry::Ring& outline) {
				const std::vector<std::size_t> own = edgesNear(outline, first);
				const std::vector<std::size_t> across = edgesNear(outline, second);
				return std::ranges::any_of(own, [&](std::size_t one) {
					return std::ranges::any_of(across, [&](std::size_t other) {
						const std::size_t apart = one > other ? one - other : other - one;
						return apart > 1 && apart + 1 < outline.size();
					});
				});
			};
			const auto betweenRings = [&](const geometry::RegionPolygon& outline) {
				const geometry::RegionRings rings(outline);
				for (std::size_t one = 0; one < rings.size(); ++one) {
					for (std::size_t other = 0; other < rings.size(); ++other) {
						if (one != other && !edgesNear(rings[one], first).empty() && !edgesNear(rings[other], second).empty()) {
							return true;
						}
					}
				}
				return false;
			};
			return anyRing(stood, acrossOneRing) || std::ranges::any_of(stood, betweenRings);
		}

		// Whether `hole` is, corner for corner, a hole of one of `stood`.
		bool holeStood(const Outlines& stood, const geometry::Ring& hole) {
			return std::ranges::any_of(stood, [&hole](const geometry::RegionPolygon& outline) {
				return std::ranges::any_of(outline.holes, [&hole](const geometry::Ring& before) {
					return before.size() == hole.size() && std::ranges::all_of(hole, [&before](const geometry::Vec2i64& corner) {
							   return cornerNear(before, corner).has_value();
						   });
				});
			});
		}

		// Two foundations with disjoint interiors must, everywhere, either touch
		// (snapped edge-to-edge) or keep at least `clearanceMm` apart; anything in
		// between is a sliver no colonist can path through. Their boundaries don't
		// cross (interiors are disjoint), so each gap narrows to a vertex of one
		// ring and is probed there, vertex-to-edge, both ways. Where they part from a touch is wedgeBetween's. `stood` is
		// the outline `a` had before, if any: what of it is still there is as near `b` as it was.
		bool foundationsTooClose(
			const geometry::RegionRings& a,
			const geometry::RegionRings& b,
			std::int64_t				 clearanceMm,
			const Outlines&				 stood
		) {
			const auto stoodThere = [&stood](const geometry::Vec2i64& vertex, const geometry::Vec2d& nearest, bool vertexOfFirst) {
				return anyRing(stood, [&](const geometry::Ring& outline) {
					return vertexOfFirst ? cornerNear(outline, vertex).has_value() : !edgesNear(outline, nearest).empty();
				});
			};
			// Judged per vertex, so touching in one place never excuses a sliver in
			// another: a vertex closer than clearance to the other ring is a violation
			// unless that vertex itself touches it. Where a shared run ends and one
			// edge angles away, the vertex at the end of the run is the touching one.
			auto sliverFrom = [&](const geometry::RegionRings& points, const geometry::RegionRings& edges, bool pointsOfFirst) {
				const auto closeTo = [&](const geometry::Vec2i64& p, const geometry::Ring& ring) {
					const std::size_t n = ring.size();
					for (std::size_t i = 0; i < n; ++i) {
						const geometry::Vec2i64& start = ring[i];
						const geometry::Vec2i64& end = ring[(i + 1) % n];
						if (geometry::closerThanToSegment(p, start, end, leastMeasuredMm(clearanceMm)) &&
							!stoodThere(p, nearestOnSegment(toDouble(p), toDouble(start), toDouble(end)), pointsOfFirst)) {
							return true;
						}
					}
					return false;
				};
				return std::ranges::any_of(points, [&](const geometry::Ring& corners) {
					return std::ranges::any_of(corners, [&](const geometry::Vec2i64& p) {
						return !geometry::vertexTouchesRegion(p, edges, kFoundationTouchToleranceMm) &&
							   std::ranges::any_of(edges, [&](const geometry::Ring& ring) { return closeTo(p, ring); });
					});
				});
			};
			return sliverFrom(a, b, true) || sliverFrom(b, a, false);
		}

		// The angle of the narrowest wedge of open ground between two foundations that touch, where their outlines part,
		// in degrees; nullopt where none is tighter than `leastDegrees`. Whether the two will be one makes no difference
		// to who can stand in it. A side of `first` that runs as one of `stood` did is as it was.
		std::optional<double>
		wedgeBetween(const geometry::RegionRings& first, const geometry::RegionRings& second, double leastDegrees, const Outlines& stood) {
			const auto stoodAlong = [&stood](const geometry::Vec2i64& point, const geometry::Vec2i64& far) {
				return anyRing(stood, [&](const geometry::Ring& outline) {
					return std::ranges::any_of(edgesNear(outline, toDouble(point)), [&](std::size_t edge) {
						return runsAlong(point, far, outline[edge]) || runsAlong(point, far, outline[(edge + 1) % outline.size()]);
					});
				});
			};
			// The edges of `region` leaving `point`, each to the corner it ends at.
			const auto leaving = [](const geometry::Vec2i64& point, const geometry::RegionRings& region) {
				std::vector<geometry::Vec2i64> ends;
				for (const geometry::Ring& ring : region) {
					for (std::size_t edge = 0; edge < ring.size(); ++edge) {
						const geometry::Vec2i64& start = ring[edge];
						const geometry::Vec2i64& end = ring[(edge + 1) % ring.size()];
						if (geometry::withinDistanceOfSegment(point, start, end, kFoundationTouchToleranceMm)) {
							for (const geometry::Vec2i64& far : {start, end}) {
								if (geometry::dot(far - point, far - point) >
									geometry::Int128::product(kFoundationTouchToleranceMm, kFoundationTouchToleranceMm)) {
									ends.push_back(far);
								}
							}
						}
					}
				}
				return ends;
			};
			std::optional<double> narrowest;
			const auto			  narrowAt = [&](const geometry::Vec2i64& point, const geometry::RegionRings& points, const geometry::RegionRings& other) {
				   const std::vector<geometry::Vec2i64> across = leaving(point, other);
				   if (across.empty()) {
					   return;
				   }
				   for (const geometry::Vec2i64& own : leaving(point, points)) {
					   for (const geometry::Vec2i64& theirs : across) {
						   // The two run on together where the shorter ends on the other.
						   if (geometry::withinDistanceOfSegment(own, point, theirs, kFoundationTouchToleranceMm) ||
							   geometry::withinDistanceOfSegment(theirs, point, own, kFoundationTouchToleranceMm)) {
							   continue;
						   }
						   const double angle = angleBetweenDegrees(own - point, theirs - point);
						   const double least = leastDegrees - cornerSlackDegrees(lengthOf(own - point), lengthOf(theirs - point));
						   if (angle < std::min(least, narrowest.value_or(least)) && !stoodAlong(point, &points == &first ? own : theirs)) {
							   narrowest = angle;
						   }
					   }
				   }
			};
			for (const auto& [points, other] : {std::pair{&first, &second}, std::pair{&second, &first}}) {
				for (const geometry::Ring& ring : *points) {
					for (const geometry::Vec2i64& point : ring) {
						narrowAt(point, *points, *other);
					}
				}
			}
			return narrowest;
		}

		// A stretch of an edge, in millimetres along it from its start (a point when the two are equal).
		struct EdgeStretch {
			double from = 0.0;
			double to = 0.0;
		};

		// Where `region` touches the edge from `start` to `end`: each edge of its lying along it (both ends within the touch
		// tolerance of its line) as the stretch they share, each corner of its on it, and each of the edge's ends on it, as a
		// point. A point at an end that stays on the cut's outline is the cut's own end, not a touch of the part, and is left out.
		std::vector<EdgeStretch> contactAlong(
			const geometry::RegionRings& region,
			const geometry::Vec2i64&	 start,
			const geometry::Vec2i64&	 end,
			bool						 startStays,
			bool						 endStays
		) {
			const double dx = static_cast<double>(end.x - start.x);
			const double dy = static_cast<double>(end.y - start.y);
			const double length = std::sqrt(dx * dx + dy * dy);
			if (length <= 0.0) {
				return {};
			}
			const double tolerance = static_cast<double>(kFoundationTouchToleranceMm);
			const auto	 along = [&](const geometry::Vec2i64& point) {
				  return (static_cast<double>(point.x - start.x) * dx + static_cast<double>(point.y - start.y) * dy) / length;
			};
			const auto offLine = [&](const geometry::Vec2i64& point) {
				return std::abs(static_cast<double>(point.y - start.y) * dx - static_cast<double>(point.x - start.x) * dy) / length;
			};
			std::vector<EdgeStretch> stretches;
			for (const geometry::Ring& ring : region) {
				const std::size_t corners = ring.size();
				for (std::size_t k = 0; k < corners; ++k) {
					const geometry::Vec2i64& from = ring[k];
					const geometry::Vec2i64& to = ring[(k + 1) % corners];
					if (offLine(from) <= tolerance && offLine(to) <= tolerance) {
						const double low = std::min(along(from), along(to));
						const double high = std::max(along(from), along(to));
						if (high >= 0.0 && low <= length) {
							stretches.push_back({std::max(low, 0.0), std::min(high, length)});
						}
					}
					if (geometry::withinDistanceOfSegment(from, start, end, kFoundationTouchToleranceMm)) {
						const double touching = std::clamp(along(from), 0.0, length);
						stretches.push_back({touching, touching});
					}
				}
			}
			for (const geometry::Vec2i64& point : {start, end}) {
				if (geometry::vertexTouchesRegion(point, region, kFoundationTouchToleranceMm)) {
					const double touching = point == start ? 0.0 : length;
					stretches.push_back({touching, touching});
				}
			}
			std::erase_if(stretches, [&](const EdgeStretch& stretch) {
				const bool point = stretch.to - stretch.from <= tolerance;
				return point && ((startStays && stretch.to <= tolerance) || (endStays && stretch.from >= length - tolerance));
			});
			return stretches;
		}

		// Whether `stretch` lies within `covering`, a union of stretches, up to the touch tolerance.
		bool coveredBy(const EdgeStretch& stretch, std::vector<EdgeStretch> covering) {
			const double tolerance = static_cast<double>(kFoundationTouchToleranceMm);
			std::sort(covering.begin(), covering.end(), [](const EdgeStretch& first, const EdgeStretch& second) {
				return first.from < second.from;
			});
			double reached = stretch.from;
			for (const EdgeStretch& part : covering) {
				if (part.to + tolerance < reached) {
					continue;
				}
				if (part.from - tolerance > reached) {
					return false;
				}
				reached = std::max(reached, part.to + tolerance);
				if (reached >= stretch.to) {
					return true;
				}
			}
			return false;
		}

		bool onOutlineOf(const geometry::RegionRings& region, const geometry::Vec2i64& point) {
			return std::ranges::any_of(region, [&point](const geometry::Ring& ring) { return geometry::pointOnOutline(ring, point); });
		}

		// Whether foundation outline `region`, outside `removal`'s target, touches the edge of the part being removed that
		// faces out of the target (the stretches of the piece's rings on the target's) anywhere `before`, the
		// foundation's outline as it stands when it is being changed, does not (null for a new foundation). Once that floor
		// is gone a foundation there would stand by open ground the clearance rule never judged; a touch it already had
		// may stay, or shrink.
		bool touchesRemovedPart(
			const geometry::RegionRings&   region,
			const geometry::RegionPolygon* before,
			const geometry::RegionRings&   piece,
			const geometry::RegionRings&   removalOutline,
			const geometry::RegionRings&   target
		) {
			for (const geometry::Ring& pieceRing : piece) {
				const std::size_t pieceCorners = pieceRing.size();
				for (std::size_t i = 0; i < pieceCorners; ++i) {
					const geometry::Vec2i64& start = pieceRing[i];
					const geometry::Vec2i64& end = pieceRing[(i + 1) % pieceCorners];
					const geometry::Vec2i64	 middle{(start.x + end.x) / 2, (start.y + end.y) / 2};
					if (!onOutlineOf(target, middle)) {
						continue; // a stretch of the cut chain, inside the target
					}
					const bool					   startStays = onOutlineOf(removalOutline, start);
					const bool					   endStays = onOutlineOf(removalOutline, end);
					const std::vector<EdgeStretch> now = contactAlong(region, start, end, startStays, endStays);
					const std::vector<EdgeStretch> had =
						before != nullptr ? contactAlong(*before, start, end, startStays, endStays) : std::vector<EdgeStretch>{};
					for (const EdgeStretch& stretch : now) {
						if (!coveredBy(stretch, had)) {
							return true;
						}
					}
				}
			}
			return false;
		}

		// `region` as rings without holes: split along an upright line through each hole.
		std::vector<geometry::Ring> withoutHoles(const geometry::RegionPolygon& region) {
			if (region.holes.empty()) {
				return {region.outer};
			}
			constexpr std::int64_t kBeyond = 1000;
			const std::int64_t	   left = std::ranges::min(region.outer, {}, &geometry::Vec2i64::x).x;
			const auto [lowest, highest] = std::ranges::minmax(region.outer, {}, &geometry::Vec2i64::y);
			const std::int64_t			split = std::llround(geometry::interiorPoint(region.holes.front()).x);
			std::vector<geometry::Ring> rings{region.outer};
			rings.insert(rings.end(), region.holes.begin(), region.holes.end());
			const geometry::Ring side{
				{left - kBeyond, lowest.y - kBeyond},
				{split, lowest.y - kBeyond},
				{split, highest.y + kBeyond},
				{left - kBeyond, highest.y + kBeyond}
			};
			std::vector<geometry::Ring> parts;
			for (const auto& halves : {geometry::regionOfFills({rings, {side}}, {}), geometry::regionOfFills({rings}, {{side}})}) {
				for (const geometry::RegionPolygon& half : halves) {
					const std::vector<geometry::Ring> nested = withoutHoles(half);
					parts.insert(parts.end(), nested.begin(), nested.end());
				}
			}
			return parts;
		}

		// A span meeting an opening's wall at a sine below this is never far: a shallow wedge trims a band much
		// further than a square one, so the cheap exit is not taken and the trial split decides.
		constexpr double kFarExitMinSine = 0.2;
		constexpr double kFarExitSlackMeters = 0.005;

		// The along-the-wall distance, in meters, from the edge of `opening` to `point`, which must lie on the opening's
		// wall; negative when the point is within the opening's own span.
		double gapToOpening(
			const ConstructionWorld& world, const world::Frame& frame, const Opening& opening, const geometry::Vec2i64& point, double halfWidthMeters
		) {
			const WallSegment*		wall = world.getSegment(opening.segment);
			const geometry::Vec2i64 start = *vertexInFrame(frame, world, wall->v0);
			const geometry::Vec2i64 along = *vertexInFrame(frame, world, wall->v1) - start;
			const double			lengthSquared = geometry::dot(along, along).toDouble();
			const double			lengthMeters = std::sqrt(lengthSquared) / static_cast<double>(geometry::kMillimetersPerMeter);
			const double			pointParam = geometry::dot(point - start, along).toDouble() / lengthSquared;
			return std::abs(pointParam - static_cast<double>(opening.t)) * lengthMeters - halfWidthMeters;
		}

		// An opening's clearance, in meters, from the trimmed band end at each end of its wall: the room it has left
		// there (its margin is the least that is wanted). Both are measured the way validateOpening measures them.
		struct EndClearances {
			double atStart = 0.0;
			double atEnd = 0.0;
		};
		EndClearances endClearances(const ConstructionWorld& world, const Opening& opening, double halfWidthMeters, double marginMeters) {
			const OpeningRange range = *openingRange(world, opening.segment, halfWidthMeters * 2.0, marginMeters);
			const double	   centre = static_cast<double>(opening.t) * range.lengthMeters;
			return EndClearances{
				.atStart = centre - halfWidthMeters - range.trimAtV0Meters,
				.atEnd = range.lengthMeters - centre - halfWidthMeters - range.trimAtV1Meters,
			};
		}

		// Whether the span's meeting with `opening`'s wall is too far from the opening for the junction's trim to reach it:
		// the meeting point's gap exceeds the margin plus the widest trim a wedge of these thicknesses can cut, which for an
		// angle phi between the span and the wall is (stem half + host half) / sin(phi). A span nearly along the wall, or
		// one that does not meet it at one point, is not far.
		bool openingFarFromSpan(
			const ConstructionWorld& world,
			const world::Frame&		 frame,
			const Opening&			 opening,
			double					 halfWidthMeters,
			const geometry::Vec2i64& spanStart,
			const geometry::Vec2i64& spanEnd,
			const WallContact&		 contact,
			std::int64_t			 stemHalfThicknessMm,
			double					 marginMeters
		) {
			if (contact.meeting != WallMeeting::Joined) {
				return false;
			}
			const WallSegment*		wall = world.getSegment(opening.segment);
			const Vertex*			wallStart = world.getVertex(wall->v0);
			const Vertex*			wallEnd = world.getVertex(wall->v1);
			const geometry::Vec2i64 spanAlong = spanEnd - spanStart;
			const geometry::Vec2i64 wallAlong = wallEnd->millimeters - wallStart->millimeters;
			const double			spanLength = std::sqrt(geometry::dot(spanAlong, spanAlong).toDouble());
			const double			wallLength = std::sqrt(geometry::dot(wallAlong, wallAlong).toDouble());
			const double			sine = std::abs(geometry::cross(spanAlong, wallAlong).toDouble()) / (spanLength * wallLength);
			if (!(sine >= kFarExitMinSine)) {
				return false;
			}
			const auto&					   registry = assets::ConstructionRegistry::Get();
			const assets::ThicknessPreset* hostPreset = registry.getThicknessPreset(wall->material, wall->thicknessPreset);
			const std::int64_t			   hostHalfMm = hostPreset != nullptr ? hostPreset->halfThicknessMm : stemHalfThicknessMm;
			const double halfThicknessesMeters =
				static_cast<double>(stemHalfThicknessMm + hostHalfMm) / static_cast<double>(geometry::kMillimetersPerMeter);
			const double trimBound = halfThicknessesMeters / sine + kFarExitSlackMeters;
			return gapToOpening(world, frame, opening, contact.meetingPoint, halfWidthMeters) >= marginMeters + trimBound;
		}

	} // namespace

	// A band corner inside-or-on the ring plus no band edge crossing a ring edge means the convex band lies
	// within the (possibly non-convex) ring: corners alone miss a band bulging over a concave notch, the
	// edge-cross check catches it. A band can span a hole from edge to edge with neither, so each hole is asked too.
	bool bandContainedInRing(
		const geometry::Vec2i64&	 start,
		const geometry::Vec2i64&	 end,
		std::int64_t				 halfThicknessMillimeters,
		const geometry::RegionRings& region
	) {
		const geometry::Ring band =
			halfThicknessMillimeters > 0 ? geometry::band(start, end, halfThicknessMillimeters) : geometry::Ring{start, end};
		for (const auto& corner : band) {
			if (geometry::pointInRegion(corner, region) == geometry::PointInPolygon::Outside) {
				return false;
			}
		}
		const std::size_t bandCorners = band.size();
		for (const geometry::Ring& ring : region) {
			const std::size_t ringCorners = ring.size();
			for (std::size_t i = 0; i < bandCorners; ++i) {
				const auto& edgeStart = band[i];
				const auto& edgeEnd = band[(i + 1) % bandCorners];
				for (std::size_t k = 0; k < ringCorners; ++k) {
					if (geometry::intersectSegments(edgeStart, edgeEnd, ring[k], ring[(k + 1) % ringCorners]).relation ==
						geometry::SegmentRelation::ProperCrossing) {
						return false;
					}
				}
			}
		}
		if (region.holes().empty()) {
			return true;
		}
		if (halfThicknessMillimeters <= 0) {
			return geometry::pointInRegion({(start.x + end.x) / 2, (start.y + end.y) / 2}, region) != geometry::PointInPolygon::Outside;
		}
		return std::ranges::none_of(region.holes(), [&band](const geometry::Ring& hole) {
			return geometry::ringsInteriorOverlap(band, geometry::Ring(hole.rbegin(), hole.rend()));
		});
	}

	bool holdsAfterSplit(const ValidationResult& result, double marginMeters) {
		const bool measuredAgainstMargin = result.code == ValidationCode::OpeningMarginTooSmall || result.code == ValidationCode::OpeningOverlap;
		return result.ok() || (measuredAgainstMargin && result.measuredValue >= leastMeasuredMeters(marginMeters) - kMarginToleranceMeters);
	}

	std::string validationReason(ValidationCode code) {
		switch (code) {
			case ValidationCode::Ok:
				return {};
			case ValidationCode::TooFewPoints:
				return "need at least 3 points";
			case ValidationCode::TooManyPoints:
				return "too many points";
			case ValidationCode::VerticesTooClose:
				return "points too close";
			case ValidationCode::AngleTooSharp:
				return "corner too tight";
			case ValidationCode::SelfIntersects:
				return "shape crosses itself";
			case ValidationCode::EdgeClearanceTooSmall:
				return "edges too close";
			case ValidationCode::AreaTooSmall:
				return "area too small";
			case ValidationCode::AreaTooLarge:
				return "area too large";
			case ValidationCode::HoleTooSmall:
				return "open ground inside too small";
			case ValidationCode::OverlapsExisting:
				return "overlaps another foundation";
			case ValidationCode::SegmentTooShort:
				return "wall too short";
			case ValidationCode::NotContainedInHostFoundation:
				return "wall off the foundation";
			case ValidationCode::WallsOverlap:
				return "walls overlap";
			case ValidationCode::WallClearanceTooSmall:
				return "walls too close";
			case ValidationCode::XCrossing:
				return "walls can't cross";
			case ValidationCode::WallTooShortToJoin:
				return "wall too short to join here";
			case ValidationCode::WallJoinsTooClose:
				return "too close to another join";
			case ValidationCode::WallEndTooClose:
				return "too close to the wall's end";
			case ValidationCode::OpeningSegmentInvalid:
				return "no wall here";
			case ValidationCode::OpeningTypeInvalid:
				return "unknown opening type";
			case ValidationCode::OpeningMaterialInvalid:
				return "unknown material";
			case ValidationCode::OpeningThicknessInvalid:
				return "unknown thickness";
			case ValidationCode::OpeningThickerThanWall:
				return "thicker than the wall";
			case ValidationCode::OpeningParamOutOfRange:
				return "off the wall";
			case ValidationCode::OpeningMarginTooSmall:
				return "too close to the end";
			case ValidationCode::OpeningWallTooShort:
				return "wall too short for opening";
			case ValidationCode::WallEndsOnOpening:
				return "an opening is in the way";
			case ValidationCode::MissesNeighboursWall:
				return "doesn't meet the neighbour's wall";
			case ValidationCode::OpeningOntoWall:
				return "opens onto a wall";
			case ValidationCode::MeetsPlacedItem:
				return "an item or its clearance is in the way";
			case ValidationCode::OpeningOverlap:
				return "openings overlap";
			case ValidationCode::TooCloseToFoundation:
				return "too close to another foundation";
			case ValidationCode::FoundationNotFound:
				return "no foundation";
			case ValidationCode::ModifyMaterialsDelivered:
				return "materials already delivered";
			case ValidationCode::ExtensionPending:
				return "finish the pending extension first";
			case ValidationCode::RemovalPending:
				return "finish the pending removal first";
			case ValidationCode::ItemInstalledThere:
				return "an item is installed there";
			case ValidationCode::ExtensionNotEditable:
				return "cancel the extension to reshape it";
			case ValidationCode::ModifyStartOffEdge:
				return "start on the foundation's edge";
			case ValidationCode::ModifyCrossesEdge:
				return "crosses the foundation's edge";
			case ValidationCode::ModifyAttachNearCorner:
				return "too close to the foundation's corner";
			case ValidationCode::ModifyNothingToAdd:
				return "nothing to add";
			case ValidationCode::ModifyNothingToRemove:
				return "nothing to remove";
			case ValidationCode::ModifyAttachAtTwoPoints:
				return "must attach to the foundation at two points";
			case ValidationCode::ModifyEndsOnAnotherEdge:
				return "must end on the edge it started on";
			case ValidationCode::ModifyLeavesTwoParts:
				return "would cut the foundation in two";
			case ValidationCode::ModifyTakesTwoParts:
				return "would take off two separate parts";
			case ValidationCode::ModifyAddFromInside:
				return "hold Ctrl to cut";
			case ValidationCode::ModifyCutFromOutside:
				return "must attach to the foundation from inside";
			case ValidationCode::BeingDemolished:
				return "being demolished";
			case ValidationCode::BeingRemoved:
				return "being removed";
			case ValidationCode::ClosesRoundGround:
				return "would close round open ground";
			case ValidationCode::TooFarFromStart:
				return "too far from where the building began";
			case ValidationCode::TooCloseToPole:
				return "the ground is unbuildable";
			case ValidationCode::JoinedAngleTooSharp:
				return "corner too tight once joined";
			case ValidationCode::JoinedEdgesTooClose:
				return "edges too close once joined";
			case ValidationCode::JoinedAreaTooLarge:
				return "area too large once joined";
		}
		return {};
	}

	std::vector<SegmentId> wallsOutsideOutline(const ConstructionWorld& world, FoundationId host, const world::PointRing& outline) {
		return wallsOutsideOutline(world, host, outline, {});
	}

	std::vector<SegmentId> wallsOutsideOutline(
		const ConstructionWorld& world, FoundationId host, const world::PointRing& outline, const std::vector<world::PointRing>& holes
	) {
		std::vector<SegmentId> walls;
		if (outline.empty()) {
			for (const WallSegment& wall : world.segments()) {
				if (wall.hostFoundation == host && world.getVertex(wall.v0) != nullptr && world.getVertex(wall.v1) != nullptr) {
					walls.push_back(wall.id);
				}
			}
			return walls;
		}
		const Foundation*					foundation = world.get(host);
		const world::Frame					frame = foundation != nullptr ? world.structureFrame(foundation->structure) : ringFrame(outline);
		const std::optional<geometry::Ring> outlineInFrame = inFrame(frame, outline);
		std::vector<geometry::Ring>			holesInFrame;
		for (const world::PointRing& hole : holes) {
			// A hole lies within its outline, which decides whether the frame reaches it.
			if (std::optional<geometry::Ring> ring = inFrame(frame, hole)) {
				holesInFrame.push_back(std::move(*ring));
			}
		}
		for (const WallSegment& wall : world.segments()) {
			if (wall.hostFoundation != host) {
				continue;
			}
			const Vertex* start = world.getVertex(wall.v0);
			const Vertex* end = world.getVertex(wall.v1);
			if (start == nullptr || end == nullptr) {
				continue;
			}
			const std::optional<geometry::Vec2i64> startInFrame = inFrame(frame, world, *start);
			const std::optional<geometry::Vec2i64> endInFrame = inFrame(frame, world, *end);
			if (!outlineInFrame || !startInFrame || !endInFrame ||
				!bandContainedInRing(*startInFrame, *endInFrame, halfThicknessMm(wall), {*outlineInFrame, holesInFrame})) {
				walls.push_back(wall.id);
			}
		}
		return walls;
	}

	ValidationResult
	ConstructionValidator::checkShape(const geometry::Ring& ring, bool closed, const std::vector<geometry::RegionPolygon>& stood) const {
		ValidationResult result = checkSpacing(ring, closed, stood);
		if (result.ok()) {
			result = checkAngles(ring, closed, stood);
		}
		if (result.ok()) {
			result = checkSimple(ring, closed);
		}
		if (result.ok()) {
			result = checkEdgeClearance(ring, closed, stood);
		}
		return result;
	}

	ValidationResult
	ConstructionValidator::checkSpacing(const geometry::Ring& ring, bool closed, const std::vector<geometry::RegionPolygon>& stood) const {
		const auto&		  c = *constraints_;
		const std::size_t n = ring.size();

		// Consecutive vertices, plus the closing pair when closed.
		const std::size_t spacingPairs = closed ? n : (n - 1);
		for (std::size_t i = 0; i < spacingPairs; ++i) {
			const std::size_t j = (i + 1) % n;
			if (shorterThan(ring[i], ring[j], c.minVertexSpacingMm) && !spacingStood(stood, ring[i], ring[j])) {
				return {ValidationCode::VerticesTooClose, i, j, lengthOf(ring[j] - ring[i]) / static_cast<double>(geometry::kMillimetersPerMeter)};
			}
		}
		return {};
	}

	ValidationResult
	ConstructionValidator::checkAngles(const geometry::Ring& ring, bool closed, const std::vector<geometry::RegionPolygon>& stood) const {
		const auto&		  c = *constraints_;
		const std::size_t n = ring.size();

		// Every interior vertex; when open, the endpoints have no corner so skip
		// them. When closed, wrap around.
		if (n >= 3) {
			const std::size_t first = closed ? 0 : 1;
			const std::size_t last = closed ? n : (n - 1);
			for (std::size_t i = first; i < last; ++i) {
				const auto&	 a = ring[(i + n - 1) % n];
				const auto&	 b = ring[i % n];
				const auto&	 c2 = ring[(i + 1) % n];
				const double angle = cornerAngleDegrees(a, b, c2);
				const double least = static_cast<double>(c.minCornerAngleDegrees) - cornerSlackDegrees(lengthOf(a - b), lengthOf(c2 - b));
				if (angle < least && !angleStood(stood, a, b, c2)) {
					return {ValidationCode::AngleTooSharp, i % n, 0, angle};
				}
			}
		}
		return {};
	}

	ValidationResult ConstructionValidator::checkSimple(const geometry::Ring& ring, bool closed) const {
		const std::size_t n = ring.size();

		// Any pair of non-adjacent edges that crosses. For the open chain the
		// closing edge is excluded; for the closed ring it is in.
		const std::size_t edgeCount = closed ? n : (n - 1);
		for (std::size_t i = 0; i < edgeCount; ++i) {
			const auto& a0 = ring[i];
			const auto& a1 = ring[(i + 1) % n];
			for (std::size_t k = i + 1; k < edgeCount; ++k) {
				const bool adjacent = (k == i + 1) || (closed && i == 0 && k == edgeCount - 1);
				if (adjacent) {
					continue;
				}
				const auto& b0 = ring[k];
				const auto& b1 = ring[(k + 1) % n];
				const auto	rel = geometry::intersectSegments(a0, a1, b0, b1).relation;
				if (rel != geometry::SegmentRelation::Disjoint) {
					return {ValidationCode::SelfIntersects, i, k, 0.0};
				}
			}
		}
		return {};
	}

	ValidationResult ConstructionValidator::checkEdgeClearance(
		const geometry::Ring&						ring,
		bool										closed,
		const std::vector<geometry::RegionPolygon>& stood
	) const {
		const auto&		  c = *constraints_;
		const std::size_t n = ring.size();
		const std::size_t edgeCount = closed ? n : (n - 1);

		// Non-adjacent edges must stay at least segmentClearance apart. Only
		// meaningful once the shape has at least 4 edges to have a non-adjacent
		// pair (closed: 4 vertices; open: 5 vertices, since the open chain has
		// edgeCount = n - 1 edges).
		if (edgeCount >= 4) {
			for (std::size_t i = 0; i < edgeCount; ++i) {
				const auto& a0 = ring[i];
				const auto& a1 = ring[(i + 1) % n];
				for (std::size_t k = i + 1; k < edgeCount; ++k) {
					const bool adjacent = (k == i + 1) || (closed && i == 0 && k == edgeCount - 1);
					if (adjacent) {
						continue;
					}
					const auto& b0 = ring[k];
					const auto& b1 = ring[(k + 1) % n];
					if (std::max(b0.x, b1.x) < std::min(a0.x, a1.x) - c.segmentClearanceMm || std::min(b0.x, b1.x) > std::max(a0.x, a1.x) + c.segmentClearanceMm ||
						std::max(b0.y, b1.y) < std::min(a0.y, a1.y) - c.segmentClearanceMm || std::min(b0.y, b1.y) > std::max(a0.y, a1.y) + c.segmentClearanceMm) {
						continue;
					}
					// Endpoint distance probes are enough at editor scale: check the
					// four segment-endpoint distances against the clearance.
					const auto closer = [&](const geometry::Vec2i64& point, const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
						return geometry::closerThanToSegment(point, start, end, leastMeasuredMm(c.segmentClearanceMm)) &&
							   !gapStood(stood, toDouble(point), nearestOnSegment(toDouble(point), toDouble(start), toDouble(end)));
					};
					if (closer(b0, a0, a1) || closer(b1, a0, a1) || closer(a0, b0, b1) || closer(a1, b0, b1)) {
						return {ValidationCode::EdgeClearanceTooSmall, i, k, 0.0};
					}
				}
			}
		}

		return {};
	}

	ValidationResult
	ConstructionValidator::checkRegionShape(const geometry::RegionRings& region, const std::vector<geometry::RegionPolygon>& stood) const {
		if (const ValidationResult outer = checkShape(region.outer(), /*closed=*/true, stood); !outer.ok()) {
			return outer;
		}
		for (const geometry::Ring& hole : region.holes()) {
			if (const ValidationResult shape = checkShape(hole, /*closed=*/true, stood); !shape.ok()) {
				return {shape.code, 0, 0, shape.measuredValue};
			}
		}
		const std::int64_t clearance = constraints_->segmentClearanceMm;
		const auto		   closeTo = [&](const geometry::Ring& points, const geometry::Ring& ring) {
			for (const geometry::Vec2i64& point : points) {
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					const geometry::Vec2i64& start = ring[edge];
					const geometry::Vec2i64& end = ring[(edge + 1) % ring.size()];
					if (geometry::closerThanToSegment(point, start, end, leastMeasuredMm(clearance)) &&
						!gapStood(stood, toDouble(point), nearestOnSegment(toDouble(point), toDouble(start), toDouble(end)))) {
						return true;
					}
				}
			}
			return false;
		};
		for (std::size_t one = 0; one < region.size(); ++one) {
			for (std::size_t other = one + 1; other < region.size(); ++other) {
				if (closeTo(region[one], region[other]) || closeTo(region[other], region[one])) {
					return {ValidationCode::EdgeClearanceTooSmall, 0, 0, 0.0};
				}
			}
		}
		for (const geometry::Ring& hole : region.holes()) {
			const double area = std::abs(geometry::signedAreaSquareMeters(hole));
			if (area < static_cast<double>(constraints_->minAreaSquareMeters) - areaSlackSquareMeters(perimeterMeters(hole)) &&
				!holeStood(stood, hole)) {
				return {ValidationCode::HoleTooSmall, 0, 0, area};
			}
		}
		return {};
	}

	ValidationResult
	ConstructionValidator::validatePoint(const geometry::Ring& points, geometry::Vec2i64 candidate) const {
		if (tooCloseToPole(frame_.point(candidate))) {
			return {ValidationCode::TooCloseToPole, points.size(), 0, 0.0};
		}
		if (points.empty()) {
			return {};
		}

		geometry::Ring chain = points;
		chain.push_back(candidate);

		const auto& c = *constraints_;
		if (static_cast<int>(chain.size()) > c.maxPoints) {
			return {ValidationCode::TooManyPoints, chain.size() - 1, 0, static_cast<double>(chain.size())};
		}

		return checkShape(chain, /*closed=*/false);
	}

	ValidationResult ConstructionValidator::validateRing(const geometry::Ring& ring, const std::string& material) const {
		if (ring.size() < 3) {
			return {ValidationCode::TooFewPoints, 0, 0, static_cast<double>(ring.size())};
		}
		if (static_cast<int>(ring.size()) > constraints_->maxPoints) {
			return {ValidationCode::TooManyPoints, ring.size() - 1, 0, static_cast<double>(ring.size())};
		}

		if (const ValidationResult pole = checkClearOfPole(ring); !pole.ok()) {
			return pole;
		}
		const ValidationResult own = checkOutline({ring, {}}, material, kInvalidFoundation);
		return own.ok() ? checkJoined(ring, material, kInvalidFoundation, ring) : own;
	}

	ValidationResult ConstructionValidator::checkClearOfPole(const geometry::Ring& points) const {
		// Corners are enough: the line between two of them passes nearer the pole by under 1 mm in 10 m, 10 mm in 64 m.
		for (std::size_t index = 0; index < points.size(); ++index) {
			if (tooCloseToPole(frame_.point(points[index]))) {
				return {ValidationCode::TooCloseToPole, index, 0, 0.0};
			}
		}
		return {};
	}

	std::vector<geometry::RegionPolygon>
	ConstructionValidator::outlinesWithout(const JoinedOutline& joined, const std::string& material, FoundationId replaces) const {
		std::vector<FoundationId> floors = joined.others;
		if (replaces != kInvalidFoundation) {
			floors.push_back(replaces);
		}
		std::vector<geometry::RegionPolygon> outlines;
		std::unordered_set<FoundationId>	 taken;
		for (const FoundationId floor : floors) {
			if (taken.contains(floor)) {
				continue;
			}
			std::optional<geometry::RegionPolygon> region = inFrame(frame_, *world_, *world_->get(floor));
			if (const FloorRemoval* removal = world_->getRemoval(world_->pendingRemovalOf(floor)); removal != nullptr) {
				const std::optional<RemovalInFrame> left = inFrame(frame_, *world_, *removal);
				region = left ? std::optional(left->outline) : std::nullopt;
			}
			if (!region) {
				continue;
			}
			JoinedOutline standing = world_->joinedOutline(frame_, *region, material, floor);
			taken.insert(standing.others.begin(), standing.others.end());
			outlines.push_back(std::move(standing.region));
		}
		return outlines;
	}

	ValidationResult ConstructionValidator::checkJoined(
		const geometry::RegionRings& region,
		const std::string&			 material,
		FoundationId				 replaces,
		const geometry::RegionRings& judged
	) const {
		if (!world_->withinReach(frame_, region, replaces)) {
			return {ValidationCode::TooFarFromStart, 0, 0, 0.0};
		}
		const JoinedOutline joined = world_->joinedOutline(frame_, region, material, replaces);
		const bool			closes = !joined.region.holes.empty() && region.holes().empty() &&
							std::ranges::all_of(joined.others, [this](FoundationId floor) { return world_->get(floor)->holes.empty(); });
		if (joined.noOneOutline || closes) {
			return {ValidationCode::ClosesRoundGround, 0, 0, 0.0};
		}
		if (!joined.withOthers) {
			return {};
		}
		ValidationResult shape = checkRegionShape(joined.region);
		if (!shape.ok()) {
			std::vector<geometry::RegionPolygon> stood = outlinesWithout(joined, material, replaces);
			stood.push_back(judged.copy());
			shape = checkRegionShape(joined.region, stood);
		}
		// The corners named would be the joined outline's, none the tool could point at.
		switch (shape.code) {
			case ValidationCode::Ok:
				break;
			case ValidationCode::AngleTooSharp:
				return {ValidationCode::JoinedAngleTooSharp, 0, 0, shape.measuredValue};
			case ValidationCode::EdgeClearanceTooSmall:
				return {ValidationCode::JoinedEdgesTooClose, 0, 0, shape.measuredValue};
			default:
				return {shape.code, 0, 0, shape.measuredValue};
		}
		const double area = geometry::regionAreaSquareMeters(joined.region);
		if (area > static_cast<double>(constraints_->maxAreaSquareMeters) + areaSlackSquareMeters(perimeterMeters(joined.region))) {
			return {ValidationCode::JoinedAreaTooLarge, 0, 0, area};
		}
		return {};
	}

	ValidationResult
	ConstructionValidator::checkOutline(geometry::RegionPolygon outline, const std::string& material, FoundationId ignore) const {
		const auto& c = *constraints_;

		std::vector<geometry::RegionPolygon> stood;
		if (const Foundation* changed = world_->get(ignore)) {
			if (std::optional<geometry::RegionPolygon> before = inFrame(frame_, *world_, *changed)) {
				stood.push_back(std::move(*before));
			}
		}
		const ValidationResult shape = checkRegionShape(outline, stood);
		if (!shape.ok()) {
			return shape;
		}

		// A drawn outline winds either way.
		geometry::ensureCounterClockwise(outline.outer);
		const double area = geometry::regionAreaSquareMeters(outline);
		const double slack = areaSlackSquareMeters(perimeterMeters(outline));
		if (area < static_cast<double>(c.minAreaSquareMeters) - slack) {
			return {ValidationCode::AreaTooSmall, 0, 0, area};
		}
		if (area > static_cast<double>(c.maxAreaSquareMeters) + slack) {
			return {ValidationCode::AreaTooLarge, 0, 0, area};
		}

		// Overlap and clearance against committed foundations. The world's commit
		// path re-checks overlap; doing it here gives the
		// same reject at draw time so the user never gets a click the commit refuses.
		for (const Foundation& other : world_->foundations()) {
			if (other.id == ignore) {
				continue;
			}
			const std::optional<geometry::RegionPolygon> otherRegion = inFrame(frame_, *world_, other);
			if (!otherRegion || gapBetweenBoxes(outline.outer, otherRegion->outer) > c.pathingClearanceMm) {
				continue;
			}
			if (sharesGround(outline, *otherRegion)) {
				return {ValidationCode::OverlapsExisting, 0, 0, 0.0};
			}
			if (foundationsTooClose(outline, *otherRegion, c.pathingClearanceMm, stood)) {
				const bool joins = other.material == material && geometry::regionsTouch(outline, *otherRegion, kFoundationTouchToleranceMm);
				return {joins ? ValidationCode::JoinedEdgesTooClose : ValidationCode::TooCloseToFoundation, 0, 0, 0.0};
			}
			if (const auto wedge = wedgeBetween(outline, *otherRegion, static_cast<double>(c.minCornerAngleDegrees), stood)) {
				return {ValidationCode::JoinedAngleTooSharp, 0, 0, *wedge};
			}
		}
		return checkClearOfRemovals(outline, ignore);
	}

	ValidationResult ConstructionValidator::checkClearOfRemovals(const geometry::RegionRings& region, FoundationId changing) const {
		const Foundation*							 edited = world_->get(changing);
		const std::optional<geometry::RegionPolygon> editedRegion = edited != nullptr ? inFrame(frame_, *world_, *edited) : std::nullopt;
		for (const FloorRemoval& removal : world_->removals()) {
			const Foundation* target = world_->get(removal.target);
			if (removal.target == changing || target == nullptr) {
				continue;
			}
			const std::optional<RemovalInFrame>			 removed = inFrame(frame_, *world_, removal);
			const std::optional<geometry::RegionPolygon> targetRegion = inFrame(frame_, *world_, *target);
			if (removed && targetRegion &&
				touchesRemovedPart(region, editedRegion ? &*editedRegion : nullptr, removed->piece, removed->outline, *targetRegion)) {
				return {ValidationCode::BeingRemoved, 0, 0, 0.0};
			}
		}
		return {};
	}

	// --- Foundation Modify ----------------------------------------------------

	bool ConstructionValidator::attachNearCorner(const geometry::Ring& ring, const geometry::Vec2i64& point) const {
		const geometry::Int128 onCorner = geometry::Int128::product(geometry::kChainAttachToleranceMm, geometry::kChainAttachToleranceMm);
		for (const geometry::Vec2i64& corner : ring) {
			const geometry::Vec2i64 offset = point - corner;
			const geometry::Int128	squared = geometry::dot(offset, offset);
			if (squared > onCorner && shorterThan(corner, point, constraints_->minVertexSpacingMm)) {
				return true;
			}
		}
		return false;
	}

	ValidationResult ConstructionValidator::validateModifyTarget(
		FoundationId				   targetId,
		bool						   subtract,
		const ecs::StructureBlueprint* targetBlueprint
	) const {
		const Foundation* target = world_->get(targetId);
		if (target == nullptr) {
			return {ValidationCode::FoundationNotFound, 0, 0, 0.0};
		}
		if (target->mergeTarget != kInvalidFoundation) {
			return {ValidationCode::ExtensionNotEditable, 0, 0, 0.0};
		}
		if (targetBlueprint != nullptr && targetBlueprint->demolishing) {
			return {ValidationCode::BeingDemolished, 0, 0, 0.0};
		}
		if (target->state == FoundationState::Built) {
			if (world_->pendingExtensionOf(targetId) != kInvalidFoundation) {
				return {ValidationCode::ExtensionPending, 0, 0, 0.0};
			}
			if (world_->pendingRemovalOf(targetId) != kInvalidRemoval) {
				return {ValidationCode::RemovalPending, 0, 0, 0.0};
			}
		} else if (!subtract && (targetBlueprint == nullptr || !targetBlueprint->shapeEditable())) {
			return {ValidationCode::ModifyMaterialsDelivered, 0, 0, 0.0};
		}
		return {};
	}

	ValidationResult
	ConstructionValidator::validateModifyPoint(FoundationId targetId, const geometry::Ring& pointsMm, geometry::Vec2i64 candidateMm) const {
		const Foundation*							 target = world_->get(targetId);
		const std::optional<geometry::RegionPolygon> targetRegion = target != nullptr ? inFrame(frame_, *world_, *target) : std::nullopt;
		if (!targetRegion) {
			return {ValidationCode::FoundationNotFound, 0, 0, 0.0};
		}
		const geometry::RegionRings		 targetRings(*targetRegion);
		const std::optional<std::size_t> landedOn = geometry::ringHolding(targetRings, candidateMm);
		if (pointsMm.empty()) {
			if (!landedOn) {
				return {ValidationCode::ModifyStartOffEdge, 0, 0, 0.0};
			}
			if (attachNearCorner(targetRings[*landedOn], candidateMm)) {
				return {ValidationCode::ModifyAttachNearCorner, 0, 0, 0.0};
			}
			return {};
		}

		geometry::Ring chain = pointsMm;
		chain.push_back(candidateMm);
		if (static_cast<int>(chain.size()) > constraints_->maxPoints) {
			return {ValidationCode::TooManyPoints, chain.size() - 1, 0, static_cast<double>(chain.size())};
		}
		const ValidationResult spacing = checkSpacing(chain, /*closed=*/false);
		if (!spacing.ok()) {
			return spacing;
		}
		// A chain back on its first point attaches at one point, which validateModify names. One that lands on another ring
		// than it started on runs on.
		const std::optional<std::size_t> startedOn = geometry::ringHolding(targetRings, pointsMm.front());
		if (landedOn && (!startedOn || landedOn == startedOn)) {
			if (attachNearCorner(targetRings[*landedOn], candidateMm)) {
				return {ValidationCode::ModifyAttachNearCorner, chain.size() - 1, 0, 0.0};
			}
			return {};
		}
		const ValidationResult simple = checkSimple(chain, /*closed=*/false);
		if (!simple.ok()) {
			return simple;
		}
		const geometry::ChainProgress progress = geometry::followChain(targetRings, chain);
		if (progress.status == geometry::ChainSpliceStatus::StartOffOutline) {
			return {ValidationCode::ModifyStartOffEdge, 0, 0, 0.0};
		}
		if (progress.status == geometry::ChainSpliceStatus::CrossesOutline) {
			return {ValidationCode::ModifyCrossesEdge, chain.size() - 1, 0, 0.0};
		}
		return progress.ok() ? ValidationResult{} : ValidationResult{ValidationCode::ModifyAttachAtTwoPoints, chain.size() - 1, 0, 0.0};
	}

	FoundationModifyResult ConstructionValidator::validateModify(
		FoundationId				   targetId,
		const geometry::Ring&		   chainMm,
		bool						   subtract,
		const ecs::StructureBlueprint* targetBlueprint
	) const {
		auto reject = [subtract](ValidationResult validation) {
			FoundationModifyResult result;
			result.validation = validation;
			result.subtract = subtract;
			return result;
		};
		auto rejectCode = [&reject](ValidationCode code) { return reject({code, 0, 0, 0.0}); };

		const ValidationResult state = validateModifyTarget(targetId, subtract, targetBlueprint);
		if (!state.ok()) {
			return reject(state);
		}
		if (chainMm.size() < 2) {
			return rejectCode(ValidationCode::ModifyAttachAtTwoPoints);
		}
		// A cut builds nothing.
		if (const ValidationResult pole = checkClearOfPole(chainMm); !subtract && !pole.ok()) {
			return reject(pole);
		}
		if (static_cast<int>(chainMm.size()) > constraints_->maxPoints) {
			return reject({ValidationCode::TooManyPoints, chainMm.size() - 1, 0, static_cast<double>(chainMm.size())});
		}

		const Foundation*							 target = world_->get(targetId);
		const std::optional<geometry::RegionPolygon> targetRegion = inFrame(frame_, *world_, *target);
		if (!targetRegion) {
			return rejectCode(ValidationCode::FoundationNotFound);
		}
		const geometry::RegionRings targetRings(*targetRegion);
		geometry::RegionSplice		splice = geometry::spliceChain(targetRings, chainMm);
		if (splice.status == geometry::ChainSpliceStatus::StartOffOutline) {
			return rejectCode(ValidationCode::ModifyStartOffEdge);
		}
		if (splice.status == geometry::ChainSpliceStatus::CrossesOutline) {
			return rejectCode(ValidationCode::ModifyCrossesEdge);
		}
		if (splice.status == geometry::ChainSpliceStatus::EndsOnAnotherRing) {
			return rejectCode(ValidationCode::ModifyEndsOnAnotherEdge);
		}
		const geometry::Ring& startedOn = targetRings[*geometry::ringHolding(targetRings, chainMm.front())];
		if (attachNearCorner(startedOn, chainMm.front()) || attachNearCorner(startedOn, chainMm.back())) {
			return rejectCode(ValidationCode::ModifyAttachNearCorner);
		}
		if (splice.status == geometry::ChainSpliceStatus::LiesOnOutline) {
			return rejectCode(subtract ? ValidationCode::ModifyNothingToRemove : ValidationCode::ModifyNothingToAdd);
		}
		if (splice.status == geometry::ChainSpliceStatus::LeavesTwoParts) {
			return rejectCode(ValidationCode::ModifyLeavesTwoParts);
		}
		if (splice.status == geometry::ChainSpliceStatus::TakesTwoParts) {
			return rejectCode(ValidationCode::ModifyTakesTwoParts);
		}
		if (!splice.ok()) {
			return rejectCode(ValidationCode::ModifyAttachAtTwoPoints);
		}
		if (!subtract && splice.side == geometry::ChainSide::Inside) {
			return rejectCode(ValidationCode::ModifyAddFromInside);
		}
		if (subtract && splice.side == geometry::ChainSide::Outside) {
			return rejectCode(ValidationCode::ModifyCutFromOutside);
		}

		// The booleans a hole brings in would lose a loop of the chain, which the outline shows without them.
		if (!targetRegion->holes.empty()) {
			if (const ValidationResult simple = checkSimple(chainMm, /*closed=*/false); !simple.ok()) {
				return reject(simple);
			}
		}

		// Fitted here once: what is checked and shown is what the commit places. A built floor's own outline only loses
		// ground, and a ring the chain left alone was fitted when it was drawn.
		if (!subtract || target->state != FoundationState::Built) {
			const auto fit = [&](geometry::Ring& ring) {
				if (std::ranges::find(targetRings, ring) == targetRings.end()) {
					ring = world_->fitted(frame_, std::move(ring), targetId);
				}
			};
			for (geometry::RegionPolygon* const part : {&splice.outline, &splice.piece}) {
				fit(part->outer);
				std::ranges::for_each(part->holes, fit);
			}
		}

		FoundationModifyResult result;
		result.subtract = subtract;
		result.validation = checkOutline(splice.outline, target->material, targetId);
		if (result.validation.ok()) {
			// What is added to a built foundation is one of its own until it is built.
			const bool extends = !subtract && target->state == FoundationState::Built;
			result.validation = extends ? checkJoined(splice.piece, target->material, kInvalidFoundation, splice.outline)
										: checkJoined(splice.outline, target->material, targetId, splice.outline);
		}
		if (!result.validation.ok()) {
			return reject(result.validation);
		}

		if (subtract && target->state == FoundationState::Built && items_ != nullptr) {
			const bool met = std::ranges::any_of(withoutHoles(splice.piece), [this](const geometry::Ring& part) {
				std::vector<glm::vec2> area;
				area.reserve(part.size());
				for (const geometry::Vec2i64& point : part) {
					const ::cedar::Vec2 meters = geometry::dequantize(point);
					area.emplace_back(meters.x, meters.y);
				}
				return itemMeetsArea(*items_, frame_, area);
			});
			if (met) {
				return rejectCode(ValidationCode::ItemInstalledThere);
			}
		}

		// The exact complement of a wall still on its host, so no wall is left outside the outline.
		if (subtract) {
			std::vector<world::PointRing> holes;
			for (const geometry::Ring& hole : splice.outline.holes) {
				holes.push_back(frame_.ring(hole));
			}
			result.takenWalls = wallsOutsideOutline(*world_, targetId, frame_.ring(splice.outline.outer), holes);
			for (const Opening& opening : world_->openings()) {
				if (std::find(result.takenWalls.begin(), result.takenWalls.end(), opening.segment) != result.takenWalls.end()) {
					result.takenOpenings.push_back(opening.id);
				}
			}
		}

		result.outline = std::move(splice.outline);
		result.piece = std::move(splice.piece);
		return result;
	}

	// --- Walls --------------------------------------------------------------

	bool ConstructionValidator::bandMeetsRemoval(
		const geometry::Vec2i64& a,
		const geometry::Vec2i64& b,
		std::int64_t			 halfThicknessMillimeters
	) const {
		const geometry::Ring band = halfThicknessMillimeters > 0 ? geometry::band(a, b, halfThicknessMillimeters) : geometry::Ring{a, b};
		return world_->removalMeeting(frame_.ring(band)) != kInvalidRemoval;
	}

	bool ConstructionValidator::bandContainedInFoundation(
		const geometry::Vec2i64& a,
		const geometry::Vec2i64& b,
		std::int64_t			 halfThicknessMillimeters,
		FoundationId			 host
	) const {
		if (host == kInvalidFoundation) {
			return true; // no host to contain the wall (freestanding, future tool)
		}
		const Foundation*							 f = world_->get(host);
		const std::optional<geometry::RegionPolygon> region = f != nullptr ? inFrame(frame_, *world_, *f) : std::nullopt;
		return region && bandContainedInRing(a, b, halfThicknessMillimeters, *region);
	}

	bool closesWallChain(const geometry::Ring& points, geometry::Vec2i64 candidate) {
		return points.size() >= kMinClosingWallChainPoints && candidate == points.front();
	}

	ValidationResult ConstructionValidator::validateWallPoint(
		const geometry::Ring&		   points,
		geometry::Vec2i64			   candidate,
		const assets::ThicknessPreset& thickness,
		FoundationId						   host
	) const {
		if (tooCloseToPole(frame_.point(candidate))) {
			return {ValidationCode::TooCloseToPole, points.size(), 0, 0.0};
		}
		// First point: no direction yet, so only the lower bound applies.
		if (points.empty()) {
			if (world_->removalAt(frame_.point(candidate)) != kInvalidRemoval) {
				return {ValidationCode::BeingRemoved, 0, 0, 0.0};
			}
			if (const ValidationResult onOpening = checkPointClearOfOpenings(candidate); !onOpening.ok()) {
				return {onOpening.code, 0, 0, onOpening.measuredValue};
			}
			return {};
		}

		const auto&				c = *constraints_;
		const geometry::Vec2i64 prev = points.back();
		const geometry::Vec2i64 cand = candidate;
		const std::size_t		candIndex = points.size();

		// Min segment length: the new segment prev->candidate.
		if (shorterThan(prev, cand, c.minSegmentLengthMm)) {
			return {ValidationCode::SegmentTooShort, candIndex, 0, lengthOf(cand - prev) / static_cast<double>(geometry::kMillimetersPerMeter)};
		}

		// Junction angle at the previous vertex, between the prior segment and the
		// new one. Only when there is a prior segment to turn off of.
		if (points.size() >= 2) {
			const geometry::Vec2i64 before = points[points.size() - 2];
			const double			angle = cornerAngleDegrees(before, prev, cand);
			if (tighterThanJunction(angle, c)) {
				return {ValidationCode::AngleTooSharp, points.size() - 1, 0, angle};
			}
		}

		// A closing segment also makes a corner at the first vertex, between it and
		// the chain's first segment.
		const bool closing = closesWallChain(points, candidate);
		if (closing) {
			const double angle = cornerAngleDegrees(prev, cand, points[1]);
			if (tighterThanJunction(angle, c)) {
				return {ValidationCode::AngleTooSharp, 0, 0, angle};
			}
		}

		// The chain stays simple: the new segment prev->candidate must not meet any
		// earlier segment of the chain, by the walls' one rule for meeting
		// (WallJoin.h). The last existing segment shares the prev vertex
		// (adjacent) and is exempt. A closing segment may join the first segment
		// at the first vertex, and nowhere else.
		for (std::size_t i = 0; i + 1 < points.size(); ++i) {
			const bool adjacent = (i + 1 == points.size() - 1); // shares the prev vertex
			if (adjacent) {
				continue;
			}
			const geometry::Vec2i64 e0 = points[i];
			const geometry::Vec2i64 e1 = points[i + 1];
			const WallContact		contact = meetWall(prev, cand, e0, e1);
			if (closing && i == 0 && contact.meeting == WallMeeting::Joined && contact.meetingPoint == e0) {
				continue;
			}
			if (contact.meeting != WallMeeting::Apart) {
				return {ValidationCode::SelfIntersects, candIndex, i, 0.0};
			}
		}

		// Host containment of the new segment's full-thickness footprint.
		if (!bandContainedInFoundation(prev, cand, thickness.halfThicknessMm, host)) {
			return {ValidationCode::NotContainedInHostFoundation, candIndex, 0, 0.0};
		}
		if (bandMeetsRemoval(prev, cand, thickness.halfThicknessMm)) {
			return {ValidationCode::BeingRemoved, candIndex, 0, 0.0};
		}

		// The segment prev->candidate must leave every opening it touches its clearance.
		if (const ValidationResult onOpening = checkSpanClearOfOpenings(points.back(), candidate, thickness, host); !onOpening.ok()) {
			return {onOpening.code, candIndex, 0, onOpening.measuredValue};
		}

		return {};
	}

	ValidationResult ConstructionValidator::validateWallSegment(
		geometry::Vec2i64			   a,
		geometry::Vec2i64			   b,
		const assets::ThicknessPreset& thickness,
		FoundationId						   host
	) const {
		if (const ValidationResult span = validateWallSpan(a, b, thickness, host); !span.ok()) {
			return span;
		}
		const geometry::Vec2i64		 start = a;
		const geometry::Vec2i64		 end = b;
		const std::vector<AddedWall> added{{.start = start, .end = end, .halfThicknessMm = thickness.halfThicknessMm, .host = host}};
		ConstructionWorld			 trial = *world_;
		if (!trial.commitSegment(frame_, start, end, thickness.material, thickness.name, host, trial.version()).ok()) {
			return {};
		}
		if (!checkWallClearance(trial, added).ok()) {
			return {ValidationCode::WallClearanceTooSmall, 0, 0, 0.0};
		}
		if (!nearAWallAcrossASeam(*world_, frame_, added, constraints_->minParallelClearanceMm)) {
			return {};
		}
		return judgeSeams(trial, added, std::nullopt).result;
	}

	ValidationResult ConstructionValidator::validateWallSpan(
		geometry::Vec2i64				 a,
		geometry::Vec2i64				 b,
		const assets::ThicknessPreset&	 thickness,
		FoundationId					 host
	) const {
		const auto&				c = *constraints_;

		if (const ValidationResult pole = checkClearOfPole({a, b}); !pole.ok()) {
			return pole;
		}

		if (shorterThan(a, b, c.minSegmentLengthMm)) {
			return {ValidationCode::SegmentTooShort, 0, 0, lengthOf(b - a) / static_cast<double>(geometry::kMillimetersPerMeter)};
		}

		// Host containment.
		if (!bandContainedInFoundation(a, b, thickness.halfThicknessMm, host)) {
			return {ValidationCode::NotContainedInHostFoundation, 0, 0, 0.0};
		}
		if (bandMeetsRemoval(a, b, thickness.halfThicknessMm)) {
			return {ValidationCode::BeingRemoved, 0, 0, 0.0};
		}

		// The candidate footprint, built once.
		const std::int64_t	 half = thickness.halfThicknessMm;
		const geometry::Ring candBand = half > 0 ? geometry::band(a, b, half) : geometry::Ring{a, b};

		const geometry::Vec2i64		   low{std::min(a.x, b.x), std::min(a.y, b.y)};
		const geometry::Vec2i64		   high{std::max(a.x, b.x), std::max(a.y, b.y)};
		const std::vector<WallContact> contacts = meetWalls(*world_, frame_, a, b);
		for (std::size_t index = 0; index < contacts.size(); ++index) {
			const WallSegment&				 s = world_->segments()[index];
			const std::optional<WallInFrame> sInFrame = inFrame(frame_, *world_, s);
			if (!sInFrame) {
				continue;
			}
			const geometry::Vec2i64& e0 = sInFrame->start;
			const geometry::Vec2i64& e1 = sInFrame->end;

			// X-crossing: centerlines cross by more than the join tolerance. Report
			// it even though ConstructionWorld also rejects it, so the tool can
			// colorize the reason (no X-crossings in v1; the snap turns these into
			// T-junctions).
			if (contacts[index].meeting == WallMeeting::Crossing) {
				return {ValidationCode::XCrossing, 0, 0, 0.0};
			}

			// Walls running along each other, exactly or within the join tolerance
			// at both ends of the run, overlap whatever their bands say.
			if (contacts[index].meeting == WallMeeting::Overlapping) {
				return {ValidationCode::WallsOverlap, 0, 0, 0.0};
			}

			// The existing wall's half-thickness lives only in config, so resolve it
			// from the registry (the production source of truth); an unresolved
			// preset degenerates to the centerline.
			std::int64_t						   otherHalf = 0;
			const assets::ThicknessPreset* preset =
				assets::ConstructionRegistry::Get().getThicknessPreset(s.material, s.thicknessPreset);
			if (preset != nullptr) {
				otherHalf = preset->halfThicknessMm;
			}

			// Joined walls meet at a junction (a shared end, or a T-junction the
			// commit splits into one) and are exempt from overlap and clearance:
			// their bands touch there by design. That holds only at the junction
			// angle, as at a chain's own corners: a shallower join would run along
			// the other wall's band. A split leaves both pieces of each wall inside
			// its foundation, or none is placed.
			if (contacts[index].meeting == WallMeeting::Joined) {
				const geometry::Vec2i64& joint = contacts[index].meetingPoint;
				if (const double angle = joinAngleDegrees(a, b, *sInFrame, e0, e1, joint); tighterThanJunction(angle, c)) {
					return {ValidationCode::AngleTooSharp, 0, 0, angle};
				}
				if (joint != e0 && joint != e1 &&
					(!bandContainedInFoundation(e0, joint, otherHalf, s.hostFoundation) ||
					 !bandContainedInFoundation(joint, e1, otherHalf, s.hostFoundation))) {
					return {ValidationCode::NotContainedInHostFoundation, 0, 0, 0.0};
				}
				if (joint != a && joint != b &&
					(!bandContainedInFoundation(a, joint, half, host) || !bandContainedInFoundation(joint, b, half, host))) {
					return {ValidationCode::NotContainedInHostFoundation, 0, 0, 0.0};
				}
				continue;
			}

			// Bands this far apart don't overlap.
			const std::int64_t reach = half + otherHalf;
			if (std::max(e0.x, e1.x) < low.x - reach || std::min(e0.x, e1.x) > high.x + reach || std::max(e0.y, e1.y) < low.y - reach ||
				std::min(e0.y, e1.y) > high.y + reach) {
				continue;
			}
			const geometry::Ring otherBand = otherHalf > 0 ? geometry::band(e0, e1, otherHalf) : geometry::Ring{e0, e1};
			if (bandsOverlap(candBand, otherBand)) {
				return {ValidationCode::WallsOverlap, 0, 0, 0.0};
			}
		}

		if (const ValidationCode room = checkRoomForJoins(a, b, thickness, contacts); room != ValidationCode::Ok) {
			return {room, 0, 0, 0.0};
		}
		return checkOpeningsKeepClearance(a, b, thickness, host, openingsNearSpan(a, b, thickness, contacts));
	}

	ValidationCode ConstructionValidator::checkRoomForJoins(
		const geometry::Vec2i64&		a,
		const geometry::Vec2i64&		b,
		const assets::ThicknessPreset&	thickness,
		const std::vector<WallContact>& contacts
	) const {
		const std::vector<WallSegment>& walls = world_->segments();
		std::vector<geometry::Vec2i64>	alongTheSpan{a, b};
		for (const WallContact& contact : contacts) {
			if (contact.meeting == WallMeeting::Joined) {
				alongTheSpan.push_back(contact.meetingPoint);
			}
		}
		if (alongTheSpan.size() == 2) {
			return ValidationCode::Ok;
		}

		// At the junction angle or more no corner or junction cuts a band back past the miter bound of the thickest wall
		// there, so only a wall shorter than two of those can run out, and the joins are resolved only where they leave
		// one. The thickest wall anywhere: one at the far end of a wall this span joins cuts that wall too.
		std::int64_t largestHalf = thickness.halfThicknessMm;
		for (const WallSegment& wall : walls) {
			largestHalf = std::max(largestHalf, halfThicknessMm(wall));
		}
		const auto			   longestCuts = static_cast<std::int64_t>(std::ceil(2.0 * geometry::kDefaultMiterLimit * static_cast<double>(largestHalf)));
		const geometry::Int128 longestCutsSquared = geometry::Int128::product(longestCuts, longestCuts);
		const auto			   mayRunOut = [&longestCutsSquared](const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
			return from != to && geometry::dot(to - from, to - from) <= longestCutsSquared;
		};
		std::ranges::sort(alongTheSpan, [&a, &b](const geometry::Vec2i64& left, const geometry::Vec2i64& right) {
			return geometry::dot(left - a, b - a) < geometry::dot(right - a, b - a);
		});
		alongTheSpan.erase(std::ranges::unique(alongTheSpan).begin(), alongTheSpan.end());
		std::vector<geometry::WallSegment> newPieces;
		bool							   worthTrying = false;
		for (std::size_t index = 0; index + 1 < alongTheSpan.size(); ++index) {
			newPieces.push_back({alongTheSpan[index], alongTheSpan[index + 1], thickness.halfThicknessMm});
			worthTrying = worthTrying || mayRunOut(alongTheSpan[index], alongTheSpan[index + 1]);
		}
		for (std::size_t index = 0; index < contacts.size() && !worthTrying; ++index) {
			if (contacts[index].meeting == WallMeeting::Joined) {
				const WallInFrame wall = *inFrame(frame_, *world_, walls[index]);
				worthTrying = mayRunOut(wall.start, contacts[index].meetingPoint) || mayRunOut(contacts[index].meetingPoint, wall.end);
			}
		}
		if (!worthTrying) {
			return ValidationCode::Ok;
		}

		switch (roomForJoins(*world_, frame_, newPieces, contacts)) {
			case JoinRoom::Enough:
				return ValidationCode::Ok;
			case JoinRoom::WallTooShort:
				return ValidationCode::WallTooShortToJoin;
			case JoinRoom::JoinsTooClose:
				return ValidationCode::WallJoinsTooClose;
			case JoinRoom::WallEndTooClose:
				return ValidationCode::WallEndTooClose;
		}
		return ValidationCode::Ok;
	}

	ClearanceVerdict ConstructionValidator::checkWallClearance(const ConstructionWorld& after, const std::vector<AddedWall>& added) const {
		return clearanceOf(after, added, /*acrossSeams=*/false);
	}

	ClearanceVerdict ConstructionValidator::checkClearanceAcrossSeams(const ConstructionWorld& after, const std::vector<AddedWall>& added) const {
		return clearanceOf(after, added, /*acrossSeams=*/true);
	}

	ClearanceVerdict ConstructionValidator::clearanceOf(const ConstructionWorld& after, const std::vector<AddedWall>& added, bool acrossSeams) const {
		const std::int64_t clearance = constraints_->minParallelClearanceMm;
		const auto&		   registry = assets::ConstructionRegistry::Get();
		ClearanceJudgement judgement(after, frame_, *constraints_);
		std::vector<JudgedWall>& walls = judgement.walls;
		// The walls the judgement can read: within reach of a wall within reach of an added wall (a free end of a
		// wall near an added one may close a seam against a wall near it). Found by each added wall's box grown that
		// far, so nothing is worked out for a wall farther off from every one of them.
		std::int64_t thickestHalf = 0;
		for (const auto& [name, material] : registry.getAllMaterials()) {
			for (const assets::ThicknessPreset& preset : material.wallThicknesses) {
				thickestHalf = std::max(thickestHalf, preset.halfThicknessMm);
			}
		}
		for (const AddedWall& wall : added) {
			thickestHalf = std::max(thickestHalf, wall.halfThicknessMm);
		}
		const std::int64_t reach = 2 * (clearance + 2 * thickestHalf);
		const auto		   withinReachOfAnAddedWall = [&added, reach](const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
			  return std::ranges::any_of(added, [&](const AddedWall& wall) {
				  return std::max(start.x, end.x) >= std::min(wall.start.x, wall.end.x) - reach &&
						 std::min(start.x, end.x) <= std::max(wall.start.x, wall.end.x) + reach &&
						 std::max(start.y, end.y) >= std::min(wall.start.y, wall.end.y) - reach &&
						 std::min(start.y, end.y) <= std::max(wall.start.y, wall.end.y) + reach;
			  });
		};
		const auto				 alongAdded = [&added](const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
			  return std::ranges::any_of(added, [&](const AddedWall& wall) {
				  return geometry::withinDistanceOfSegment(start, wall.start, wall.end, kWallJoinToleranceMm) &&
						 geometry::withinDistanceOfSegment(end, wall.start, wall.end, kWallJoinToleranceMm);
			  });
		};
		for (const WallSegment& segment : after.segments()) {
			const Vertex*						   start = after.getVertex(segment.v0);
			const Vertex*						   end = after.getVertex(segment.v1);
			const std::optional<WallInFrame>	   wall = inFrame(frame_, after, segment);
			if (!wall || !withinReachOfAnAddedWall(wall->start, wall->end)) {
				continue;
			}
			const assets::ThicknessPreset* preset = registry.getThicknessPreset(segment.material, segment.thicknessPreset);
			if (preset == nullptr || preset->halfThicknessMm <= 0) {
				continue;
			}
			walls.push_back({
				.wall = &segment,
				.start = wall->start,
				.end = wall->end,
				.lineDirection = wall->lineEnd - wall->lineStart,
				.halfThicknessMm = preset->halfThicknessMm,
				.startFree = start->segments.size() == 1,
				.endFree = end->segments.size() == 1,
				.added = alongAdded(wall->start, wall->end),
			});
		}
		// Every wall whose centre line comes within reach of an added wall's, so near enough to its band to matter.
		judgement.index();
		judgement.nearby.resize(walls.size());
		for (std::size_t first = 0; first < walls.size(); ++first) {
			if (walls[first].added) {
				judgement.nearby[first] = judgement.withinReachOf(first, clearance);
			}
		}
		// A wall joined to a piece of a wall split along its line is joined to the wall as drawn, every piece of it: the
		// split is where walls meet it, and judges nothing.
		const auto joinedAlongItsLine = [&after](const WallSegment& wall, const WallSegment& other) {
			for (const VertexId vertex : {wall.v0, wall.v1}) {
				for (const SegmentId id : after.getVertex(vertex)->segments) {
					const WallSegment* piece = after.getSegment(id);
					if (piece != nullptr && wall.structure == other.structure && piece->lineStart == other.lineStart && piece->lineEnd == other.lineEnd) {
						return true;
					}
				}
			}
			return false;
		};
		ClearanceVerdict verdict;
		for (std::size_t first = 0; first < walls.size(); ++first) {
			if (!walls[first].added) {
				continue;
			}
			for (const std::size_t second : judgement.nearby[first]) {
				const WallSegment& one = *walls[first].wall;
				const WallSegment& other = *walls[second].wall;
				const bool		   joined = joinedAlongItsLine(one, other) || joinedAlongItsLine(other, one);
				if ((walls[second].added && second < first) || joined ||
					judgement.meetAtASeam(one.hostFoundation, other.hostFoundation) != acrossSeams) {
					continue;
				}
				if (judgement.gap(first, second)) {
					verdict.gaps.emplace_back(one.id, other.id);
				}
			}
		}
		return verdict;
	}

	bool ConstructionValidator::reachesAcrossASeam(const std::vector<AddedWall>& walls) const {
		return nearAWallAcrossASeam(*world_, frame_, walls, constraints_->minParallelClearanceMm);
	}

	SeamVerdict ConstructionValidator::checkSeamClosures(
		const ConstructionWorld&	  after,
		const std::vector<AddedWall>& added,
		std::optional<AddedWall>	  openEnd
	) const {
		if (!nearAWallAcrossASeam(*world_, frame_, added, constraints_->minParallelClearanceMm)) {
			return {};
		}
		return judgeSeams(after, added, openEnd);
	}

	SeamVerdict ConstructionValidator::judgeSeams(
		const ConstructionWorld&	  after,
		const std::vector<AddedWall>& added,
		std::optional<AddedWall>	  openEnd
	) const {
		const std::int64_t clearance = constraints_->minParallelClearanceMm;
		if (!seamsBefore_) {
			seamsBefore_ = seamState(*world_, piecesInReach(*world_, frame_), SeamWalls::Every, clearance);
		}
		const SeamState seamsAfter = seamState(after, piecesInReach(after, frame_), SeamWalls::Every, clearance);

		// A pair after is one already unclosed before when each of its walls lies along a wall of a pair before:
		// a commit that splits a wall gives its pieces new ids.
		const auto line = [this](const ConstructionWorld& world,
								 SegmentId				  id) -> std::optional<std::pair<geometry::Vec2i64, geometry::Vec2i64>> {
			const WallSegment*					   wall = world.getSegment(id);
			const std::optional<geometry::Vec2i64> start = wall != nullptr ? vertexInFrame(frame_, world, wall->v0) : std::nullopt;
			const std::optional<geometry::Vec2i64> end = wall != nullptr ? vertexInFrame(frame_, world, wall->v1) : std::nullopt;
			if (!start || !end) {
				return std::nullopt;
			}
			return std::pair{*start, *end};
		};
		const auto liesAlong = [](const std::pair<geometry::Vec2i64, geometry::Vec2i64>& piece,
								  const std::pair<geometry::Vec2i64, geometry::Vec2i64>& whole) {
			return geometry::withinDistanceOfSegment(piece.first, whole.first, whole.second, kWallJoinToleranceMm) &&
				   geometry::withinDistanceOfSegment(piece.second, whole.first, whole.second, kWallJoinToleranceMm);
		};
		const auto unclosedBefore = [&](const std::pair<SegmentId, SegmentId>& pair) {
			const auto first = line(after, pair.first);
			const auto second = line(after, pair.second);
			if (!first || !second) {
				return false;
			}
			return std::ranges::any_of(seamsBefore_->unclosed, [&](const std::pair<SegmentId, SegmentId>& earlier) {
				const auto one = line(*world_, earlier.first);
				const auto other = line(*world_, earlier.second);
				return one && other &&
					   ((liesAlong(*first, *one) && liesAlong(*second, *other)) || (liesAlong(*first, *other) && liesAlong(*second, *one)));
			});
		};
		// Whether the gap is at the chain's open end: a wall of the pair ends there, and the other comes within the
		// clearance of that end, on a foundation whose outline the end is within a flush wall's reach of.
		const auto stillOpen = [&](const std::pair<SegmentId, SegmentId>& pair) {
			if (!openEnd) {
				return false;
			}
			const geometry::Ring cap = endCap(openEnd->end, openEnd->start, openEnd->halfThicknessMm);
			for (const auto& [own, other] : {pair, std::pair{pair.second, pair.first}}) {
				const auto		   ownLine = line(after, own);
				const WallSegment* otherWall = after.getSegment(other);
				if (!ownLine || otherWall == nullptr || (ownLine->first != openEnd->end && ownLine->second != openEnd->end)) {
					continue;
				}
				const std::optional<geometry::Ring> otherBand = bandOf(after, frame_, *otherWall);
				if (otherBand && bandsCloserThan(cap, *otherBand, clearance) &&
					endWithinFlushReachOf(after, frame_, openEnd->end, openEnd->halfThicknessMm, openEnd->host, otherWall->hostFoundation)) {
					return true;
				}
			}
			return false;
		};
		SeamVerdict verdict;
		// Two walls with a slot between them across the seam are as near as two on one foundation, whatever joins them at
		// its end.
		for (const auto& pair : checkClearanceAcrossSeams(after, added).gaps) {
			if (!unclosedBefore(pair) && !stillOpen(pair)) {
				verdict.result = {ValidationCode::WallClearanceTooSmall, 0, 0, 0.0};
				verdict.walls.push_back(pair.first);
				verdict.walls.push_back(pair.second);
			}
		}
		for (const auto& pair : seamsAfter.unclosed) {
			if (!unclosedBefore(pair) && !stillOpen(pair)) {
				verdict.result = {ValidationCode::MissesNeighboursWall, 0, 0, 0.0};
				verdict.walls.push_back(pair.first);
				verdict.walls.push_back(pair.second);
			}
		}
		if (!verdict.ok()) {
			return verdict;
		}
		// Only an opening on a wall a closure carries a stretch of (seamClosureStretch) can meet one: the closure's two
		// walls, and the walls at the corner an end to end or corner to corner closure closes on.
		std::unordered_set<SegmentId> carryingWalls;
		std::unordered_set<VertexId>  closedCorners;
		for (const SeamClosure& closure : seamsAfter.closures) {
			carryingWalls.insert(closure.wall);
			carryingWalls.insert(closure.partner);
			if (closure.shape == SeamClosureShape::EndToEnd || closure.shape == SeamClosureShape::CornerToCorner) {
				closedCorners.insert(closure.partnerEnd);
			}
			if (closure.shape == SeamClosureShape::CornerToCorner) {
				closedCorners.insert(closure.end);
			}
		}
		const double marginMeters = static_cast<double>(constraints_->openingMarginMeters);
		for (const Opening& opening : after.openings()) {
			const WallSegment* carrier = after.getSegment(opening.segment);
			if (carrier == nullptr ||
				(!carryingWalls.contains(carrier->id) && !closedCorners.contains(carrier->v0) && !closedCorners.contains(carrier->v1))) {
				continue;
			}
			const Opening* standing = world_->getOpening(opening.id);
			if (standing != nullptr && openingMeetsSeamClosure(*world_, frame_, seamsBefore_->closures, *standing, leastMeasuredMeters(marginMeters))) {
				continue;
			}
			for (const SeamClosure& closure : seamsAfter.closures) {
				if (openingMeetsSeamClosure(after, frame_, {closure}, opening, leastMeasuredMeters(marginMeters))) {
					verdict.result = {ValidationCode::WallEndsOnOpening, 0, 0, 0.0};
					verdict.walls.push_back(closure.wall);
					verdict.walls.push_back(closure.partner);
				}
			}
		}
		if (verdict.ok()) {
			std::vector<FoundationId> hosts;
			for (const AddedWall& wall : added) {
				if (std::ranges::find(hosts, wall.host) == hosts.end()) {
					hosts.push_back(wall.host);
				}
			}
			if (!after.joinsWhole(hosts) && world_->joinsWhole(hosts)) {
				verdict.result = {ValidationCode::MissesNeighboursWall, 0, 0, 0.0};
			}
		}
		return verdict;
	}

	// --- Openings -----------------------------------------------------------

	ValidationResult ConstructionValidator::checkPointClearOfOpenings(geometry::Vec2i64 joint) const {
		const SegmentId			landsOn = wallUnderEnd(*world_, frame_, joint);
		if (landsOn == kInvalidSegment) {
			return {};
		}
		const auto&	 registry = assets::ConstructionRegistry::Get();
		const double marginMeters = static_cast<double>(constraints_->openingMarginMeters);
		for (const Opening& opening : world_->openings()) {
			if (opening.segment != landsOn) {
				continue;
			}
			const assets::OpeningTypeDef* type = registry.getOpeningType(opening.type);
			const double				  halfWidthMeters = type != nullptr ? static_cast<double>(type->widthMeters) / 2.0 : 0.0;
			const double				  gap = gapToOpening(*world_, frame_, opening, joint, halfWidthMeters);
			if (gap < leastMeasuredMeters(marginMeters)) {
				return {ValidationCode::WallEndsOnOpening, 0, 0, gap};
			}
		}
		return {};
	}

	ValidationResult ConstructionValidator::checkSpanClearOfOpenings(
		geometry::Vec2i64 spanStart, geometry::Vec2i64 spanEnd, const assets::ThicknessPreset& thickness, FoundationId host
	) const {
		if (world_->openings().empty()) {
			return {};
		}
		const std::vector<WallContact> contacts = meetWalls(*world_, frame_, spanStart, spanEnd);
		const std::vector<OpeningId>   openings = openingsNearSpan(spanStart, spanEnd, thickness, contacts);
		if (openings.empty()) {
			return {};
		}
		// No room for the joins themselves: that is the reason, not the opening they happen near.
		if (const ValidationCode room = checkRoomForJoins(spanStart, spanEnd, thickness, contacts); room != ValidationCode::Ok) {
			return {room, 0, 0, 0.0};
		}
		return checkOpeningsKeepClearance(spanStart, spanEnd, thickness, host, openings);
	}

	std::vector<OpeningId> ConstructionValidator::openingsNearSpan(
		geometry::Vec2i64				spanStart,
		geometry::Vec2i64				spanEnd,
		const assets::ThicknessPreset&	thickness,
		const std::vector<WallContact>& contacts
	) const {
		// The openings whose host wall the span touches (an end on its interior, an end or a pass through one of its
		// vertices, or a run along it; a proper crossing is refused elsewhere), leaving out those too far from the
		// contact for the junction's trim to reach them.
		const auto&			   registry = assets::ConstructionRegistry::Get();
		const double		   marginMeters = static_cast<double>(constraints_->openingMarginMeters);
		std::vector<OpeningId> openings;
		for (const Opening& opening : world_->openings()) {
			// Contacts are in segments() order, which is ascending id.
			const auto contact = std::ranges::lower_bound(contacts, opening.segment, {}, &WallContact::wall);
			if (contact == contacts.end() || contact->wall != opening.segment || contact->meeting == WallMeeting::Apart ||
				contact->meeting == WallMeeting::Crossing) {
				continue;
			}
			const assets::OpeningTypeDef* type = registry.getOpeningType(opening.type);
			const double				  halfWidthMeters = type != nullptr ? static_cast<double>(type->widthMeters) / 2.0 : 0.0;
			if (!openingFarFromSpan(*world_, frame_, opening, halfWidthMeters, spanStart, spanEnd, *contact, thickness.halfThicknessMm, marginMeters)) {
				openings.push_back(opening.id);
			}
		}
		return openings;
	}

	ValidationResult ConstructionValidator::checkOpeningsKeepClearance(
		geometry::Vec2i64			   spanStart,
		geometry::Vec2i64			   spanEnd,
		const assets::ThicknessPreset& thickness,
		FoundationId				   host,
		const std::vector<OpeningId>&  openings
	) const {
		if (openings.empty()) {
			return {};
		}
		const auto&	 registry = assets::ConstructionRegistry::Get();
		const double marginMeters = static_cast<double>(constraints_->openingMarginMeters);

		// A refused commit means a hard topology rule the wall validators check on their own (the segment validator's
		// loops cover every commitSegment refusal; the point validator defers to the commit), so it is not an opening's.
		ConstructionWorld trial = *world_;
		if (!trial.commitSegment(frame_, spanStart, spanEnd, thickness.material, thickness.name, host, trial.version()).ok()) {
			return {};
		}
		const ConstructionValidator before(*constraints_, *world_, frame_);
		const ConstructionValidator after(*constraints_, trial, frame_);
		for (const OpeningId id : openings) {
			const Opening* standing = world_->getOpening(id);
			const Opening* rehosted = trial.getOpening(id);
			if (standing == nullptr || rehosted == nullptr) {
				continue;
			}
			// The check after the split first: it is the one that usually passes, and the one before does not depend on the span.
			const ValidationResult result =
				after.validateOpening(rehosted->segment, rehosted->t, rehosted->type, rehosted->material, rehosted->thicknessPreset, id);
			if (holdsAfterSplit(result, marginMeters)) {
				continue;
			}
			if (holdsAfterSplit(
					before.validateOpening(standing->segment, standing->t, standing->type, standing->material, standing->thicknessPreset, id), marginMeters
				)) {
				return {ValidationCode::WallEndsOnOpening, 0, 0, result.measuredValue};
			}
			// Already wrong where it stands, so not this wall's doing; but the new junction must not take any more of
			// its room. At each end of the piece it now sits on that the span touches, its clearance after must be at
			// least the margin, or, where it was already short of that, no less than it was; a new end, made by a split,
			// had no clearance before and takes the margin.
			const assets::OpeningTypeDef* type = registry.getOpeningType(standing->type);
			const double				  halfWidthMeters = type != nullptr ? static_cast<double>(type->widthMeters) / 2.0 : 0.0;
			const EndClearances			  afterClearances = endClearances(trial, *rehosted, halfWidthMeters, marginMeters);
			const EndClearances			  standingClearances = endClearances(*world_, *standing, halfWidthMeters, marginMeters);
			const WallSegment*				   oldWall = world_->getSegment(standing->segment);
			const WallSegment*				   newWall = trial.getSegment(rehosted->segment);
			const std::optional<geometry::Vec2i64> oldStart = vertexInFrame(frame_, *world_, oldWall->v0);
			const std::optional<geometry::Vec2i64> oldEnd = vertexInFrame(frame_, *world_, oldWall->v1);
			for (const bool atStart : {true, false}) {
				const geometry::Vec2i64 endPos = *vertexInFrame(frame_, trial, atStart ? newWall->v0 : newWall->v1);
				if (endPos != spanStart && endPos != spanEnd && !restsOnWallInterior(endPos, spanStart, spanEnd)) {
					continue;
				}
				double wanted = leastMeasuredMeters(marginMeters);
				if (endPos == oldStart) {
					wanted = std::min(wanted, standingClearances.atStart);
				} else if (endPos == oldEnd) {
					wanted = std::min(wanted, standingClearances.atEnd);
				}
				const double room = atStart ? afterClearances.atStart : afterClearances.atEnd;
				if (room < wanted - kMarginToleranceMeters) {
					return {ValidationCode::WallEndsOnOpening, 0, 0, room};
				}
			}
		}
		return {};
	}

	ValidationResult ConstructionValidator::validateNewOpening(
		SegmentId		   segment,
		float			   t,
		const std::string& type,
		const std::string& material,
		const std::string& thicknessPreset
	) const {
		const ValidationResult verdict = validateOpening(segment, t, type, material, thicknessPreset);
		if (!verdict.ok()) {
			return verdict;
		}
		const std::vector<FoundationId> host{world_->getSegment(segment)->hostFoundation};
		const std::set<FoundationId> near = world_->partnersTouching(host);
		if (near.size() < 2) {
			return {};
		}
		ConstructionWorld after = world_->excerpt(near);
		after.addOpening(segment, t, type, material, thicknessPreset);
		if (!after.joinsWhole(host) && world_->joinsWhole(host)) {
			return {ValidationCode::OpeningOntoWall, 0, 0, 0.0};
		}
		return {};
	}

	ValidationResult
	ConstructionValidator::validateOpening(
		SegmentId		   segment,
		float			   t,
		const std::string& type,
		const std::string& material,
		const std::string& thicknessPreset,
		OpeningId		   ignore
	) const {
		// 1. Segment exists and is a wall in this world.
		const WallSegment*				 wall = world_->getSegment(segment);
		const std::optional<WallInFrame> wallInFrame = wall != nullptr ? inFrame(frame_, *world_, *wall) : std::nullopt;
		if (!wallInFrame) {
			return {ValidationCode::OpeningSegmentInvalid, 0, 0, 0.0};
		}

		// 2. Type and material are known config entries. Width comes from the type.
		const auto&							  reg = assets::ConstructionRegistry::Get();
		const assets::OpeningTypeDef* typeDef = reg.getOpeningType(type);
		if (typeDef == nullptr) {
			return {ValidationCode::OpeningTypeInvalid, 0, 0, 0.0};
		}
		if (reg.getMaterial(material) == nullptr) {
			return {ValidationCode::OpeningMaterialInvalid, 0, 0, 0.0};
		}

		// The opening's own thickness is a known preset and no thicker than the wall. It is the wall's
		// answer, the same along its whole length, so it comes before where on the wall the opening sits.
		// Measured: the opening's thickness in meters.
		const assets::OpeningThickness* thickness = reg.getOpeningThickness(thicknessPreset);
		if (thickness == nullptr) {
			return {ValidationCode::OpeningThicknessInvalid, 0, 0, 0.0};
		}
		if (!openingFitsWall(*thickness, *wall)) {
			return {ValidationCode::OpeningThickerThanWall, 0, 0, static_cast<double>(thickness->thicknessMeters)};
		}

		// 3. t in [0,1].
		if (!(t >= 0.0F && t <= 1.0F)) {
			return {ValidationCode::OpeningParamOutOfRange, 0, 0, static_cast<double>(t)};
		}

		const double halfWidthM = static_cast<double>(typeDef->widthMeters) / 2.0;
		const double marginM = static_cast<double>(constraints_->openingMarginMeters);
		const std::optional<OpeningRange> range = openingRange(*world_, segment, typeDef->widthMeters, marginM);
		if (!range) {
			return {ValidationCode::OpeningSegmentInvalid, 0, 0, 0.0};
		}
		const double lengthM = range->lengthMeters;

		// 4. The trimmed band must be long enough to host width + 2*margin. Checked
		// before the end margins so a wall that cannot fit the opening anywhere
		// reports that, not a meaningless negative clearance. Measured: the trimmed
		// band's length in meters.
		if (!range->fits()) {
			return {ValidationCode::OpeningWallTooShort, 0, 0, lengthM - range->trimAtV0Meters - range->trimAtV1Meters};
		}

		// 5. End margins, from each trimmed band end. Measured: the clearance in
		// meters between the opening and the nearer trimmed end.
		const double clearV0 = t * lengthM - halfWidthM - range->trimAtV0Meters;
		const double clearV1 = (1.0 - t) * lengthM - halfWidthM - range->trimAtV1Meters;
		if (const double clear = std::min(clearV0, clearV1); clear < leastMeasuredMeters(marginM)) {
			return {ValidationCode::OpeningMarginTooSmall, 0, 0, clear};
		}

		// 6. No overlap with another opening already on the SAME segment. Two
		// openings conflict when the gap between their near edges is below the
		// inter-opening margin (reuse openingMargin). Compare in meters along the
		// centerline. Iterate openings() in stable insertion order (determinism).
		const double centerM = t * lengthM;
		for (const Opening& other : world_->openings()) {
			if (other.segment != segment || other.id == ignore) {
				continue;
			}
			const assets::OpeningTypeDef* otherType = reg.getOpeningType(other.type);
			const double otherHalfM = otherType != nullptr ? static_cast<double>(otherType->widthMeters) / 2.0 : 0.0;
			const double otherCenterM = static_cast<double>(other.t) * lengthM;
			const double gap = std::abs(centerM - otherCenterM) - halfWidthM - otherHalfM;
			if (gap < leastMeasuredMeters(marginM)) {
				return {ValidationCode::OpeningOverlap, 0, 0, gap};
			}
		}

		// 7. Clear of where a neighbour's wall closes a seam against this one. A closure meets a wall only where a
		// wall across the seam comes within the clearance of it.
		const Opening placed{.segment = segment, .t = t, .type = type};
		const assets::ThicknessPreset* wallPreset = reg.getThicknessPreset(wall->material, wall->thicknessPreset);
		const AddedWall				   standing{
						   .start = wallInFrame->start,
						   .end = wallInFrame->end,
						   .halfThicknessMm = wallPreset != nullptr ? wallPreset->halfThicknessMm : 0,
						   .host = wall->hostFoundation,
		   };
		if (nearAWallAcrossASeam(*world_, frame_, {standing}, constraints_->minParallelClearanceMm) &&
			openingMeetsSeamClosure(*world_, frame_, seamClosures(*world_, piecesInReach(*world_, frame_), SeamWalls::Every), placed, leastMeasuredMeters(marginM))) {
			return {ValidationCode::OpeningOntoWall, 0, 0, 0.0};
		}

		return {};
	}

} // namespace construction
