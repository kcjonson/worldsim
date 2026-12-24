// Built floors that touch become one floor, and the walls on them one graph (ConstructionWorld::mergeTouching). The walls
// that meet across the old line are the ones SeamClosure.h closes there while the floors are two: each closure is made
// real, by walls that share a corner, and with the floors one there is no seam left to close.

#include "ConstructionValidator.h"
#include "ConstructionWorld.h"

#include "FloorShape.h"
#include "OpeningGeometry.h"
#include "SeamClosure.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"
#include "WallJoin.h"

#include <boolean/RingBoolean.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <set>
#include <tuple>
#include <utility>

namespace construction {

	namespace {

		using geometry::Vec2d;
		using geometry::Vec2i64;

		Vec2d asDouble(const Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		double dotOf(const Vec2d& first, const Vec2d& second) {
			return first.x * second.x + first.y * second.y;
		}

		double crossOf(const Vec2d& first, const Vec2d& second) {
			return first.x * second.y - first.y * second.x;
		}

		double distanceBetween(const Vec2i64& from, const Vec2i64& to) {
			const Vec2d run = world::differenceMillimeters(from, to);
			return std::hypot(run.x, run.y);
		}

		// The infinite line through a wall, for measuring along it in millimetres.
		struct Line {
			Vec2i64 origin;
			Vec2d	way{1.0, 0.0};

			Line(const Vec2i64& from, const Vec2i64& to)
				: origin(from) {
				const Vec2d	 run = world::differenceMillimeters(from, to);
				const double length = std::hypot(run.x, run.y);
				way = {run.x / length, run.y / length};
			}

			[[nodiscard]] double  along(const Vec2i64& point) const { return dotOf(world::differenceMillimeters(origin, point), way); }
			[[nodiscard]] double  off(const Vec2i64& point) const { return std::abs(crossOf(way, world::differenceMillimeters(origin, point))); }
			[[nodiscard]] Vec2i64 at(double distance) const { return world::rounded(origin, {way.x * distance, way.y * distance}); }

			// Where the line through `from` and `to` crosses this one, measured along this one; nullopt when the two
			// are parallel but for the millimetres their ends were rounded to.
			[[nodiscard]] std::optional<double> crossing(const Vec2i64& from, const Vec2i64& to) const {
				constexpr double kLeastSine = 0.001;
				const Line		 other(from, to);
				const double	 sine = crossOf(way, other.way);
				if (std::abs(sine) < kLeastSine) {
					return std::nullopt;
				}
				return crossOf(world::differenceMillimeters(origin, other.origin), other.way) / sine;
			}
		};

		// How far apart two walls' joins on a third must be to leave some of it between them.
		double joinRoom(std::int64_t half, std::int64_t otherHalf) {
			return static_cast<double>(half + otherHalf + snap_guides::kFlushInsetSafetyMm);
		}

		// How far a corner strays from a straight run for the rounding of a merge or a move, and is put aside to mend it.
		constexpr std::int64_t kRoundingMm = 2;

		// Every step of a whole millimetre or two each way, the shortest first: how far a point is put aside for what the
		// rounding of a move or a merge did to it.
		const std::vector<Vec2i64>& smallSteps() {
			static const std::vector<Vec2i64> steps = [] {
				std::vector<Vec2i64> every;
				for (std::int64_t x = -kRoundingMm; x <= kRoundingMm; ++x) {
					for (std::int64_t y = -kRoundingMm; y <= kRoundingMm; ++y) {
						every.push_back({x, y});
					}
				}
				std::ranges::stable_sort(every, {}, [](const Vec2i64& step) { return step.x * step.x + step.y * step.y; });
				return every;
			}();
			return steps;
		}

		// `point`, or the place nearest it within a small step, where `holds`.
		template <typename Holds>
		std::optional<Vec2i64> besideWhere(const Vec2i64& point, const Holds& holds) {
			for (const Vec2i64& step : smallSteps()) {
				if (holds(point + step)) {
					return point + step;
				}
			}
			return std::nullopt;
		}

		// Two outlines that touch, given each other's corners along the line they share: a corner of `ring` within the touch
		// tolerance of one of `other` is put on it, and one that near an edge of `other` becomes a corner of `other` too, moved
		// out to that edge if it was inside `other`: a wall flush with the edge needs all the ground there is.
		// Two structures' floors were rounded in different numbers, so the line they share is one to a millimetre or two.
		void weld(geometry::Ring& ring, geometry::Ring& other) {
			const auto near = [](const Vec2i64& first, const Vec2i64& second) {
				return geometry::dot(first - second, first - second) <=
					   geometry::Int128::product(kFoundationTouchToleranceMm, kFoundationTouchToleranceMm);
			};
			for (Vec2i64& corner : ring) {
				if (const auto on = std::ranges::find_if(other, [&](const Vec2i64& point) { return near(corner, point); }); on != other.end()) {
					corner = *on;
				}
			}
			ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
			while (ring.size() > 1 && ring.front() == ring.back()) {
				ring.pop_back();
			}
			const auto cornersOnto = [&](geometry::Ring& points, geometry::Ring& edges) {
				geometry::Ring			   result;
				const std::vector<Vec2i64> before(edges.begin(), edges.end());
				for (std::size_t edge = 0; edge < edges.size(); ++edge) {
					const Vec2i64& start = edges[edge];
					const Vec2i64& end = edges[(edge + 1) % edges.size()];
					result.push_back(start);
					std::vector<Vec2i64> onEdge;
					for (Vec2i64& point : points) {
						if (!near(point, start) && !near(point, end) &&
							geometry::withinDistanceOfSegment(point, start, end, kFoundationTouchToleranceMm)) {
							const auto outside = [&before](const Vec2i64& place) {
								return geometry::pointInPolygon(place, before) != geometry::PointInPolygon::Inside;
							};
							if (!outside(point)) {
								const Line line(start, end);
								point = besideWhere(line.at(line.along(point)), outside).value_or(point);
							}
							onEdge.push_back(point);
						}
					}
					std::ranges::sort(onEdge, [&](const Vec2i64& first, const Vec2i64& second) {
						return geometry::dot(first - start, end - start) < geometry::dot(second - start, end - start);
					});
					result.insert(result.end(), onEdge.begin(), onEdge.end());
				}
				edges = std::move(result);
			};
			cornersOnto(ring, other);
			cornersOnto(other, ring);
		}

		// `ring` (counter-clockwise) without the corners two floors had at the ends of the line they shared, where the outline
		// now runs straight on but for the rounding of their corners. One that stands out from the straight goes only if the
		// outline without it still `holds` what is on the floor: a wall flush there has kFlushInsetSafetyMm to spare at most.
		template <typename Holds>
		geometry::Ring withoutStraightCorners(const geometry::Ring& ring, const Holds& holds) {
			const auto without = [&ring](const std::vector<std::size_t>& corners) {
				geometry::Ring result;
				for (const std::size_t corner : corners) {
					result.push_back(ring[corner]);
				}
				return result;
			};
			const std::size_t	   count = ring.size();
			std::vector<std::size_t> kept(count);
			std::iota(kept.begin(), kept.end(), std::size_t{0});
			for (std::size_t corner = 0; corner < kept.size() && kept.size() > 3;) {
				const std::size_t before = kept[(corner + kept.size() - 1) % kept.size()];
				const std::size_t after = kept[(corner + 1) % kept.size()];
				bool			  straight = true;
				bool			  outward = false;
				// Every corner taken out along this run so far, so that they don't add up.
				for (std::size_t between = (before + 1) % count; straight && between != after; between = (between + 1) % count) {
					outward = outward || geometry::orientation(ring[before], ring[between], ring[after]) == geometry::Orientation::CounterClockwise;
					straight = geometry::withinDistanceOfSegment(ring[between], ring[before], ring[after], kRoundingMm);
				}
				std::vector<std::size_t> fewer = kept;
				fewer.erase(fewer.begin() + static_cast<std::ptrdiff_t>(corner));
				if (straight && (!outward || holds(without(fewer)))) {
					kept = std::move(fewer);
				} else {
					++corner;
				}
			}
			return without(kept);
		}

		// The corners of `floor` a union took out for standing under a millimetre out from the straight, which would add up
		// over one merge after another.
		void putBackCorners(geometry::Ring& outline, const geometry::Ring& floor) {
			for (const Vec2i64& corner : floor) {
				for (std::size_t edge = 0; edge < outline.size(); ++edge) {
					const Vec2i64& start = outline[edge];
					const Vec2i64& end = outline[(edge + 1) % outline.size()];
					if (corner == start || corner == end) {
						break;
					}
					if (geometry::withinDistanceOfSegment(corner, start, end, geometry::kBooleanSimplifyEpsMm) &&
						geometry::orientation(start, corner, end) == geometry::Orientation::CounterClockwise) {
						outline.insert(outline.begin() + static_cast<std::ptrdiff_t>(edge) + 1, corner);
						break;
					}
				}
			}
		}

		// The one outline of two that touch, with every corner either had on it.
		geometry::BooleanResult unionOfWelded(const geometry::Ring& floor, const geometry::Ring& added) {
			geometry::Ring first = added;
			geometry::Ring second = floor;
			weld(first, second);
			geometry::BooleanResult merged = geometry::unionRings(second, first);
			if (merged.ok()) {
				putBackCorners(merged.ring, first);
				putBackCorners(merged.ring, second);
			}
			return merged;
		}

	} // namespace

