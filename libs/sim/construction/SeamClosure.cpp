#include "SeamClosure.h"

#include "LeastDistance.h"

#include "StructureFrame.h"

#include "SnapEngine.h"
#include "SnapGuidesDetail.h"
#include "WallJoin.h"

#include <assets/ConstructionRegistry.h>
#include <core/Int128.h>
#include <offset/WallOffset.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>
#include <set>
#include <tuple>
#include <unordered_map>

namespace construction {

	namespace {

		using geometry::Int128;
		using geometry::Vec2i64;

		constexpr std::int64_t kSafetyMm = snap_guides::kFlushInsetSafetyMm;
		// The widest gap between two bands back to back (each flush inset's safety and the slack), and a millimetre for
		// the rounding of the bands' corners.
		constexpr std::int64_t kBackToBackBandGapMm = 2 * kSafetyMm + kSeamSlackMm + 1;

		// How much nearer than a flush pair two walls back to back can be: the foundations each is flush with may lie the touch
		// tolerance over one another, and the walls' ends are rounded.
		constexpr std::int64_t kBackToBackNearerMm = kFoundationTouchToleranceMm + 2;

		struct Box {
			Vec2i64 low;
			Vec2i64 high;
		};

		Box boxOf(const geometry::Ring& ring) {
			Box box{ring.front(), ring.front()};
			for (const Vec2i64& point : ring) {
				box.low = {std::min(box.low.x, point.x), std::min(box.low.y, point.y)};
				box.high = {std::max(box.high.x, point.x), std::max(box.high.y, point.y)};
			}
			return box;
		}

		// A box round the band of the wall from `start` to `end` with half thickness `half`, from its ends alone: it
		// holds the band, so a wall whose box reaches no seam has a band that reaches none.
		Box reachBoxOf(const Vec2i64& start, const Vec2i64& end, std::int64_t half) {
			return {
				{std::min(start.x, end.x) - half, std::min(start.y, end.y) - half},
				{std::max(start.x, end.x) + half, std::max(start.y, end.y) + half}
			};
		}

		// Whether two boxes come within `gap` of each other on both axes: false only when no two points of them can.
		bool boxesWithin(const Box& first, const Box& second, std::int64_t gap) {
			return first.low.x - gap <= second.high.x && second.low.x - gap <= first.high.x && first.low.y - gap <= second.high.y &&
				   second.low.y - gap <= first.high.y;
		}

		// A wall the closures read: its ends, half thickness, host, band, and the band's box.
		struct StandingWall {
			SegmentId	   id = kInvalidSegment;
			VertexId	   startVertex = kInvalidVertex;
			VertexId	   endVertex = kInvalidVertex;
			Vec2i64		   start;
			Vec2i64		   end;
			std::int64_t   half = 0;
			FoundationId   host = kInvalidFoundation;
			geometry::Ring band;
			Box			   box;
		};

		// How near a seam the walls read stand: twice the clearance and the slack. A pair is two walls within the
		// clearance of each other, and a wall joining them comes within it of both; a closure reads less, a couple of
		// wall thicknesses from the seam.
		std::int64_t sceneReachMm(std::int64_t clearanceMm) {
			return 2 * std::max(clearanceMm, assets::ConstructionRegistry::Get().constraints().minParallelClearanceMm) + kSeamSlackMm;
		}

		// The half thickness of `segment` when `which` takes it and it stands: both vertices, a thickness, a length, and
		// a host.
		std::optional<std::int64_t>
		standingHalf(const ConstructionWorld& world, const WallSegment& segment, SeamWalls which, SegmentId takenAsBuilt) {
			if (which == SeamWalls::Built && !isBuilt(segment) && segment.id != takenAsBuilt) {
				return std::nullopt;
			}
			const Vertex*				   first = world.getVertex(segment.v0);
			const Vertex*				   second = world.getVertex(segment.v1);
			const assets::ThicknessPreset* preset =
				assets::ConstructionRegistry::Get().getThicknessPreset(segment.material, segment.thicknessPreset);
			if (first == nullptr || second == nullptr || preset == nullptr || preset->halfThicknessMm <= 0 || first->point == second->point ||
				world.get(segment.hostFoundation) == nullptr) {
				return std::nullopt;
			}
			return preset->halfThicknessMm;
		}

		// The walls `which` takes that stand near a seam of `neighbourhood`.
		std::vector<StandingWall>
		standingWalls(const ConstructionWorld& world, const SeamNeighbourhood& neighbourhood, SeamWalls which, SegmentId takenAsBuilt) {
			std::vector<StandingWall> walls;
			for (const WallSegment& segment : world.segments()) {
				const std::optional<std::int64_t> half = standingHalf(world, segment, which, takenAsBuilt);
				if (!half || !neighbourhood.structure().holdsWall(segment.id)) {
					continue;
				}
				const std::optional<Vec2i64> start = vertexInFrame(neighbourhood.frame(), world, segment.v0);
				const std::optional<Vec2i64> end = vertexInFrame(neighbourhood.frame(), world, segment.v1);
				if (!start || !end) {
					continue;
				}
				const Box reach = reachBoxOf(*start, *end, *half);
				if (!neighbourhood.reaches(reach.low, reach.high)) {
					continue;
				}
				geometry::Ring band = geometry::band(*start, *end, *half);
				const Box	   box = boxOf(band);
				walls.push_back(
					{.id = segment.id,
					 .startVertex = segment.v0,
					 .endVertex = segment.v1,
					 .start = *start,
					 .end = *end,
					 .half = *half,
					 .host = segment.hostFoundation,
					 .band = std::move(band),
					 .box = box}
				);
			}
			return walls;
		}

		double lengthOf(const Vec2i64& vector) {
			return std::sqrt(dot(vector, vector).toDouble());
		}

		Vec2i64 middleOf(const Vec2i64& first, const Vec2i64& second) {
			return {first.x + (second.x - first.x) / 2, first.y + (second.y - first.y) / 2};
		}

		bool withinDistance(const Vec2i64& first, const Vec2i64& second, std::int64_t distance) {
			return dot(first - second, first - second) <= Int128::product(distance, distance);
		}

		bool withinJoinTolerance(const Vec2i64& first, const Vec2i64& second) {
			return dot(first - second, first - second) <= Int128::product(kWallJoinToleranceSquaredMillimeters, 1);
		}

		// `point`, or the end of the wall from `start` to `end` it lies within the join tolerance of: a link ending
		// that near a vertex ends on it, so no piece of a wall shorter than the tolerance is split off.
		Vec2i64 ontoNearEnd(const Vec2i64& point, const Vec2i64& start, const Vec2i64& end) {
			if (withinJoinTolerance(point, start)) {
				return start;
			}
			if (withinJoinTolerance(point, end)) {
				return end;
			}
			return point;
		}

		// `point` moved `distance` mm along the left normal of `direction`, rounded as geometry::band rounds a band's
		// corners, so a cap built here is the band's own.
		Vec2i64 across(const Vec2i64& point, const Vec2i64& direction, double distance) {
			const double scale = distance / lengthOf(direction);
			return world::rounded(point, {-static_cast<double>(direction.y) * scale, static_cast<double>(direction.x) * scale});
		}