	bool sharesGround(const geometry::Ring& ring, const geometry::Ring& other) {
		if (!geometry::ringsInteriorOverlap(ring, other)) {
			return false;
		}
		geometry::Ring first = ring;
		geometry::Ring second = other;
		weld(first, second);
		return geometry::ringsInteriorOverlap(first, second);
	}

	geometry::BooleanResult ConstructionWorld::unionOfTouching(const geometry::Ring& floor, const geometry::Ring& added) {
		geometry::BooleanResult merged = unionOfWelded(floor, added);
		if (merged.ok()) {
			merged.ring = withoutStraightCorners(merged.ring, [](const geometry::Ring&) { return true; });
		}
		return merged;
	}

	// The joining of the walls of two floors about to be one. Works on the store's own graph, in one structure's numbers.
	class ConstructionWorld::WallJoiner {
	  public:
		WallJoiner(ConstructionWorld& world, const ComingDown& comingDown, Merged& changes, geometry::Ring outline)
			: outline(std::move(outline)),
			  world(world),
			  comingDown(comingDown),
			  changes(changes) {}

		// Makes every closure between a wall on `into` and one on `from` real.
		void join(FoundationId into, FoundationId from) {
			const StructureId structure = world.find(into)->structure;
			std::set<std::tuple<SegmentId, SegmentId, VertexId>> done;
			// Each round takes at least a free end or a stretch of wall away, or marks its pair done.
			while (true) {
				const StructureGroup* group = world.structureOfFoundation(into);
				const std::vector<SeamClosure> closures = seamClosures(world, *group, SeamWalls::Every);
				const SeamClosure*	 next = nullptr;
				for (const SeamClosure& closure : closures) {
					const FoundationId host = world.getSegment(closure.wall)->hostFoundation;
					const FoundationId partnerHost = world.getSegment(closure.partner)->hostFoundation;
					const bool		   between = (host == into && partnerHost == from) || (host == from && partnerHost == into);
					if (!between || done.contains({closure.wall, closure.partner, closure.end})) {
						continue;
					}
					// Walls side by side first, so that no end is joined to a wall about to go.
					if (next == nullptr || (closure.shape == SeamClosureShape::BackToBack && next->shape != SeamClosureShape::BackToBack)) {
						next = &closure;
					}
				}
				if (next == nullptr) {
					return;
				}
				done.insert({next->wall, next->partner, next->end});
				switch (next->shape) {
					case SeamClosureShape::BackToBack:
						makeOneOf(next->wall, next->partner, into);
						break;
					case SeamClosureShape::EndToWallSide:
						runOnto(next->end, run(next->partner));
						break;
					case SeamClosureShape::EndToEnd:
						joinEnds(next->end, next->partnerEnd, structure);
						break;
					case SeamClosureShape::CornerToCorner:
						link(next->end, next->partnerEnd, next->wall);
						break;
				}
				world.piecesChanged();
			}
		}

		// One wall where two run on in one line from a corner a merge made: the ends such a wall was drawn to have nothing
		// else at them. Both must be built, or neither, so it is tried again as walls are finished.
		void straighten() {
			std::vector<VertexId> joints;
			for (Vertex& vertex : world.vertices_) {
				if (vertex.madeByMerge) {
					joints.push_back(vertex.id);
				}
			}
			for (const VertexId joint : joints) {
				straightenAt(joint);
			}
		}

	  private:
		// The walls that run on from one another in a line, on one floor, and their vertices, in order along `line`.
		struct Run {
			Line									 line;
			std::vector<std::pair<double, VertexId>> vertices;
			std::vector<SegmentId>					 walls;
			std::int64_t							 half = 0;