		Vec2i64 along(const Vec2i64& point, const Vec2i64& direction, double distance) {
			const double scale = distance / lengthOf(direction);
			return world::rounded(point, {static_cast<double>(direction.x) * scale, static_cast<double>(direction.y) * scale});
		}

		// How far along from `lineStart` to `lineEnd` the foot of `point` is, 0 at the start and 1 at the end.
		double footFraction(const Vec2i64& point, const Vec2i64& lineStart, const Vec2i64& lineEnd) {
			const Vec2i64 direction = lineEnd - lineStart;
			return dot(point - lineStart, direction).toDouble() / dot(direction, direction).toDouble();
		}

		Vec2i64 pointAlong(const Vec2i64& lineStart, const Vec2i64& lineEnd, double fraction) {
			const Vec2i64 direction = lineEnd - lineStart;
			return world::rounded(lineStart, {static_cast<double>(direction.x) * fraction, static_cast<double>(direction.y) * fraction});
		}

		// The foot of `point` on the line through `lineStart` and `lineEnd`, rounded.
		Vec2i64 footOnLine(const Vec2i64& point, const Vec2i64& lineStart, const Vec2i64& lineEnd) {
			return pointAlong(lineStart, lineEnd, footFraction(point, lineStart, lineEnd));
		}

		// The nearest point to `point` on the segment from `lineStart` to `lineEnd`, rounded.
		Vec2i64 footOnSegment(const Vec2i64& point, const Vec2i64& lineStart, const Vec2i64& lineEnd) {
			return pointAlong(lineStart, lineEnd, std::clamp(footFraction(point, lineStart, lineEnd), 0.0, 1.0));
		}

		// Whether `point`'s distance to the line through `lineStart` and `lineEnd` is within [low, high].
		bool
		lineDistanceWithin(const Vec2i64& point, const Vec2i64& lineStart, const Vec2i64& lineEnd, std::int64_t low, std::int64_t high) {
			const Vec2i64 direction = lineEnd - lineStart;
			const Int128  crossValue = cross(direction, point - lineStart);
			const Int128  lengthSquared = dot(direction, direction);
			return Int128::compareSquareToProduct(crossValue, Int128::product(high, high), lengthSquared) <= 0 &&
				   Int128::compareSquareToProduct(crossValue, Int128::product(low, low), lengthSquared) >= 0;
		}

		// The two corners of a wall's band where it ends at `endPoint`, the wall running from `otherEnd`.
		std::array<Vec2i64, 2> capCorners(const Vec2i64& endPoint, const Vec2i64& otherEnd, std::int64_t half) {
			const Vec2i64 direction = endPoint - otherEnd;
			return {across(endPoint, direction, static_cast<double>(half)), across(endPoint, direction, -static_cast<double>(half))};
		}

		// The cap corners at `endPoint` and the same corners a half thickness back into the band, so a fill holding
		// them overlaps the band whatever rounding the offsetter's trimmed band and junction took.
		void addCapAndBacking(std::vector<Vec2i64>& points, const Vec2i64& endPoint, const Vec2i64& otherEnd, std::int64_t half) {
			for (const Vec2i64& corner : capCorners(endPoint, otherEnd, half)) {
				points.push_back(corner);
			}
			const Vec2i64 backed = along(endPoint, otherEnd - endPoint, static_cast<double>(half));
			for (const Vec2i64& corner : capCorners(backed, otherEnd, half)) {
				points.push_back(corner);
			}
		}

		bool capsWithin(const std::array<Vec2i64, 2>& first, const std::array<Vec2i64, 2>& second, std::int64_t reach) {
			for (const Vec2i64& corner : first) {
				if (geometry::withinDistanceOfSegment(corner, second[0], second[1], reach)) {
					return true;
				}
			}
			for (const Vec2i64& corner : second) {
				if (geometry::withinDistanceOfSegment(corner, first[0], first[1], reach)) {
					return true;
				}
			}
			return false;
		}

		// Whether `otherCap`, seen from the end of a wall at `endPoint` (running from `otherEnd`, `half` thick),
		// overlaps that end's cap sideways: their spans across the wall share more than nothing, or the other cap
		// seen end on falls within this one. Two walls jogged sideways past each other's faces never close end to end.
		bool
		capOverlapsSideways(const Vec2i64& endPoint, const Vec2i64& otherEnd, std::int64_t half, const std::array<Vec2i64, 2>& otherCap) {
			const Vec2i64 direction = endPoint - otherEnd;
			const Vec2i64 normal{-direction.y, direction.x};
			Int128		  low = dot(otherCap[0] - endPoint, normal);
			Int128		  high = dot(otherCap[1] - endPoint, normal);
			if (high < low) {
				std::swap(low, high);
			}
			const Int128 lengthSquared = dot(direction, direction);
			const Int128 halfSquared = Int128::product(half, half);
			const bool	 lowInside = low.sign() <= 0 || Int128::compareSquareToProduct(low, halfSquared, lengthSquared) < 0;
			const bool	 highInside = high.sign() >= 0 || Int128::compareSquareToProduct(high, halfSquared, lengthSquared) < 0;
			return lowInside && highInside;
		}

		// Where a point lies along a wall against one of its ends: level with it (its projection on the wall's line within
		// the seam slack of that end, which millimetre rounding on a turned foundation puts either side of it), past it,
		// or short of it.
		enum class AgainstEnd : std::uint8_t { Short, Level, Past };

		AgainstEnd againstEnd(const Vec2i64& point, const Vec2i64& endPoint, const Vec2i64& otherEnd) {
			const Vec2i64 direction = endPoint - otherEnd;
			const Int128  past = dot(point - endPoint, direction);
			if (Int128::compareSquareToProduct(past, Int128::product(kSeamSlackMm, kSeamSlackMm), dot(direction, direction)) <= 0) {
				return AgainstEnd::Level;
			}
			return past.sign() > 0 ? AgainstEnd::Past : AgainstEnd::Short;
		}

		// The foot of a free end on a partner's centre line: the partner's end it is level with, else the rounded foot;
		// nullopt when it falls past either end.
		std::optional<Vec2i64> footOnPartner(const Vec2i64& point, const Vec2i64& start, const Vec2i64& end) {
			const AgainstEnd atStart = againstEnd(point, start, end);
			const AgainstEnd atEnd = againstEnd(point, end, start);
			if (atStart == AgainstEnd::Past || atEnd == AgainstEnd::Past) {
				return std::nullopt;
			}
			if (atStart == AgainstEnd::Level) {
				return start;
			}
			if (atEnd == AgainstEnd::Level) {
				return end;
			}
			return footOnLine(point, start, end);
		}