			[[nodiscard]] double low() const { return vertices.front().first; }
			[[nodiscard]] double high() const { return vertices.back().first; }
		};

		[[nodiscard]] const Vec2i64& positionOf(VertexId vertex) const { return world.getVertex(vertex)->millimeters; }

		[[nodiscard]] double lengthOf(const WallSegment& wall) const { return distanceBetween(positionOf(wall.v0), positionOf(wall.v1)); }

		static VertexId otherEnd(const WallSegment& wall, VertexId end) { return wall.v0 == end ? wall.v1 : wall.v0; }

		// Whether two walls that meet at `shared` are in one line: the shorter's far end is on the longer's, since a short
		// wall's own line, millimetres off at its ends, says little of what is metres away.
		[[nodiscard]] bool inOneLine(const WallSegment& first, const WallSegment& second, VertexId shared) const {
			const bool		   firstLonger = lengthOf(first) >= lengthOf(second);
			const WallSegment& longer = firstLonger ? first : second;
			const WallSegment& shorter = firstLonger ? second : first;
			const Line		   line(positionOf(longer.v0), positionOf(longer.v1));
			return line.off(positionOf(otherEnd(shorter, shared))) <= static_cast<double>(kSeamSlackMm);
		}

		[[nodiscard]] Run run(SegmentId of) const {
			const WallSegment&		 wall = *world.getSegment(of);
			std::vector<SegmentId>	 walls{of};
			std::set<VertexId>		 seen{wall.v0, wall.v1};
			std::array<VertexId, 2> ends{wall.v0, wall.v1};
			for (VertexId& end : ends) {
				SegmentId last = of;
				for (bool further = true; further;) {
					further = false;
					for (const SegmentId id : world.getVertex(end)->segments) {
						const WallSegment& next = *world.getSegment(id);
						const VertexId	   far = otherEnd(next, end);
						if (next.hostFoundation != wall.hostFoundation || seen.contains(far) || !inOneLine(*world.getSegment(last), next, end)) {
							continue;
						}
						seen.insert(far);
						walls.push_back(id);
						last = id;
						end = far;
						further = true;
						break;
					}
				}
			}
			Run result{.line = Line(positionOf(ends[0]), positionOf(ends[1])), .vertices = {}, .walls = std::move(walls), .half = halfThicknessMm(wall)};
			for (const VertexId vertex : seen) {
				result.vertices.emplace_back(result.line.along(positionOf(vertex)), vertex);
			}
			std::ranges::sort(result.vertices);
			return result;
		}

		// `run` measured along `line` instead.
		[[nodiscard]] Run along(const Line& line, Run run) const {
			run.line = line;
			for (auto& [distance, vertex] : run.vertices) {
				distance = line.along(positionOf(vertex));
			}
			std::ranges::sort(run.vertices);
			return run;
		}

		// The wall of `run` that `distance` along its line falls on, the nearest where it is past them all.
		[[nodiscard]] SegmentId wallAt(const Run& run, double distance) const {
			SegmentId nearest = kInvalidSegment;
			double	  least = std::numeric_limits<double>::max();
			for (const SegmentId id : run.walls) {
				const WallSegment& wall = *world.getSegment(id);
				const auto [low, high] = std::minmax({run.line.along(positionOf(wall.v0)), run.line.along(positionOf(wall.v1))});
				const double gap = std::max({0.0, low - distance, distance - high});
				if (gap < least) {
					least = gap;
					nearest = id;
				}
			}
			return nearest;
		}

		VertexId split(SegmentId wall, const Vec2i64& at) {
			std::vector<SegmentId> pieces;
			const VertexId		   vertex = world.splitSegmentAt(wall, at, pieces);
			changes.replacedWalls.emplace_back(wall, pieces.front());
			return vertex;
		}

		// The entity a wall's materials are held by, and how much of what it holds is this wall's: all of it, or its length's
		// share where a split has yet to be given entities.
		[[nodiscard]] std::pair<ecs::EntityID, double> materialsOf(const WallSegment& wall) const {
			if (wall.entity != ecs::kInvalidEntity) {
				return {wall.entity, 1.0};
			}
			double all = 0.0;
			for (const WallSegment& piece : world.segments_) {
				if (piece.entity == ecs::kInvalidEntity && piece.splitFrom == wall.splitFrom) {
					all += lengthOf(piece);
				}
			}
			return {wall.splitFrom, lengthOf(wall) / all};
		}

		// Takes `gone` out of the graph, `into` standing for it: what it cost goes with it, and any opening on it to the same
		// place on the ground.
		void replace(SegmentId gone, SegmentId into, WallHandover::Reason reason) {
			const WallSegment&	  wall = *world.getSegment(gone);
			const WallSegment&	  stands = *world.getSegment(into);
			const Vec2i64		  start = positionOf(wall.v0);
			const Line			  from(start, positionOf(wall.v1));
			const double		  length = lengthOf(wall);
			const Line			  onto(positionOf(stands.v0), positionOf(stands.v1));
			const double		  ontoLength = lengthOf(stands);
			const auto [entity, share] = materialsOf(wall);
			const ecs::EntityID keeper = materialsOf(stands).first;
			if (entity != keeper && entity != ecs::kInvalidEntity) {
				changes.handovers.push_back(
					{.reason = reason,
					 .from = entity,
					 .into = keeper,
					 .share = share,
					 .fromBuilt = isBuilt(wall),
					 .intoBuilt = isBuilt(stands),
					 .middle = world.structureFrame(wall.structure).point(from.at(length * 0.5))}
				);
			}
			changes.replacedWalls.emplace_back(gone, into);
			for (Opening& opening : world.openings_) {
				if (opening.segment == gone) {
					const Vec2i64 center = from.at(length * static_cast<double>(opening.t));
					opening.segment = into;
					opening.t = static_cast<float>(std::clamp(onto.along(center) / ontoLength, 0.0, 1.0));
				}
			}
			erase(gone);
		}

		void erase(SegmentId id) {
			const WallSegment& wall = *world.getSegment(id);
			const VertexId	   v0 = wall.v0;
			const VertexId	   v1 = wall.v1;
			std::erase_if(world.segments_, [id](const WallSegment& segment) { return segment.id == id; });
			for (const VertexId vertex : {v0, v1}) {
				world.removeAdjacency(vertex, id);
				world.pruneVertexIfOrphan(vertex);
			}
		}

		// `wall`'s end at `end` put at `target` instead, its openings left where they are on the ground.
		void moveEnd(SegmentId id, VertexId end, VertexId target) {
			WallSegment&   wall = *world.findSegment(id);
			const VertexId far = otherEnd(wall, end);
			const double   before = lengthOf(wall);
			const bool	   fromFar = wall.v0 == far;
			(fromFar ? wall.v1 : wall.v0) = target;
			wall.lineStart = positionOf(wall.v0);
			wall.lineEnd = positionOf(wall.v1);
			const double after = lengthOf(wall);
			for (Opening& opening : world.openings_) {
				if (opening.segment == id) {
					const double t = static_cast<double>(opening.t);
					const double distance = (fromFar ? t : 1.0 - t) * before / after;
					opening.t = static_cast<float>(std::clamp(fromFar ? distance : 1.0 - distance, 0.0, 1.0));
				}
			}
			world.removeAdjacency(end, id);
			world.addAdjacency(target, id);
		}

		// Every wall at `from` ends at `target` instead, and `from` goes.
		void fuse(VertexId from, VertexId target) {
			if (from == target) {
				return;
			}
			std::vector<SegmentId> walls = world.segmentsOfVertex(from);
			// A wall between the two goes last, when the others are at `target` to stand for it.
			std::ranges::stable_partition(walls, [&](SegmentId id) { return otherEnd(*world.getSegment(id), from) != target; });
			for (const SegmentId id : walls) {
				const VertexId far = otherEnd(*world.getSegment(id), from);
				SegmentId	   twin = kInvalidSegment;
				for (const SegmentId other : world.getVertex(target)->segments) {
					if (other != id && (far == target || otherEnd(*world.getSegment(other), target) == far)) {
						twin = other;
						break;
					}
				}
				if (twin != kInvalidSegment) {
					replace(id, twin, WallHandover::Reason::RunsOn);
				} else if (far != target) {
					moveEnd(id, from, target);
				}
			}
			world.pruneVertexIfOrphan(from);
			world.findVertex(target)->madeByMerge = true;
		}

		// Whether `wall` run from `from` to `to` is on the floor but for the rounding, which keepWallsOn mends.
		[[nodiscard]] bool staysOnFloor(const WallSegment& wall, const Vec2i64& from, const Vec2i64& to) const {
			return bandContainedInRing(from, to, halfThicknessMm(wall) - kRoundingMm, outline);
		}

		// The lone wall ending at `end` takes the corner. Where the outline turns outward at the old line, a wall drawn to
		// the corner would reach over the edge, so the corner moves to where the wall's own line meets one of its walls.
		void fuseOntoCorner(VertexId end, VertexId corner, StructureId structure) {
			const std::vector<SegmentId> walls = world.segmentsOfVertex(end);
			if (walls.size() == 1) {
				const WallSegment& wall = *world.getSegment(walls.front());
				const Vec2i64&	   far = positionOf(otherEnd(wall, end));
				const auto		   onFloor = [&](const Vec2i64& to) { return staysOnFloor(wall, far, to); };
				if (!onFloor(positionOf(corner))) {
					const Line			   line(far, positionOf(end));
					std::optional<Vec2i64> moved;
					for (const SegmentId id : world.getVertex(corner)->segments) {
						const std::optional<double> crossing =
							line.crossing(positionOf(otherEnd(*world.getSegment(id), corner)), positionOf(corner));
						if (crossing && onFloor(line.at(*crossing)) &&
							(!moved || distanceBetween(positionOf(corner), line.at(*crossing)) < distanceBetween(positionOf(corner), *moved))) {
							moved = line.at(*crossing);
						}
					}
					if (moved) {
						const VertexId there = world.findOrCreateVertex(structure, *moved);
						fuse(corner, there);
						corner = there;
					}
				}
			}
			fuse(end, corner);
		}

		// The walls ending at `end` run on to the walls of `run` and join them there: a wall alone straight on, to where it
		// meets them, and more than one square across. An end that comes within a join's room of a corner of the run takes
		// the corner.
		void runOnto(VertexId end, const Run& run) {
			const std::vector<SegmentId> walls = world.segmentsOfVertex(end);
			const Vec2i64				 from = positionOf(end);
			double						 distance = run.line.along(from);
			const auto					 halfAt = [this](VertexId vertex) {
				std::int64_t half = 0;
				for (const SegmentId id : world.getVertex(vertex)->segments) {
					half = std::max(half, halfThicknessMm(*world.getSegment(id)));
				}
				return half;
			};
			if (walls.size() == 1) {
				const Vec2i64 far = positionOf(otherEnd(*world.getSegment(walls.front()), end));
				distance = run.line.crossing(far, from).value_or(distance);
			}
			distance = std::clamp(distance, run.low(), run.high());
			const auto nearest = std::ranges::min_element(run.vertices, {}, [distance](const auto& vertex) { return std::abs(vertex.first - distance); });
			if (std::abs(nearest->first - distance) <= joinRoom(halfAt(end), halfAt(nearest->second))) {
				fuseOntoCorner(end, nearest->second, world.getVertex(end)->structure);
			} else {
				fuse(end, split(wallAt(run, distance), run.line.at(distance)));
			}
		}

		// Two ends that face each other across the line. One at a corner stays, and the other goes to it. Two free ends meet
		// where their lines cross, or halfway where they run on from one another.
		void joinEnds(VertexId first, VertexId second, StructureId structure) {
			if (world.segmentsOfVertex(second).size() > 1) {
				fuseOntoCorner(first, second, structure);
				return;
			}
			const WallSegment&	 firstWall = *world.getSegment(world.segmentsOfVertex(first).front());
			const WallSegment&	 secondWall = *world.getSegment(world.segmentsOfVertex(second).front());
			const Vec2i64		 one = positionOf(first);
			const Vec2i64		 other = positionOf(second);
			const Vec2i64		 firstFar = positionOf(otherEnd(firstWall, first));
			const Vec2i64		 secondFar = positionOf(otherEnd(secondWall, second));
			const Vec2d			 across = world::differenceMillimeters(one, other);
			std::vector<Vec2i64> places{world::rounded(one, {across.x * 0.5, across.y * 0.5}), other, one};
			const Line			 line(firstFar, one);
			if (const std::optional<double> crossing = line.crossing(secondFar, other); crossing && *crossing > 0.0) {
				const Vec2i64 corner = line.at(*crossing);
				const double  reach = 2.0 * joinRoom(halfThicknessMm(firstWall), halfThicknessMm(secondWall));
				if (distanceBetween(corner, one) <= reach && distanceBetween(corner, other) <= reach) {
					places.insert(places.begin(), corner);
				}
			}
			const auto onFloor = [&](const Vec2i64& place) {
				return staysOnFloor(firstWall, firstFar, place) && staysOnFloor(secondWall, secondFar, place);
			};
			const auto	   standing = std::ranges::find_if(places, onFloor);
			const Vec2i64  meeting = standing != places.end() ? *standing : places.front();
			const VertexId corner = world.findOrCreateVertex(structure, meeting);
			fuse(first, corner);
			fuse(second, corner);
		}