		// Sign of cos squared between `direction` and `first` less that between `direction` and `second`: positive when
		// `first` is more in line with it. Compared as dot(direction, first)^2 |second|^2 against
		// dot(direction, second)^2 |first|^2, both times |second|^2 so compareSquareToProduct takes them. With every
		// component under 2^30 mm (over a thousand kilometres, far past any wall) each dot and squared length is under
		// 2^61 and fits an int64, and each of the three products is under 2^122 and fits an Int128.
		int inLineOrder(const Vec2i64& direction, const Vec2i64& first, const Vec2i64& second) {
			const auto dotOf = [](const Vec2i64& one, const Vec2i64& other) {
				return one.x * other.x + one.y * other.y;
			};
			const std::int64_t firstDot = dotOf(direction, first);
			const std::int64_t secondDot = dotOf(direction, second);
			const std::int64_t firstLengthSquared = dotOf(first, first);
			const std::int64_t secondLengthSquared = dotOf(second, second);
			return Int128::compareSquareToProduct(
				Int128::product(firstDot, secondLengthSquared),
				Int128::product(secondDot, secondDot),
				Int128::product(firstLengthSquared, secondLengthSquared)
			);
		}

		// One partner a free end could close against.
		struct EndCandidate {
			Int128			 distanceSquared;
			Vec2i64			 target;
			SeamClosureShape shape = SeamClosureShape::EndToEnd;
			std::size_t		 partner = 0;
			VertexId		 partnerEnd = kInvalidVertex;
		};

		// The nearer target, then the lower target point, then end to end before end against the side, then the
		// partner more in line with the free wall running along `outward`, then the lower segment id. Where a corner's
		// two walls give the same target at the same distance the wall in line with the free one takes it whatever
		// the turn.
		bool closerCandidate(
			const std::vector<StandingWall>& walls,
			const Vec2i64&					 outward,
			const EndCandidate&				 first,
			const EndCandidate&				 second
		) {
			if (first.distanceSquared != second.distanceSquared) {
				return first.distanceSquared < second.distanceSquared;
			}
			if (std::tie(first.target, first.shape) != std::tie(second.target, second.shape)) {
				return std::tie(first.target, first.shape) < std::tie(second.target, second.shape);
			}
			const StandingWall& firstPartner = walls[first.partner];
			const StandingWall& secondPartner = walls[second.partner];
			const int order = inLineOrder(outward, firstPartner.end - firstPartner.start, secondPartner.end - secondPartner.start);
			if (order != 0) {
				return order > 0;
			}
			return firstPartner.id < secondPartner.id;
		}

		// The walls near the seams, the foundations meeting, and the walls meeting at each vertex: what every closure
		// reads.
		struct SeamScene {
			const ConstructionWorld*								   world = nullptr;
			SeamWalls												   which = SeamWalls::Built;
			SegmentId												   takenAsBuilt = kInvalidSegment;
			const SeamNeighbourhood*								   neighbourhood = nullptr;
			std::vector<StandingWall>								   walls;
			std::unordered_map<SegmentId, std::size_t>				   indexOf;
			std::unordered_map<FoundationId, std::vector<std::size_t>> wallsOn;
			std::unordered_map<VertexId, std::vector<std::size_t>>	   wallsAt;
			// The square of the sine of the junction angle, the least a wall end meets the seam's edge at.
			double junctionSineSquared = 0.0;

			// The walls standing at `vertex`, near a seam or not: a back to back stretch may end far along the seam.
			[[nodiscard]] std::size_t degree(VertexId vertex) const {
				const Vertex* joint = world->getVertex(vertex);
				if (joint == nullptr) {
					return 0;
				}
				return static_cast<std::size_t>(std::ranges::count_if(joint->segments, [this](SegmentId id) {
					const WallSegment* segment = world->getSegment(id);
					return segment != nullptr && standingHalf(*world, *segment, which, takenAsBuilt).has_value();
				}));
			}

			// The walls on `foundation` near its seams; empty for none.
			[[nodiscard]] const std::vector<std::size_t>& wallsOnFoundation(FoundationId foundation) const {
				static const std::vector<std::size_t> kNone;
				const auto							  standing = wallsOn.find(foundation);
				return standing == wallsOn.end() ? kNone : standing->second;
			}
		};

		SeamScene
		seamScene(const ConstructionWorld& world, const SeamNeighbourhood& neighbourhood, SeamWalls which, SegmentId takenAsBuilt) {
			SeamScene scene{.world = &world, .which = which, .takenAsBuilt = takenAsBuilt, .neighbourhood = &neighbourhood};
			if (neighbourhood.empty()) {
				return scene;
			}
			const double junctionRadians =
				static_cast<double>(assets::ConstructionRegistry::Get().constraints().minWallJunctionAngleDegrees) * std::numbers::pi /
				180.0;
			scene.junctionSineSquared = std::sin(junctionRadians) * std::sin(junctionRadians);
			scene.walls = standingWalls(world, neighbourhood, which, takenAsBuilt);
			for (std::size_t index = 0; index < scene.walls.size(); ++index) {
				const StandingWall& wall = scene.walls[index];
				scene.indexOf[wall.id] = index;
				scene.wallsOn[wall.host].push_back(index);
				scene.wallsAt[wall.startVertex].push_back(index);
				scene.wallsAt[wall.endVertex].push_back(index);
			}
			return scene;
		}

		// Whether two directions are at least the junction angle apart, or as far from opposite.
		bool atJunctionAngle(const SeamScene& scene, const Vec2i64& first, const Vec2i64& second) {
			const double crossValue = cross(first, second).toDouble();
			return crossValue * crossValue >= scene.junctionSineSquared * dot(first, first).toDouble() * dot(second, second).toDouble();
		}

		// Whether the end of a wall at `endPoint`, coming from `otherEnd`, faces the seam with `neighbour`: within a
		// flush wall's reach of an edge of its outline that the wall meets at the junction angle or more.
		bool facesSeam(
			const SeamScene&	  scene,
			const Vec2i64&		  endPoint,
			const Vec2i64&		  otherEnd,
			std::int64_t		  half,
			const geometry::RegionRings& neighbour
		) {
			const std::int64_t reach = half + kSafetyMm + kSeamSlackMm;
			const Vec2i64	   direction = endPoint - otherEnd;
			for (const geometry::Ring& ring : neighbour) {
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					const Vec2i64& edgeStart = ring[edge];
					const Vec2i64& edgeEnd = ring[(edge + 1) % ring.size()];
					if (geometry::withinDistanceOfSegment(endPoint, edgeStart, edgeEnd, reach) &&
						atJunctionAngle(scene, direction, edgeEnd - edgeStart)) {
						return true;
					}
				}
			}
			return false;
		}

		// Whether the wall lies flush along an edge of its host at `place` on it: both ends within a flush wall's reach of
		// that edge's line, and its middle or `place` beside the edge itself. An end at a reflex corner's inset lies past the
		// edge's end, and a wall that ran on where two foundations became one can have its middle past it.
		bool flushAlongAnEdge(const StandingWall& wall, const geometry::RegionRings& host, const Vec2i64& place) {
			const std::int64_t reach = wall.half + kSafetyMm + kSeamSlackMm;
			const Vec2i64	   middle = middleOf(wall.start, wall.end);
			for (const geometry::Ring& ring : host) {
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					const Vec2i64& edgeStart = ring[edge];
					const Vec2i64& edgeEnd = ring[(edge + 1) % ring.size()];
					if (lineDistanceWithin(wall.start, edgeStart, edgeEnd, 0, reach) &&
						lineDistanceWithin(wall.end, edgeStart, edgeEnd, 0, reach) &&
						(geometry::withinDistanceOfSegment(middle, edgeStart, edgeEnd, reach) ||
						 geometry::withinDistanceOfSegment(place, edgeStart, edgeEnd, reach))) {
						return true;
					}
				}
			}
			return false;
		}

		// The closure a free end makes with the nearest partner it can close against, if any.
		std::optional<SeamClosure>
		endClosure(const ConstructionWorld& world, const SeamScene& scene, const StandingWall& wall, bool atStart) {
			const Vec2i64					 endPoint = atStart ? wall.start : wall.end;
			const Vec2i64					 otherEnd = atStart ? wall.end : wall.start;
			const VertexId					 endVertex = atStart ? wall.startVertex : wall.endVertex;
			const std::vector<FoundationId>& partners = scene.neighbourhood->partnersOf(wall.host);
			const Vec2i64					 outward = endPoint - otherEnd;
			const std::array<Vec2i64, 2>	 cap = capCorners(endPoint, otherEnd, wall.half);
			std::optional<EndCandidate>		 best;
			const auto						 consider = [&](const EndCandidate& candidate) {
				  if (!best || closerCandidate(scene.walls, outward, candidate, *best)) {
					  best = candidate;
				  }
			};
			for (const FoundationId neighbourId : partners) {
				const geometry::RegionRings neighbour = scene.neighbourhood->outline(neighbourId);
				if (!facesSeam(scene, endPoint, otherEnd, wall.half, neighbour)) {
					continue;
				}
				for (const std::size_t partnerIndex : scene.wallsOnFoundation(neighbourId)) {
					const StandingWall& partner = scene.walls[partnerIndex];
					// A free end closes against a wall's side where it can: flush along an edge, within reach, its foot on
					// the wall or level with an end.
					const std::int64_t	   sideReach = (wall.half + kSafetyMm) + (kSafetyMm + partner.half) + kSeamSlackMm;
					std::optional<Vec2i64> sideFoot;
					if (geometry::withinDistanceOfSegment(endPoint, partner.start, partner.end, sideReach)) {
						sideFoot = footOnPartner(endPoint, partner.start, partner.end);
						if (sideFoot && !flushAlongAnEdge(partner, neighbour, *sideFoot)) {
							sideFoot.reset();
						}
					}
					for (const bool partnerAtStart : {true, false}) {
						const Vec2i64	 partnerEnd = partnerAtStart ? partner.start : partner.end;
						const Vec2i64	 partnerOther = partnerAtStart ? partner.end : partner.start;
						const AgainstEnd against = againstEnd(endPoint, partnerEnd, partnerOther);
						// End to end with an end it stands past, or one it is level with where it cannot close against
						// the side instead.
						if (dot(partnerEnd - endPoint, outward).sign() <= 0 || against == AgainstEnd::Short ||
							(against == AgainstEnd::Level && sideFoot)) {
							continue;
						}
						const std::int64_t			 reach = (wall.half + kSafetyMm) + (partner.half + kSafetyMm) + kSeamSlackMm;
						const std::array<Vec2i64, 2> partnerCap = capCorners(partnerEnd, partnerOther, partner.half);
						if (!capsWithin(cap, partnerCap, reach) || !capOverlapsSideways(endPoint, otherEnd, wall.half, partnerCap)) {
							continue;
						}
						consider(
							{.distanceSquared = dot(partnerEnd - endPoint, partnerEnd - endPoint),
							 .target = partnerEnd,
							 .shape = SeamClosureShape::EndToEnd,
							 .partner = partnerIndex,
							 .partnerEnd = partnerAtStart ? partner.startVertex : partner.endVertex}
						);
					}
					if (!sideFoot) {
						continue;
					}
					consider(
						{.distanceSquared = dot(*sideFoot - endPoint, *sideFoot - endPoint),
						 .target = *sideFoot,
						 .shape = SeamClosureShape::EndToWallSide,
						 .partner = partnerIndex}
					);
				}
			}
			if (!best) {
				return std::nullopt;
			}
			const StandingWall&	 partner = scene.walls[best->partner];
			std::vector<Vec2i64> points;
			addCapAndBacking(points, endPoint, otherEnd, wall.half);
			if (best->shape == SeamClosureShape::EndToEnd) {
				addCapAndBacking(points, best->target, best->partnerEnd == partner.startVertex ? partner.end : partner.start, partner.half);
				// The free cap's feet on each wall flush along its foundation's edge at the corner it closes on: the
				// hull then covers the corner beside the free wall's outer face whatever the walls' thicknesses. On
				// the wall's segment, so a foot never lands out past the wall's end and off the foundations.
				for (const std::size_t atCorner : scene.wallsAt.at(best->partnerEnd)) {
					const StandingWall& cornerWall = scene.walls[atCorner];
					if (!flushAlongAnEdge(cornerWall, scene.neighbourhood->outline(cornerWall.host), best->target)) {
						continue;
					}
					for (const Vec2i64& corner : cap) {
						points.push_back(footOnSegment(corner, cornerWall.start, cornerWall.end));
					}
				}
			} else {
				for (const Vec2i64& corner : cap) {
					points.push_back(footOnLine(corner, partner.start, partner.end));
				}
				// A foot at the partner's end: its cap's corners too, so the hull bevels the corner as end to end does
				// and the partner's band stands proud of it nowhere.
				for (const auto& [partnerEnd, partnerOther] :
					 {std::pair{partner.start, partner.end}, std::pair{partner.end, partner.start}}) {
					if (best->target == partnerEnd) {
						for (const Vec2i64& corner : capCorners(partnerEnd, partnerOther, partner.half)) {
							points.push_back(corner);
						}
					}
				}
			}
			return SeamClosure{
				.shape = best->shape,
				.wall = wall.id,
				.partner = partner.id,
				.end = endVertex,
				.partnerEnd = best->partnerEnd,
				.links = {{.from = endPoint, .to = best->target, .fromWall = wall.id, .toWall = partner.id}},
				.fill = geometry::convexHull(std::move(points)),
			};
		}

		// Whether `point`'s projection on the line from `lineStart` along `direction` falls within the segment.
		bool projectsWithin(const Vec2i64& point, const Vec2i64& lineStart, const Vec2i64& direction) {
			const Int128 projection = dot(point - lineStart, direction);
			return projection.sign() >= 0 && projection <= dot(direction, direction);
		}

		// The closure of two flush walls back to back across the seam, if they are: on opposite sides of it, both ends of
		// the shorter a flush pair's distance from the longer's centre line (so the two run side by side; a short wall's own
		// line, millimetres off at its ends, says little of what is metres away), overlapping along it.
		std::optional<SeamClosure>
		backToBackClosure(const ConstructionWorld& world, const SeamScene& scene, const StandingWall& first, const StandingWall& second) {
			const Vec2i64	   direction = first.end - first.start;
			const Vec2i64	   otherDirection = second.end - second.start;
			const std::int64_t apart = first.half + second.half + 2 * kSafetyMm;
			const bool		   firstLonger = dot(direction, direction) >= dot(otherDirection, otherDirection);
			const StandingWall& longer = firstLonger ? first : second;
			const StandingWall& shorter = firstLonger ? second : first;
			for (const Vec2i64& point : {shorter.start, shorter.end}) {
				if (!lineDistanceWithin(point, longer.start, longer.end, apart - kBackToBackNearerMm, apart + kSeamSlackMm)) {
					return std::nullopt;
				}
			}
			const bool beside =
				projectsWithin(second.start, first.start, direction) || projectsWithin(second.end, first.start, direction) ||
				projectsWithin(first.start, second.start, otherDirection) || projectsWithin(first.end, second.start, otherDirection);
			if (!beside) {
				return std::nullopt;
			}
			// The stretch along `first` where the two lie beside each other, in millimetres from its start. An end of
			// that stretch at a wall's junction carries the fill on to the corner's outer face, so the slot is solid
			// up to the foundations' outline.
			const double length = lengthOf(direction);
			const auto	 alongFirst = [&](const Vec2i64& point) {
				  return dot(point - first.start, direction).toDouble() / length;
			};
			const auto junctionReach = [&scene](VertexId vertex, std::int64_t half) {
				return scene.degree(vertex) >= 2 ? static_cast<double>(half + kSafetyMm) : 0.0;
			};
			struct StretchEnd {
				double position = 0.0;
				double reach = 0.0;
			};
			const std::array<StretchEnd, 4> ends{{
				{0.0, junctionReach(first.startVertex, first.half)},
				{length, junctionReach(first.endVertex, first.half)},
				{alongFirst(second.start), junctionReach(second.startVertex, second.half)},
				{alongFirst(second.end), junctionReach(second.endVertex, second.half)},
			}};
			const double					low = std::max(0.0, std::min(ends[2].position, ends[3].position));
			const double					high = std::min(length, std::max(ends[2].position, ends[3].position));
			if (!(high > low)) {
				return std::nullopt;
			}
			// The two lie on either side of the seam: where they are side by side, neither is on the other's foundation. A
			// wall that ran on where two foundations became one can lie on it elsewhere.
			const Vec2i64 onFirst = along(first.start, direction, (low + high) * 0.5);
			const Vec2i64 onSecond = footOnLine(onFirst, second.start, second.end);
			if (geometry::pointInRegion(onSecond, scene.neighbourhood->outline(first.host)) == geometry::PointInPolygon::Inside ||
				geometry::pointInRegion(onFirst, scene.neighbourhood->outline(second.host)) == geometry::PointInPolygon::Inside) {
				return std::nullopt;
			}
			double lowReach = 0.0;
			double highReach = 0.0;
			for (const StretchEnd& end : ends) {
				if (end.position == low) {
					lowReach = std::max(lowReach, end.reach);
				}
				if (end.position == high) {
					highReach = std::max(highReach, end.reach);
				}
			}
			// A cap across the slot at each end of the stretch, from `first`'s centre line to its foot on `second`'s.
			const auto cap = [&](double position) {
				const Vec2i64 from = ontoNearEnd(along(first.start, direction, position), first.start, first.end);
				return SeamLink{
					.from = from,
					.to = ontoNearEnd(footOnLine(from, second.start, second.end), second.start, second.end),
					.fromWall = first.id,
					.toWall = second.id,
				};
			};
			const Vec2i64 lowPoint = along(first.start, direction, low - lowReach);
			const Vec2i64 highPoint = along(first.start, direction, high + highReach);
			return SeamClosure{
				.shape = SeamClosureShape::BackToBack,
				.wall = std::min(first.id, second.id),
				.partner = std::max(first.id, second.id),
				.links = {cap(low), cap(high)},
				.fill = geometry::convexHull(
					{lowPoint, highPoint, footOnLine(lowPoint, second.start, second.end), footOnLine(highPoint, second.start, second.end)}
				),
			};
		}

		// The ends of walls on `host` standing flush at the corner `index` of ring `ringIndex` of its outline: the first in the world's order,
		// and those that did before a merge changed the corner.
		std::vector<VertexId> endsAtCorner(
			const SeamScene& scene, FoundationId host, const geometry::RegionRings& outline, std::size_t ringIndex, std::size_t index
		) {
			std::vector<VertexId> ends;
			for (const std::size_t wallIndex : scene.wallsOnFoundation(host)) {
				const StandingWall& wall = scene.walls[wallIndex];
				const Vec2i64		flush = outerFaceFlushCorner(outline, ringIndex, index, wall.half);
				for (const auto& [vertex, point] : {std::pair{wall.startVertex, wall.start}, std::pair{wall.endVertex, wall.end}}) {
					if (ends.empty() && withinDistance(point, flush, kSeamSlackMm)) {
						ends.push_back(vertex);
					}
				}
			}
			for (const std::size_t wallIndex : scene.wallsOnFoundation(host)) {
				for (const VertexId id : {scene.walls[wallIndex].startVertex, scene.walls[wallIndex].endVertex}) {
					const Vertex& vertex = *scene.world->getVertex(id);
					if (vertex.formerCorner && std::ranges::find(ends, id) == ends.end() &&
						withinDistance(scene.world->structureFrame(vertex.structure).millimeters(*vertex.formerCorner), outline[ringIndex][index], kFoundationTouchToleranceMm)) {
						ends.push_back(id);
					}
				}
			}
			return ends;
		}

		// Where two wall ends flush with the line their foundations share, one either side of it, stand slantwise across it
		// as at the corners of two foundations that touch at a point: such a pinch stays closed when one of the two grows
		// along the line and has a corner there no more. How far apart along the line depends on the corner's angle where one
		// end is still at a corner of its foundation (`atCorner`).
		std::optional<Vec2i64> pinchBetween(
			const Vec2i64&				 mine,
			std::int64_t				 myHalf,
			const geometry::RegionRings& outline,
			const Vec2i64&				 theirs,
			std::int64_t				 theirHalf,
			const geometry::RegionRings& otherOutline,
			bool						 atCorner
		) {
			const std::int64_t square = myHalf + theirHalf + 2 * kSafetyMm;
			const std::int64_t apart = atCorner ? 2 * square : square + 2 * kSeamSlackMm;
			if (!withinDistance(mine, theirs, apart + square)) {
				return std::nullopt;
			}
			for (const geometry::Ring& ring : outline) {
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					const Vec2i64& start = ring[edge];
					const Vec2i64& end = ring[(edge + 1) % ring.size()];
					const Vec2i64  direction = end - start;
					const bool	   flush =
						cross(direction, mine - start).sign() > 0 && cross(direction, theirs - start).sign() < 0 &&
						lineDistanceWithin(mine, start, end, myHalf + kSafetyMm - kSeamSlackMm, myHalf + kSafetyMm + kSeamSlackMm) &&
						lineDistanceWithin(theirs, start, end, theirHalf + kSafetyMm - 2 * kSeamSlackMm, theirHalf + kSafetyMm + 2 * kSeamSlackMm);
					if (!flush || std::abs(footFraction(mine, start, end) - footFraction(theirs, start, end)) * lengthOf(direction) > static_cast<double>(apart)) {
						continue;
					}
					// Between their outer corners: nearer the thinner wall's end.
					const Vec2i64 between = theirs - mine;
					const double  share = static_cast<double>(myHalf + kSafetyMm) / static_cast<double>(square);
					const Vec2i64 pinch = footOnLine(along(mine, between, share * lengthOf(between)), start, end);
					if (geometry::vertexTouchesRegion(pinch, outline, kFoundationTouchToleranceMm) &&
						geometry::vertexTouchesRegion(pinch, otherOutline, kFoundationTouchToleranceMm)) {
						return pinch;
					}
				}
			}
			return std::nullopt;
		}

		// Two wall ends flush at the corner where `host` and `neighbour` touch at a point, or that stand so across a line they
		// share, free or junctions, the pinch between their bands' outer corners closed, unless a closure already joins a wall
		// at one to a wall at the other.
		void addCornerClosures(
			const ConstructionWorld&  world,
			const SeamScene&		  scene,
			FoundationId			  host,
			FoundationId			  neighbour,
			std::vector<SeamClosure>& closures
		) {
			const geometry::RegionRings outline = scene.neighbourhood->outline(host);
			const geometry::RegionRings otherOutline = scene.neighbourhood->outline(neighbour);
			const auto					close = [&](const Vec2i64& pinch, VertexId mine, VertexId theirs) {
				const std::vector<std::size_t>& atMine = scene.wallsAt.at(mine);
				const std::vector<std::size_t>& atTheirs = scene.wallsAt.at(theirs);
				const auto						isAt = [&scene](const std::vector<std::size_t>& walls, SegmentId id) {
					 return std::ranges::any_of(walls, [&](std::size_t wall) { return scene.walls[wall].id == id; });
				};
				const bool joined = std::ranges::any_of(closures, [&](const SeamClosure& closure) {
					return (isAt(atMine, closure.wall) && isAt(atTheirs, closure.partner)) ||
						   (isAt(atTheirs, closure.wall) && isAt(atMine, closure.partner));
				});
				if (joined) {
					return;
				}
				std::vector<Vec2i64> points{pinch};
				SegmentId			 lowestMine = kInvalidSegment;
				SegmentId			 lowestTheirs = kInvalidSegment;
				for (const auto& [vertex, walls, lowest] :
					 {std::tuple{mine, &atMine, &lowestMine}, std::tuple{theirs, &atTheirs, &lowestTheirs}}) {
					for (const std::size_t wallIndex : *walls) {
						const StandingWall& wall = scene.walls[wallIndex];
						const bool			atStart = wall.startVertex == vertex;
						for (const Vec2i64& corner :
							 capCorners(atStart ? wall.start : wall.end, atStart ? wall.end : wall.start, wall.half)) {
							points.push_back(corner);
						}
						*lowest = *lowest == kInvalidSegment ? wall.id : std::min(*lowest, wall.id);
					}
				}
				closures.push_back(
					{.shape = SeamClosureShape::CornerToCorner,
					 .wall = lowestMine,
					 .partner = lowestTheirs,
					 .end = mine,
					 .partnerEnd = theirs,
					 .links =
						 {{scene.walls[atMine.front()].startVertex == mine ? scene.walls[atMine.front()].start
																		   : scene.walls[atMine.front()].end,
						   scene.walls[atTheirs.front()].startVertex == theirs ? scene.walls[atTheirs.front()].start
																			   : scene.walls[atTheirs.front()].end,
						   lowestMine,
						   lowestTheirs}},
					 .fill = geometry::convexHull(std::move(points))}
				);
			};
			const auto closeRings = [&](std::size_t ringIndex, std::size_t otherRingIndex) {
				const geometry::Ring& ring = outline[ringIndex];
				const geometry::Ring& other = otherOutline[otherRingIndex];
				for (std::size_t index = 0; index < ring.size(); ++index) {
					for (std::size_t otherIndex = 0; otherIndex < other.size(); ++otherIndex) {
						if (!withinDistance(ring[index], other[otherIndex], kFoundationTouchToleranceMm)) {
							continue;
						}
						for (const VertexId mine : endsAtCorner(scene, host, outline, ringIndex, index)) {
							for (const VertexId theirs : endsAtCorner(scene, neighbour, otherOutline, otherRingIndex, otherIndex)) {
								close(ring[index], mine, theirs);
							}
						}
					}
				}
			};
			for (std::size_t ringIndex = 0; ringIndex < outline.size(); ++ringIndex) {
				for (std::size_t otherRingIndex = 0; otherRingIndex < otherOutline.size(); ++otherRingIndex) {
					closeRings(ringIndex, otherRingIndex);
				}
			}
			for (const std::size_t first : scene.wallsOnFoundation(host)) {
				const StandingWall& wall = scene.walls[first];
				for (const std::size_t second : scene.wallsOnFoundation(neighbour)) {
					const StandingWall& partner = scene.walls[second];
					if (!boxesWithin(wall.box, partner.box, 2 * (wall.half + partner.half + 2 * kSafetyMm))) {
						continue;
					}
					for (const auto& [mine, mineAt] : {std::pair{wall.startVertex, wall.start}, std::pair{wall.endVertex, wall.end}}) {
						for (const auto& [theirs, theirsAt] :
							 {std::pair{partner.startVertex, partner.start}, std::pair{partner.endVertex, partner.end}}) {
							if (!withinDistance(mineAt, theirsAt, 3 * (wall.half + partner.half + 2 * kSafetyMm))) {
								continue;
							}
							const bool atCorner = cornerFlushAt(outline, mineAt, wall.half) || cornerFlushAt(otherOutline, theirsAt, partner.half);
							if (const auto pinch = pinchBetween(mineAt, wall.half, outline, theirsAt, partner.half, otherOutline, atCorner)) {
								close(*pinch, mine, theirs);
							}
						}
					}
				}
			}
		}

		std::vector<SeamClosure> closuresOf(const ConstructionWorld& world, const SeamScene& scene) {
			std::vector<SeamClosure> closures;
			if (scene.walls.empty()) {
				return closures;
			}
			for (const StandingWall& wall : scene.walls) {
				if (scene.neighbourhood->partnersOf(wall.host).empty()) {
					continue;
				}
				for (const bool atStart : {true, false}) {
					if (scene.degree(atStart ? wall.startVertex : wall.endVertex) != 1) {
						continue;
					}
					if (std::optional<SeamClosure> closure = endClosure(world, scene, wall, atStart)) {
						closures.push_back(std::move(*closure));
					}
				}
			}
			// Two free ends that take each other close the seam once.
			std::set<std::pair<VertexId, VertexId>> endToEnd;
			for (const SeamClosure& closure : closures) {
				if (closure.shape == SeamClosureShape::EndToEnd) {
					endToEnd.insert({closure.end, closure.partnerEnd});
				}
			}
			std::erase_if(closures, [&endToEnd](const SeamClosure& closure) {
				return closure.shape == SeamClosureShape::EndToEnd && closure.partnerEnd < closure.end &&
					   endToEnd.contains({closure.partnerEnd, closure.end});
			});
			for (const auto& [host, neighbours] : scene.neighbourhood->allPartners()) {
				for (const FoundationId neighbour : neighbours) {
					if (neighbour < host) {
						continue;
					}
					for (const std::size_t first : scene.wallsOnFoundation(host)) {
						for (const std::size_t second : scene.wallsOnFoundation(neighbour)) {
							if (!boxesWithin(scene.walls[first].box, scene.walls[second].box, kBackToBackBandGapMm)) {
								continue;
							}
							if (std::optional<SeamClosure> closure =
									backToBackClosure(world, scene, scene.walls[first], scene.walls[second])) {
								closures.push_back(std::move(*closure));
							}
						}
					}
				}
			}
			for (const auto& [host, neighbours] : scene.neighbourhood->allPartners()) {
				for (const FoundationId neighbour : neighbours) {
					if (neighbour > host && !scene.wallsOnFoundation(host).empty() && !scene.wallsOnFoundation(neighbour).empty()) {
						addCornerClosures(world, scene, host, neighbour, closures);
					}
				}
			}
			std::ranges::sort(closures, [](const SeamClosure& first, const SeamClosure& second) {
				return std::tuple(first.shape, first.wall, first.partner, first.end) <
					   std::tuple(second.shape, second.wall, second.partner, second.end);
			});
			return closures;
		}

		VertexId rootOf(std::unordered_map<VertexId, VertexId>& parent, VertexId vertex) {
			auto entry = parent.try_emplace(vertex, vertex).first;
			while (entry->second != vertex) {
				vertex = entry->second;
				entry = parent.try_emplace(vertex, vertex).first;
			}
			return vertex;
		}

		// The vertices the closures join, each to one root: built once per seamState and read by every pair.
		std::unordered_map<VertexId, VertexId> closureRoots(const SeamScene& scene, const std::vector<SeamClosure>& closures) {
			std::unordered_map<VertexId, VertexId> parent;
			const auto							   join = [&parent](VertexId one, VertexId other) {
				parent[rootOf(parent, one)] = rootOf(parent, other);
			};
			for (const SeamClosure& closure : closures) {
				switch (closure.shape) {
					case SeamClosureShape::EndToEnd:
					case SeamClosureShape::CornerToCorner:
						join(closure.end, closure.partnerEnd);
						break;
					case SeamClosureShape::EndToWallSide:
						join(closure.end, scene.walls[scene.indexOf.at(closure.partner)].startVertex);
						break;
					case SeamClosureShape::BackToBack:
						join(
							scene.walls[scene.indexOf.at(closure.wall)].startVertex,
							scene.walls[scene.indexOf.at(closure.partner)].startVertex
						);
						break;
				}
			}
			std::unordered_map<VertexId, VertexId> roots;
			for (const auto& [vertex, ignored] : parent) {
				roots[vertex] = rootOf(parent, vertex);
			}
			return roots;
		}

		// Whether `first` and `second` connect through the closures (`roots`) and shared vertices, walking only along
		// walls whose bands come within `clearanceMm` of both.
		bool connectedNearby(
			const SeamScene&							  scene,
			const std::unordered_map<VertexId, VertexId>& roots,
			const StandingWall&							  first,
			const StandingWall&							  second,
			std::int64_t								  clearanceMm
		) {
			const auto rootThroughClosures = [&roots](VertexId vertex) {
				const auto joined = roots.find(vertex);
				return joined == roots.end() ? vertex : joined->second;
			};
			std::unordered_map<VertexId, VertexId> parent;
			for (const StandingWall& wall : scene.walls) {
				const bool nearBoth =
					&wall == &first || &wall == &second ||
					(boxesWithin(wall.box, first.box, clearanceMm) && boxesWithin(wall.box, second.box, clearanceMm) &&
					 bandsCloserThan(wall.band, first.band, clearanceMm) && bandsCloserThan(wall.band, second.band, clearanceMm));
				if (nearBoth) {
					parent[rootOf(parent, rootThroughClosures(wall.startVertex))] = rootOf(parent, rootThroughClosures(wall.endVertex));
				}
			}
			return rootOf(parent, rootThroughClosures(first.startVertex)) == rootOf(parent, rootThroughClosures(second.startVertex));
		}

	} // namespace

	namespace {

		bool outlinesTouch(const geometry::RegionRings& first, const geometry::RegionRings& second) {
			const auto cornerOn = [](const geometry::RegionRings& corners, const geometry::RegionRings& outline) {
				return std::any_of(corners.begin(), corners.end(), [&outline](const geometry::Ring& ring) {
					return std::ranges::any_of(ring, [&outline](const Vec2i64& corner) {
						return geometry::vertexTouchesRegion(corner, outline, kFoundationTouchToleranceMm);
					});
				});
			};
			return cornerOn(first, second) || cornerOn(second, first);
		}

		bool partnersByRecord(const Foundation& first, const Foundation& second) {
			return first.id != second.id && first.mergeTarget != second.id && second.mergeTarget != first.id;
		}

	} // namespace

	bool areSeamPartners(const world::Frame& frame, const ConstructionWorld& world, const Foundation& first, const Foundation& second) {
		if (!partnersByRecord(first, second)) {
			return false;
		}
		const std::optional<geometry::RegionPolygon> firstOutline = inFrame(frame, world, first);
		const std::optional<geometry::RegionPolygon> secondOutline = inFrame(frame, world, second);
		return firstOutline && secondOutline && outlinesTouch(*firstOutline, *secondOutline);
	}

	bool bandsCloserThan(const geometry::RegionRings& first, const geometry::RegionRings& second, std::int64_t thresholdMm) {
		const auto cornerNear = [thresholdMm](const geometry::Ring& corners, const geometry::Ring& edges) {
			for (const Vec2i64& corner : corners) {
				for (std::size_t k = 0; k < edges.size(); ++k) {
					if (geometry::closerThanToSegment(corner, edges[k], edges[(k + 1) % edges.size()], thresholdMm)) {
						return true;
					}
				}
			}
			return false;
		};
		for (const geometry::Ring& ring : first) {
			for (const geometry::Ring& other : second) {
				if (cornerNear(ring, other) || cornerNear(other, ring)) {
					return true;
				}
			}
		}
		return false;
	}

	SeamNeighbourhood::SeamNeighbourhood(const ConstructionWorld& world, const StructureGroup& structure, std::int64_t reachMm)
		: structure_(structure),
		  reach(reachMm) {
		struct Outline {
			Box					  box;
			const Foundation*	  foundation;
			const geometry::RegionPolygon* region;
		};
		for (const Foundation& foundation : world.foundations()) {
			if (!structure.holdsFoundation(foundation.id)) {
				continue;
			}
			if (std::optional<geometry::RegionPolygon> region = inFrame(structure.frame, world, foundation); region && !region->outer.empty()) {
				outlines.emplace(foundation.id, std::move(*region));
			}
		}
		std::vector<Outline> boxes;
		boxes.reserve(outlines.size());
		for (const Foundation& foundation : world.foundations()) {
			if (const auto found = outlines.find(foundation.id); found != outlines.end()) {
				boxes.push_back({boxOf(found->second.outer), &foundation, &found->second});
			}
		}
		std::ranges::sort(boxes, [](const Outline& first, const Outline& second) { return first.box.low.x < second.box.low.x; });
		for (std::size_t i = 0; i < boxes.size(); ++i) {
			for (std::size_t j = i + 1; j < boxes.size() && boxes[j].box.low.x <= boxes[i].box.high.x + kFoundationTouchToleranceMm; ++j) {
				if (!boxesWithin(boxes[i].box, boxes[j].box, kFoundationTouchToleranceMm) ||
					!partnersByRecord(*boxes[i].foundation, *boxes[j].foundation) || !outlinesTouch(*boxes[i].region, *boxes[j].region)) {
					continue;
				}
				pairs.push_back(
					{.firstLow = boxes[i].box.low, .firstHigh = boxes[i].box.high, .secondLow = boxes[j].box.low, .secondHigh = boxes[j].box.high}
				);
				partners[boxes[i].foundation->id].push_back(boxes[j].foundation->id);
				partners[boxes[j].foundation->id].push_back(boxes[i].foundation->id);
			}
		}
		for (auto& [foundation, meeting] : partners) {
			std::ranges::sort(meeting);
		}
	}

	const geometry::RegionPolygon& SeamNeighbourhood::outline(FoundationId foundation) const {
		static const geometry::RegionPolygon kNone;
		const auto							 found = outlines.find(foundation);
		return found == outlines.end() ? kNone : found->second;
	}

	const std::vector<FoundationId>& SeamNeighbourhood::partnersOf(FoundationId foundation) const {
		static const std::vector<FoundationId> kNone;
		const auto							   meeting = partners.find(foundation);
		return meeting == partners.end() ? kNone : meeting->second;
	}

	bool SeamNeighbourhood::reaches(const geometry::Vec2i64& low, const geometry::Vec2i64& high) const {
		const Box box{low, high};
		return std::ranges::any_of(pairs, [&](const MeetingPair& pair) {
			return boxesWithin(box, {pair.firstLow, pair.firstHigh}, reach) && boxesWithin(box, {pair.secondLow, pair.secondHigh}, reach);
		});
	}

	std::vector<SeamClosure>
	seamClosures(const ConstructionWorld& world, const StructureGroup& structure, SeamWalls walls, SegmentId takenAsBuilt) {
		const SeamNeighbourhood neighbourhood(world, structure, sceneReachMm(0));
		return closuresOf(world, seamScene(world, neighbourhood, walls, takenAsBuilt));
	}

	BuiltSeamClosures::BuiltSeamClosures(const ConstructionWorld& world, const StructureGroup& structure)
		: world(&world),
		  neighbourhood(world, structure, sceneReachMm(0)),
		  closures(closuresOf(world, seamScene(world, neighbourhood, SeamWalls::Built, kInvalidSegment))) {}

	const std::vector<SeamClosure>& BuiltSeamClosures::takingAsBuilt(SegmentId segment, std::vector<SeamClosure>& scratch) const {
		const WallSegment*				  wall = world->getSegment(segment);
		const std::optional<Vec2i64>	  first = wall != nullptr ? vertexInFrame(neighbourhood.frame(), *world, wall->v0) : std::nullopt;
		const std::optional<Vec2i64>	  second = wall != nullptr ? vertexInFrame(neighbourhood.frame(), *world, wall->v1) : std::nullopt;
		const assets::ThicknessPreset* preset =
			wall != nullptr ? assets::ConstructionRegistry::Get().getThicknessPreset(wall->material, wall->thicknessPreset) : nullptr;
		if (wall == nullptr || isBuilt(*wall) || !neighbourhood.structure().holdsWall(segment) || !first || !second || preset == nullptr || preset->halfThicknessMm <= 0 || *first == *second) {
			return closures;
		}
		// A wall the scene leaves out, standing nowhere near a seam, leaves every closure as it is.
		const Box reach = reachBoxOf(*first, *second, preset->halfThicknessMm);
		if (!neighbourhood.reaches(reach.low, reach.high)) {
			return closures;
		}
		scratch = closuresOf(*world, seamScene(*world, neighbourhood, SeamWalls::Built, segment));
		return scratch;
	}

	SeamState seamState(const ConstructionWorld& world, const StructureGroup& structure, SeamWalls walls, std::int64_t clearanceMm) {
		const SeamNeighbourhood neighbourhood(world, structure, sceneReachMm(clearanceMm));
		const SeamScene			scene = seamScene(world, neighbourhood, walls, kInvalidSegment);
		SeamState				state{.closures = closuresOf(world, scene)};
		if (scene.walls.empty()) {
			return state;
		}
		const std::unordered_map<VertexId, VertexId> roots = closureRoots(scene, state.closures);

		for (const auto& [host, neighbours] : neighbourhood.allPartners()) {
			for (const FoundationId neighbour : neighbours) {
				if (neighbour < host) {
					continue;
				}
				for (const std::size_t first : scene.wallsOnFoundation(host)) {
					const StandingWall& wall = scene.walls[first];
					for (const std::size_t second : scene.wallsOnFoundation(neighbour)) {
						const StandingWall& other = scene.walls[second];
						if (!boxesWithin(wall.box, other.box, clearanceMm) ||
							!bandsCloserThan(wall.band, other.band, leastMeasuredMm(clearanceMm)) ||
							connectedNearby(scene, roots, wall, other, clearanceMm)) {
							continue;
						}
						state.unclosed.emplace_back(std::min(wall.id, other.id), std::max(wall.id, other.id));
					}
				}
			}
		}
		std::ranges::sort(state.unclosed);
		return state;
	}

	std::optional<Vec2i64> cornerFlushAt(const geometry::RegionRings& outline, const Vec2i64& end, std::int64_t halfThicknessMm) {
		for (std::size_t ring = 0; ring < outline.size(); ++ring) {
			for (std::size_t corner = 0; corner < outline[ring].size(); ++corner) {
				if (withinDistance(end, outerFaceFlushCorner(outline, ring, corner, halfThicknessMm), kSeamSlackMm)) {
					return outline[ring][corner];
				}
			}
		}
		return std::nullopt;
	}

	std::optional<std::pair<double, double>>
	seamClosureStretch(const ConstructionWorld& world, const world::Frame& frame, const SeamClosure& closure, SegmentId wallId) {
		const WallSegment* wall = world.getSegment(wallId);
		if (wall == nullptr || closure.fill.empty()) {
			return std::nullopt;
		}
		const auto meetsAt = [wall](VertexId vertex) {
			return wall->v0 == vertex || wall->v1 == vertex;
		};
		const bool atClosedCorner =
			(closure.shape == SeamClosureShape::EndToEnd && meetsAt(closure.partnerEnd)) ||
			(closure.shape == SeamClosureShape::CornerToCorner && (meetsAt(closure.end) || meetsAt(closure.partnerEnd)));
		if (closure.wall != wallId && closure.partner != wallId && !atClosedCorner) {
			return std::nullopt;
		}
		const std::optional<Vec2i64> first = vertexInFrame(frame, world, wall->v0);
		const std::optional<Vec2i64> second = vertexInFrame(frame, world, wall->v1);
		if (!first || !second) {
			return std::nullopt;
		}
		const Vec2i64 start = *first;
		const Vec2i64 direction = *second - start;
		const double  length = lengthOf(direction);
		if (length <= 0.0) {
			return std::nullopt;
		}
		double low = length;
		double high = 0.0;
		for (const Vec2i64& point : closure.fill) {
			const double position = dot(point - start, direction).toDouble() / length;
			low = std::min(low, position);
			high = std::max(high, position);
		}
		low = std::max(low, 0.0);
		high = std::min(high, length);
		if (!(high > low)) {
			return std::nullopt;
		}
		return std::pair{low, high};
	}

} // namespace construction