		// A short wall from `from` to `to`, like `like`, where none joins the two.
		void link(VertexId from, VertexId to, SegmentId like) {
			if (std::ranges::any_of(world.getVertex(from)->segments, [&](SegmentId id) { return otherEnd(*world.getSegment(id), from) == to; })) {
				return;
			}
			WallSegment wall = *world.getSegment(like);
			wall.id = world.nextSegmentId_++;
			wall.v0 = from;
			wall.v1 = to;
			wall.lineStart = positionOf(from);
			wall.lineEnd = positionOf(to);
			wall.entity = ecs::kInvalidEntity;
			wall.splitFrom = ecs::kInvalidEntity;
			const SegmentId id = wall.id;
			world.segments_.push_back(std::move(wall));
			world.addAdjacency(from, id);
			world.addAdjacency(to, id);
			changes.links.push_back(id);
		}

		// How much of `run` between `low` and `high` stands: built, and not coming down.
		[[nodiscard]] double standing(const Run& run, double low, double high) const {
			double length = 0.0;
			for (const SegmentId id : run.walls) {
				const WallSegment& wall = *world.getSegment(id);
				if (isBuilt(wall) && !comingDown.wall(wall)) {
					const auto [from, to] = std::minmax({run.line.along(positionOf(wall.v0)), run.line.along(positionOf(wall.v1))});
					length += std::max(0.0, std::min(to, high) - std::max(from, low));
				}
			}
			return length;
		}

		// Two walls side by side along the line become one: a floor's walls keep a way through between them or touch
		// (building-construction, Wall Constraints), and these do neither. The one kept is the one more of which stands,
		// then the one that runs the whole of the other, then the thicker, then the older floor's. The other goes from
		// where they are side by side, and what met it there runs on to the one kept.
		void makeOneOf(SegmentId wall, SegmentId partner, FoundationId older) {
			Run	   kept = run(wall);
			Run	   gone = run(partner);
			Line   line = kept.line;
			gone = along(line, std::move(gone));
			const double room = joinRoom(kept.half, gone.half);
			const double low = std::max(kept.low(), gone.low());
			const double high = std::min(kept.high(), gone.high());
			const auto	 pokesOut = [&](const Run& run) { return run.low() < low - room || run.high() > high + room; };
			const auto	 better = [&](const Run& first, const Run& second) {
				  const double firstStands = standing(first, low, high);
				  const double secondStands = standing(second, low, high);
				  if (std::abs(firstStands - secondStands) > room) {
					  return firstStands > secondStands;
				  }
				  if (pokesOut(first) != pokesOut(second)) {
					  return pokesOut(first);
				  }
				  if (first.half != second.half) {
					  return first.half > second.half;
				  }
				  return world.getSegment(first.walls.front())->hostFoundation == older;
			};
			if (!better(kept, gone)) {
				std::swap(kept, gone);
				line = Line(positionOf(kept.vertices.front().second), positionOf(kept.vertices.back().second));
				kept = along(line, std::move(kept));
				gone = along(line, std::move(gone));
			}

			// Where the wall that goes runs on past the one kept, it is cut level with that one's end, and a short piece joins
			// the two there.
			std::set<VertexId> cuts;
			for (const auto& [past, end] : {std::pair{kept.low() - gone.low(), kept.vertices.front()}, std::pair{gone.high() - kept.high(), kept.vertices.back()}}) {
				if (past <= room) {
					continue;
				}
				const double at = end.first;
				const auto	 nearest = std::ranges::min_element(gone.vertices, {}, [at](const auto& vertex) { return std::abs(vertex.first - at); });
				VertexId	 cut = nearest->second;
				if (std::abs(nearest->first - at) > room) {
					const SegmentId of = wallAt(gone, at);
					const WallSegment& cutWall = *world.getSegment(of);
					const Line		   cutLine(positionOf(cutWall.v0), positionOf(cutWall.v1));
					// Level with the end, or as little further in as keeps the piece that joins them on the floor.
					const double inward = (at < (low + high) * 0.5 ? 1.0 : -1.0) * (dotOf(line.way, cutLine.way) < 0.0 ? -1.0 : 1.0);
					const double level = cutLine.along(positionOf(end.second));
					double		 offset = 0.0;
					while (offset < room && !bandContainedInRing(positionOf(end.second), cutLine.at(level + inward * offset), kept.half, outline)) {
						offset += 1.0;
					}
					cut = split(of, cutLine.at(level + inward * (offset < room ? offset : 0.0)));
					std::erase(gone.walls, of);
					for (const SegmentId piece : world.segmentsOfVertex(cut)) {
						gone.walls.push_back(piece);
					}
					gone.vertices.emplace_back(line.along(positionOf(cut)), cut);
					std::ranges::sort(gone.vertices);
				}
				cuts.insert(cut);
			}
			const auto cutAt = [&](bool atLow) {
				for (const auto& [distance, vertex] : gone.vertices) {
					if (cuts.contains(vertex) && (std::abs(distance - kept.low()) <= room) == atLow) {
						return distance;
					}
				}
				return atLow ? -std::numeric_limits<double>::max() : std::numeric_limits<double>::max();
			};
			const double from = cutAt(true);
			const double to = cutAt(false);

			for (const SegmentId id : gone.walls) {
				const WallSegment& piece = *world.getSegment(id);
				const double	   middle = (line.along(positionOf(piece.v0)) + line.along(positionOf(piece.v1))) * 0.5;
				if (middle > from && middle < to) {
					replace(id, wallAt(kept, middle), WallHandover::Reason::SideBySide);
				}
			}
			for (const auto& [distance, vertex] : gone.vertices) {
				if (world.getVertex(vertex) == nullptr || distance < from || distance > to) {
					continue;
				}
				if (cuts.contains(vertex)) {
					const bool atLow = distance == from;
					link(atLow ? kept.vertices.front().second : kept.vertices.back().second, vertex, world.getVertex(vertex)->segments.front());
					continue;
				}
				runOnto(vertex, run(wallAt(kept, distance)));
				kept = along(line, run(kept.walls.front(), kept));
			}
		}

		// `before` as it is now, `known` having been split perhaps: found again by a vertex it keeps.
		[[nodiscard]] Run run(SegmentId known, const Run& before) const {
			if (world.getSegment(known) != nullptr) {
				return run(known);
			}
			const VertexId end = before.vertices.front().second;
			SegmentId	   along = kInvalidSegment;
			double		   least = std::numeric_limits<double>::max();
			for (const SegmentId id : world.getVertex(end)->segments) {
				const double off = before.line.off(positionOf(otherEnd(*world.getSegment(id), end))) / lengthOf(*world.getSegment(id));
				if (off < least) {
					least = off;
					along = id;
				}
			}
			return run(along);
		}

		void straightenAt(VertexId joint) {
			Vertex* vertex = world.findVertex(joint);
			if (vertex == nullptr) {
				return;
			}
			if (vertex->segments.size() != 2) {
				vertex->madeByMerge = false;
				return;
			}
			const WallSegment& first = *world.getSegment(std::min(vertex->segments[0], vertex->segments[1]));
			const WallSegment& second = *world.getSegment(std::max(vertex->segments[0], vertex->segments[1]));
			const VertexId	   start = otherEnd(first, joint);
			const VertexId	   end = otherEnd(second, joint);
			const bool		   ringed = std::ranges::any_of(world.getVertex(start)->segments, [&](SegmentId id) {
				return otherEnd(*world.getSegment(id), start) == end;
			});
			const Vec2i64 startAt = positionOf(start);
			const Vec2i64 endAt = positionOf(end);
			if (first.material != second.material || first.thicknessPreset != second.thicknessPreset || first.hostFoundation != second.hostFoundation || start == end || ringed ||
				geometry::dot(startAt - vertex->millimeters, endAt - vertex->millimeters).sign() >= 0 ||
				!geometry::withinDistanceOfSegment(vertex->millimeters, startAt, endAt, kWallJoinToleranceMm) ||
				!bandContainedInRing(startAt, endAt, halfThicknessMm(first), world.find(first.hostFoundation)->ringMillimeters)) {
				vertex->madeByMerge = false;
				return;
			}
			if (first.state != second.state || comingDown.wall(first) || comingDown.wall(second)) {
				return;
			}
			const SegmentId keeper = first.id;
			const SegmentId goes = second.id;
			// The keeper is stretched over the other first, so the other's openings land on it.
			moveEnd(keeper, joint, end);
			replace(goes, keeper, WallHandover::Reason::RunsOn);
			world.piecesChanged();
		}

		geometry::Ring	   outline; // the floor the two are about to be
		ConstructionWorld& world;
		const ComingDown&  comingDown;
		Merged&		   changes;
	};

	std::vector<std::pair<FoundationId, FoundationId>> ConstructionWorld::builtSideBySide() const {
		struct Placed {
			const Foundation* floor;
			Vec2i64			  low;
			Vec2i64			  high;
		};
		std::vector<Placed> placed;
		for (const Foundation& floor : foundations_) {
			if (floor.state != FoundationState::Built) {
				continue;
			}
			Placed box{&floor, floor.ringMillimeters.front(), floor.ringMillimeters.front()};
			for (const Vec2i64& corner : floor.ringMillimeters) {
				box.low = {std::min(box.low.x, corner.x), std::min(box.low.y, corner.y)};
				box.high = {std::max(box.high.x, corner.x), std::max(box.high.y, corner.y)};
			}
			placed.push_back(box);
		}
		std::ranges::sort(placed, {}, [](const Placed& box) { return std::tuple(box.floor->structure, box.low.x, box.floor->id); });
		std::vector<std::pair<FoundationId, FoundationId>> pairs;
		for (std::size_t first = 0; first < placed.size(); ++first) {
			const Placed& one = placed[first];
			for (std::size_t second = first + 1; second < placed.size(); ++second) {
				const Placed& other = placed[second];
				if (other.floor->structure != one.floor->structure || other.low.x > one.high.x + kFoundationTouchToleranceMm) {
					break;
				}
				if (other.low.y <= one.high.y + kFoundationTouchToleranceMm && one.low.y <= other.high.y + kFoundationTouchToleranceMm &&
					other.floor->material == one.floor->material) {
					const auto [older, younger] = std::minmax(one.floor->id, other.floor->id);
					pairs.emplace_back(younger, older);
				}
			}
		}
		return pairs;
	}

	bool ConstructionWorld::canMerge(const Foundation& older, const Foundation& younger, const ComingDown& comingDown) const {
		if (younger.mergeTarget != kInvalidFoundation || older.mergeTarget != kInvalidFoundation) {
			return younger.mergeTarget == older.id;
		}
		const auto whole = [&](const Foundation& floor) {
			return pendingExtensionOf(floor.id) == kInvalidFoundation && pendingRemovalOf(floor.id) == kInvalidRemoval && !comingDown.floor(floor);
		};
		return whole(older) && whole(younger) && geometry::ringsTouch(older.ringMillimeters, younger.ringMillimeters, kFoundationTouchToleranceMm);
	}

	bool ConstructionWorld::merge(FoundationId intoId, FoundationId fromId, const ComingDown& comingDown, Merged& changes) {
		const Foundation&		into = *find(intoId);
		const Foundation&		from = *find(fromId);
		geometry::BooleanResult merged = unionOfWelded(into.ringMillimeters, from.ringMillimeters);
		if (!merged.ok()) {
			return false;
		}
		const world::Frame frame = structureFrame(into.structure);
		const bool		   extension = from.mergeTarget == intoId;
		changes.floors.push_back({.into = intoId, .from = fromId, .intoEntity = into.entity, .fromEntity = from.entity, .extension = extension});
		if (!extension) {
			WallJoiner(*this, comingDown, changes, merged.ring).join(intoId, fromId);
		}
		for (WallSegment& segment : segments_) {
			if (segment.hostFoundation == fromId) {
				segment.hostFoundation = intoId;
			}
		}
		const auto holdsWalls = [&](const geometry::Ring& outline) {
			return std::ranges::all_of(segments_, [&](const WallSegment& wall) {
				return wall.hostFoundation != intoId ||
					   bandContainedInRing(getVertex(wall.v0)->millimeters, getVertex(wall.v1)->millimeters, halfThicknessMm(wall), outline);
			});
		};
		setRing(*find(intoId), frame, withoutStraightCorners(merged.ring, holdsWalls));
		std::erase_if(foundations_, [fromId](const Foundation& foundation) { return foundation.id == fromId; });
		keepWallsOn(intoId);
		piecesChanged();
		return true;
	}

	void ConstructionWorld::keepWallsOn(FoundationId floor) {
		const geometry::Ring& outline = find(floor)->ringMillimeters;
		const auto			  offFloor = [&](const WallSegment& wall) {
			   return !bandContainedInRing(getVertex(wall.v0)->millimeters, getVertex(wall.v1)->millimeters, halfThicknessMm(wall), outline);
		};
		// A step for each end of a wall, the two smallest first.
		static const std::vector<std::pair<Vec2i64, Vec2i64>> shifts = [] {
			std::vector<std::pair<Vec2i64, Vec2i64>> every;
			for (const Vec2i64& startStep : smallSteps()) {
				for (const Vec2i64& endStep : smallSteps()) {
					every.emplace_back(startStep, endStep);
				}
			}
			std::ranges::stable_sort(every, {}, [](const auto& shift) {
				const auto& [first, second] = shift;
				return first.x * first.x + first.y * first.y + second.x * second.x + second.y * second.y;
			});
			return every;
		}();
		for (const WallSegment& wall : segments_) {
			if (wall.hostFoundation != floor || !offFloor(wall)) {
				continue;
			}
			Vertex&		  start = *findVertex(wall.v0);
			Vertex&		  end = *findVertex(wall.v1);
			const Vec2i64 startAt = start.millimeters;
			const Vec2i64 endAt = end.millimeters;
			const auto	  othersOff = [&] {
				 return std::ranges::count_if(segments_, [&](const WallSegment& other) {
					 const bool meets = other.v0 == start.id || other.v1 == start.id || other.v0 == end.id || other.v1 == end.id;
					 return other.id != wall.id && other.hostFoundation == floor && meets && offFloor(other);
				 });
			};
			const auto before = othersOff();
			const bool found = std::ranges::any_of(shifts, [&](const auto& shift) {
				start.millimeters = startAt + shift.first;
				end.millimeters = endAt + shift.second;
				return !offFloor(wall) && othersOff() <= before;
			});
			if (!found) {
				start.millimeters = startAt;
				end.millimeters = endAt;
				continue;
			}
			const world::Frame& frame = structureFrame(wall.structure);
			start.point = frame.point(start.millimeters);
			end.point = frame.point(end.millimeters);
		}
	}

	Merged ConstructionWorld::mergeTouching(const ComingDown& comingDown) {
		Merged changes;
		// Every pair is found before the first merge, which makes no two touch that did not: the one that goes hands its
		// neighbours to the one that stays.
		auto pairs = builtSideBySide();
		for (bool merged = true; merged;) {
			merged = false;
			std::ranges::sort(pairs);
			const auto repeats = std::ranges::unique(pairs);
			pairs.erase(repeats.begin(), repeats.end());
			for (const auto& [younger, older] : pairs) {
				if (canMerge(*find(older), *find(younger), comingDown) && merge(older, younger, comingDown, changes)) {
					merged = true;
					break;
				}
			}
			if (!merged) {
				break;
			}
			const FloorMerge& last = changes.floors.back();
			for (auto& [younger, older] : pairs) {
				younger = younger == last.from ? last.into : younger;
				older = older == last.from ? last.into : older;
				if (younger < older) {
					std::swap(younger, older);
				}
			}
			std::erase_if(pairs, [](const auto& pair) { return pair.first == pair.second; });
		}
		WallJoiner(*this, comingDown, changes, {}).straighten();
		// Each wall gone is given the one standing there now, however many took its place in turn.
		for (std::size_t index = changes.replacedWalls.size(); index-- > 0;) {
			SegmentId& stands = changes.replacedWalls[index].second;
			for (std::size_t later = index + 1; later < changes.replacedWalls.size(); ++later) {
				if (changes.replacedWalls[later].first == stands) {
					stands = changes.replacedWalls[later].second;
					break;
				}
			}
		}
		return changes;
	}

	std::optional<ConstructionWorld::MovedPieces> ConstructionWorld::piecesMoved(StructureId from, StructureId into) const {
		const world::Frame& source = structureFrame(from);
		const world::Frame& target = structureFrame(into);
		MovedPieces			pieces;
		bool				fits = true;
		const auto			take = [&](const auto& stored, auto& out, const auto& pointsOf) {
			 for (const auto& piece : stored) {
				 if (!fits || piece.structure != from) {
					 continue;
				 }
				 std::optional<geometry::Ring> there = movedToFrame(source, target, pointsOf(piece));
				 fits = there && withinStructureReach(*there);
				 if (fits) {
					 out.push_back(std::move(*there));
				 }
			 }
		};
		take(foundations_, pieces.rings, [](const Foundation& foundation) { return foundation.ringMillimeters; });
		take(removals_, pieces.removed, [](const FloorRemoval& removal) { return removal.pieceMillimeters; });
		take(removals_, pieces.left, [](const FloorRemoval& removal) { return removal.outlineMillimeters; });
		take(segments_, pieces.lines, [](const WallSegment& wall) { return geometry::Ring{wall.lineStart, wall.lineEnd}; });
		take(vertices_, pieces.corners, [](const Vertex& vertex) { return geometry::Ring{vertex.millimeters}; });
		return fits ? std::optional(std::move(pieces)) : std::nullopt;
	}

	void ConstructionWorld::moveStructure(StructureId from, StructureId into) {
		MovedPieces		   pieces = *piecesMoved(from, into);
		const world::Frame source = structureFrame(from);
		const world::Frame target = structureFrame(into);
		const auto		   give = [&](auto& stored, std::vector<geometry::Ring>& points, const auto& put) {
			auto next = points.begin();
			for (auto& piece : stored) {
				if (piece.structure == from) {
					put(piece, std::move(*next++));
				}
			}
		};
		give(removals_, pieces.removed, [&](FloorRemoval& removal, geometry::Ring points) {
			removal.piece = target.ring(points);
			removal.pieceMillimeters = std::move(points);
		});
		give(removals_, pieces.left, [&](FloorRemoval& removal, geometry::Ring points) {
			removal.structure = into;
			removal.outline = target.ring(points);
			removal.outlineMillimeters = std::move(points);
		});
		std::vector<FoundationId> moved;
		give(foundations_, pieces.rings, [&](Foundation& foundation, geometry::Ring points) {
			moved.push_back(foundation.id);
			foundation.structure = into;
			setRing(foundation, target, std::move(points));
			foundation.floorDirection = floorDirectionIn(source, target, foundation.floorDirection);
		});
		give(segments_, pieces.lines, [&](WallSegment& wall, const geometry::Ring& points) {
			wall.structure = into;
			wall.lineStart = points.front();
			wall.lineEnd = points.back();
		});
		give(vertices_, pieces.corners, [&](Vertex& vertex, const geometry::Ring& points) {
			vertex.structure = into;
			vertex.millimeters = points.front();
			vertex.point = target.point(vertex.millimeters);
		});
		std::erase_if(structures_, [from](const Structure& structure) { return structure.id == from; });
		for (const FoundationId floor : moved) {
			keepWallsOn(floor);
		}
	}

	std::vector<const Foundation*> ConstructionWorld::floorsNear(const world::Frame& frame, const geometry::Ring& ring) const {
		constexpr double kSpareMeters = 1.0;
		Vec2i64			 low = ring.front();
		Vec2i64			 high = low;
		for (const Vec2i64& corner : ring) {
			low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
			high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
		}
		std::vector<const Foundation*> near;
		visitPiecesNear(
			frame.point(Vec2i64{std::midpoint(low.x, high.x), std::midpoint(low.y, high.y)}),
			distanceBetween(low, high) / 2.0 / static_cast<double>(geometry::kMillimetersPerMeter) + kSpareMeters,
			[&near](const Foundation* floor, const WallSegment* /*wall*/) {
				if (floor != nullptr) {
					near.push_back(floor);
				}
				return false;
			}
		);
		std::ranges::sort(near, {}, &Foundation::id);
		return near;
	}

	std::optional<ConstructionWorld::Berth>
	ConstructionWorld::berthOf(const world::Frame& frame, const geometry::Ring& points, FoundationId of) const {
		std::set<StructureId> touched;
		if (const Foundation* own = find(of)) {
			touched.insert(own->structure);
		}
		for (const Foundation* other : floorsNear(frame, points)) {
			if (touched.contains(other->structure)) {
				continue;
			}
			const std::optional<geometry::Ring> ring = inFrame(frame, *this, *other);
			if (ring && bandsCloserThan(points, *ring, kFoundationTouchToleranceMm + 1)) {
				touched.insert(other->structure);
			}
		}
		if (touched.empty()) {
			return berthNear(frame, points);
		}
		const StructureId	 into = *touched.begin();
		std::optional<Berth> berth = berthIn(into, frame, points);
		touched.erase(into);
		if (!berth || !std::ranges::all_of(touched, [&](StructureId other) { return piecesMoved(other, into).has_value(); })) {
			return std::nullopt;
		}
		berth->gathered.assign(touched.begin(), touched.end());
		return berth;
	}

	geometry::Ring ConstructionWorld::fitted(const world::Frame& frame, geometry::Ring ring, FoundationId of) const {
		const auto within = [](const Vec2i64& first, const Vec2i64& second) { return distanceBetween(first, second) <= kFloorGapClosedMm; };
		for (const Foundation* floor : floorsNear(frame, ring)) {
			const bool							own = floor->id == of || (of != kInvalidFoundation && floor->mergeTarget == of);
			const std::optional<geometry::Ring> found = own ? std::nullopt : inFrame(frame, *this, *floor);
			if (!found) {
				continue;
			}
			const geometry::Ring& other = *found;
			for (Vec2i64& corner : ring) {
				const auto nearest = std::ranges::min_element(other, {}, [&corner](const Vec2i64& point) { return distanceBetween(corner, point); });
				if (within(corner, *nearest)) {
					corner = *nearest;
					continue;
				}
				if (geometry::vertexTouchesRing(corner, other, kFoundationTouchToleranceMm)) {
					continue;
				}
				for (std::size_t edge = 0; edge < other.size(); ++edge) {
					const Vec2i64& start = other[edge];
					const Vec2i64& end = other[(edge + 1) % other.size()];
					if (geometry::withinDistanceOfSegment(corner, start, end, kFloorGapClosedMm)) {
						const Line line(start, end);
						corner = line.at(line.along(corner));
						break;
					}
				}
			}
			for (const Vec2i64& point : other) {
				if (std::ranges::any_of(ring, [&](const Vec2i64& corner) { return within(corner, point); }) ||
					geometry::vertexTouchesRing(point, ring, kFoundationTouchToleranceMm)) {
					continue;
				}
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					if (geometry::withinDistanceOfSegment(point, ring[edge], ring[(edge + 1) % ring.size()], kFloorGapClosedMm)) {
						ring.insert(ring.begin() + static_cast<std::ptrdiff_t>(edge) + 1, point);
						break;
					}
				}
			}
		}
		return ring;
	}

	JoinedOutline ConstructionWorld::joinedOutline(
		const world::Frame& frame, const geometry::Ring& ring, const std::string& material, FoundationId of
	) const {
		// The floors not yet part of the outline that come near it, as they will be: a part waiting to be removed is gone by
		// the time its floor can merge.
		std::set<FoundationId> taken{of};
		const auto			   othersNear = [&](const geometry::Ring& outline) {
			std::vector<std::pair<FoundationId, geometry::Ring>> others;
			for (const Foundation* floor : floorsNear(frame, outline)) {
				if (taken.contains(floor->id) || floor->material != material) {
					continue;
				}
				const FloorRemoval* removal = getRemoval(pendingRemovalOf(floor->id));
				if (removal == nullptr) {
					if (std::optional<geometry::Ring> other = inFrame(frame, *this, *floor)) {
						others.emplace_back(floor->id, std::move(*other));
					}
				} else if (std::optional<RemovalInFrame> left = inFrame(frame, *this, *removal)) {
					others.emplace_back(floor->id, std::move(left->outline));
				}
			}
			return others;
		};
		JoinedOutline joined{.ring = ring};
		geometry::ensureCounterClockwise(joined.ring);
		// One that would close round ground a later one stands on waits for that one, as the built floors do.
		for (bool grew = true; grew;) {
			grew = false;
			joined.closesRoundGround = false;
			for (const auto& [floor, other] : othersNear(joined.ring)) {
				if (!geometry::ringsTouch(joined.ring, other, kFoundationTouchToleranceMm)) {
					continue;
				}
				geometry::BooleanResult merged = unionOfTouching(joined.ring, other);
				if (!merged.ok()) {
					joined.closesRoundGround = joined.closesRoundGround || merged.status == geometry::BooleanStatus::ResultHasHole ||
											   merged.status == geometry::BooleanStatus::PinchVertex;
					continue;
				}
				joined.ring = std::move(merged.ring);
				joined.withOthers = true;
				grew = true;
				taken.insert(floor);
			}
		}
		return joined;
	}

} // namespace construction
