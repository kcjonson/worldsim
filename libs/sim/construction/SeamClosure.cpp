#include "SeamClosure.h"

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

		// Whether two boxes come within `gap` of each other on both axes: false only when no two points of them can.
		bool boxesWithin(const Box& first, const Box& second, std::int64_t gap) {
			return first.low.x - gap <= second.high.x && second.low.x - gap <= first.high.x && first.low.y - gap <= second.high.y &&
				   second.low.y - gap <= first.high.y;
		}

		// A wall the closures read: its ends, half thickness, host, band, and the band's box.
		struct StandingWall {
			SegmentId	 id = kInvalidSegment;
			VertexId	 startVertex = kInvalidVertex;
			VertexId	 endVertex = kInvalidVertex;
			Vec2i64		 start;
			Vec2i64		 end;
			std::int64_t half = 0;
			FoundationId host = kInvalidFoundation;
			geometry::Ring band;
			Box			   box;
		};

		std::vector<StandingWall> standingWalls(const ConstructionWorld& world, SeamWalls which, SegmentId takenAsBuilt) {
			const auto&				  registry = assets::ConstructionRegistry::Get();
			std::vector<StandingWall> walls;
			for (const WallSegment& segment : world.segments()) {
				if (which == SeamWalls::Built && !isBuilt(segment) && segment.id != takenAsBuilt) {
					continue;
				}
				const Vertex*				   first = world.getVertex(segment.v0);
				const Vertex*				   second = world.getVertex(segment.v1);
				const assets::ThicknessPreset* preset = registry.getThicknessPreset(segment.material, segment.thicknessPreset);
				if (first == nullptr || second == nullptr || preset == nullptr || preset->halfThicknessMm <= 0 || first->pos == second->pos ||
					world.get(segment.hostFoundation) == nullptr) {
					continue;
				}
				geometry::Ring band = geometry::band(first->pos, second->pos, preset->halfThicknessMm);
				const Box	   box = boxOf(band);
				walls.push_back(
					{.id = segment.id,
					 .startVertex = segment.v0,
					 .endVertex = segment.v1,
					 .start = first->pos,
					 .end = second->pos,
					 .half = preset->halfThicknessMm,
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

		Vec2i64 rounded(double x, double y) {
			return {std::llround(x), std::llround(y)};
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
			return rounded(
				static_cast<double>(point.x) - static_cast<double>(direction.y) * scale,
				static_cast<double>(point.y) + static_cast<double>(direction.x) * scale
			);
		}

		Vec2i64 along(const Vec2i64& point, const Vec2i64& direction, double distance) {
			const double scale = distance / lengthOf(direction);
			return rounded(
				static_cast<double>(point.x) + static_cast<double>(direction.x) * scale,
				static_cast<double>(point.y) + static_cast<double>(direction.y) * scale
			);
		}

		// The foot of `point` on the line through `lineStart` and `lineEnd`, rounded.
		Vec2i64 footOnLine(const Vec2i64& point, const Vec2i64& lineStart, const Vec2i64& lineEnd) {
			const Vec2i64 direction = lineEnd - lineStart;
			const double  fraction = dot(point - lineStart, direction).toDouble() / dot(direction, direction).toDouble();
			return rounded(
				static_cast<double>(lineStart.x) + static_cast<double>(direction.x) * fraction,
				static_cast<double>(lineStart.y) + static_cast<double>(direction.y) * fraction
			);
		}

		// Whether `point`'s distance to the line through `lineStart` and `lineEnd` is within [low, high].
		bool lineDistanceWithin(const Vec2i64& point, const Vec2i64& lineStart, const Vec2i64& lineEnd, std::int64_t low, std::int64_t high) {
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
			const Vec2i64	   direction = endPoint - otherEnd;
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

		// One partner a free end could close against.
		struct EndCandidate {
			Int128			 distanceSquared;
			Vec2i64			 target;
			SeamClosureShape shape = SeamClosureShape::EndToEnd;
			Vec2i64			 partnerFarEnd; // breaks a tie between walls meeting at one partner end
			std::size_t		 partner = 0;
			VertexId		 partnerEnd = kInvalidVertex;
		};

		bool closerCandidate(const EndCandidate& first, const EndCandidate& second) {
			if (first.distanceSquared != second.distanceSquared) {
				return first.distanceSquared < second.distanceSquared;
			}
			return std::tie(first.target, first.shape, first.partnerFarEnd) < std::tie(second.target, second.shape, second.partnerFarEnd);
		}

		// The walls, their seam partners, and the walls meeting at each vertex: what every closure reads.
		struct SeamScene {
			std::vector<StandingWall>									walls;
			std::unordered_map<SegmentId, std::size_t>				   indexOf;
			std::map<FoundationId, std::vector<FoundationId>>			partners;
			std::unordered_map<FoundationId, std::vector<std::size_t>> wallsOn;
			std::unordered_map<VertexId, std::vector<std::size_t>>	   wallsAt;
			// The square of the sine of the junction angle, the least a wall end meets the seam's edge at.
			double junctionSineSquared = 0.0;

			[[nodiscard]] std::size_t degree(VertexId vertex) const {
				const auto at = wallsAt.find(vertex);
				return at == wallsAt.end() ? 0 : at->second.size();
			}
		};

		SeamScene seamScene(const ConstructionWorld& world, SeamWalls which, SegmentId takenAsBuilt) {
			SeamScene scene;
			const double junctionRadians =
				static_cast<double>(assets::ConstructionRegistry::Get().constraints().minWallJunctionAngleDegrees) * std::numbers::pi /
				180.0;
			scene.junctionSineSquared = std::sin(junctionRadians) * std::sin(junctionRadians);
			scene.walls = standingWalls(world, which, takenAsBuilt);
			std::vector<FoundationId> hosts;
			for (std::size_t index = 0; index < scene.walls.size(); ++index) {
				const StandingWall& wall = scene.walls[index];
				scene.indexOf[wall.id] = index;
				scene.wallsOn[wall.host].push_back(index);
				scene.wallsAt[wall.startVertex].push_back(index);
				scene.wallsAt[wall.endVertex].push_back(index);
				hosts.push_back(wall.host);
			}
			std::ranges::sort(hosts);
			hosts.erase(std::unique(hosts.begin(), hosts.end()), hosts.end());
			std::vector<Box> outlines;
			outlines.reserve(hosts.size());
			for (const FoundationId host : hosts) {
				outlines.push_back(boxOf(world.get(host)->ring));
			}
			for (std::size_t i = 0; i < hosts.size(); ++i) {
				for (std::size_t j = i + 1; j < hosts.size(); ++j) {
					if (boxesWithin(outlines[i], outlines[j], kFoundationTouchToleranceMm) &&
						areSeamPartners(*world.get(hosts[i]), *world.get(hosts[j]))) {
						scene.partners[hosts[i]].push_back(hosts[j]);
						scene.partners[hosts[j]].push_back(hosts[i]);
					}
				}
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
			const geometry::Ring& neighbour
		) {
			const std::int64_t reach = half + kSafetyMm + kSeamSlackMm;
			const Vec2i64	   direction = endPoint - otherEnd;
			for (std::size_t edge = 0; edge < neighbour.size(); ++edge) {
				const Vec2i64& edgeStart = neighbour[edge];
				const Vec2i64& edgeEnd = neighbour[(edge + 1) % neighbour.size()];
				if (geometry::withinDistanceOfSegment(endPoint, edgeStart, edgeEnd, reach) &&
					atJunctionAngle(scene, direction, edgeEnd - edgeStart)) {
					return true;
				}
			}
			return false;
		}

		// Whether the wall lies flush along an edge of its host: both ends within a flush wall's reach of that edge's
		// line, and its middle beside the edge itself. An end at a reflex corner's inset lies past the edge's end.
		bool flushAlongAnEdge(const StandingWall& wall, const geometry::Ring& host) {
			const std::int64_t reach = wall.half + kSafetyMm + kSeamSlackMm;
			const Vec2i64	   middle = middleOf(wall.start, wall.end);
			for (std::size_t edge = 0; edge < host.size(); ++edge) {
				const Vec2i64& edgeStart = host[edge];
				const Vec2i64& edgeEnd = host[(edge + 1) % host.size()];
				if (lineDistanceWithin(wall.start, edgeStart, edgeEnd, 0, reach) &&
					lineDistanceWithin(wall.end, edgeStart, edgeEnd, 0, reach) &&
					geometry::withinDistanceOfSegment(middle, edgeStart, edgeEnd, reach)) {
					return true;
				}
			}
			return false;
		}

		// The closure a free end makes with the nearest partner it can close against, if any.
		std::optional<SeamClosure> endClosure(const ConstructionWorld& world, const SeamScene& scene, const StandingWall& wall, bool atStart) {
			const Vec2i64  endPoint = atStart ? wall.start : wall.end;
			const Vec2i64  otherEnd = atStart ? wall.end : wall.start;
			const VertexId endVertex = atStart ? wall.startVertex : wall.endVertex;
			const auto	   partnersOf = scene.partners.find(wall.host);
			if (partnersOf == scene.partners.end()) {
				return std::nullopt;
			}
			const Vec2i64				 outward = endPoint - otherEnd;
			const std::array<Vec2i64, 2> cap = capCorners(endPoint, otherEnd, wall.half);
			std::optional<EndCandidate>	 best;
			const auto					 consider = [&best](const EndCandidate& candidate) {
				  if (!best || closerCandidate(candidate, *best)) {
					  best = candidate;
				  }
			};
			for (const FoundationId neighbourId : partnersOf->second) {
				const Foundation& neighbour = *world.get(neighbourId);
				if (!facesSeam(scene, endPoint, otherEnd, wall.half, neighbour.ring)) {
					continue;
				}
				const auto onNeighbour = scene.wallsOn.find(neighbourId);
				if (onNeighbour == scene.wallsOn.end()) {
					continue;
				}
				for (const std::size_t partnerIndex : onNeighbour->second) {
					const StandingWall& partner = scene.walls[partnerIndex];
					for (const bool partnerAtStart : {true, false}) {
						const Vec2i64 partnerEnd = partnerAtStart ? partner.start : partner.end;
						const Vec2i64 partnerOther = partnerAtStart ? partner.end : partner.start;
						if (dot(partnerEnd - endPoint, outward).sign() <= 0 || dot(endPoint - partnerEnd, partnerEnd - partnerOther).sign() <= 0) {
							continue;
						}
						const std::int64_t reach = (wall.half + kSafetyMm) + (partner.half + kSafetyMm) + kSeamSlackMm;
						const std::array<Vec2i64, 2> partnerCap = capCorners(partnerEnd, partnerOther, partner.half);
						if (!capsWithin(cap, partnerCap, reach) || !capOverlapsSideways(endPoint, otherEnd, wall.half, partnerCap)) {
							continue;
						}
						consider(
							{.distanceSquared = dot(partnerEnd - endPoint, partnerEnd - endPoint),
							 .target = partnerEnd,
							 .shape = SeamClosureShape::EndToEnd,
							 .partnerFarEnd = partnerOther,
							 .partner = partnerIndex,
							 .partnerEnd = partnerAtStart ? partner.startVertex : partner.endVertex}
						);
					}
					const Vec2i64 partnerDirection = partner.end - partner.start;
					const Int128  footAlong = dot(endPoint - partner.start, partnerDirection);
					if (footAlong.sign() < 0 || footAlong > dot(partnerDirection, partnerDirection) ||
						!flushAlongAnEdge(partner, neighbour.ring)) {
						continue;
					}
					const std::int64_t reach = (wall.half + kSafetyMm) + (kSafetyMm + partner.half) + kSeamSlackMm;
					if (!geometry::withinDistanceOfSegment(endPoint, partner.start, partner.end, reach)) {
						continue;
					}
					const Vec2i64 foot = ontoNearEnd(footOnLine(endPoint, partner.start, partner.end), partner.start, partner.end);
					consider(
						{.distanceSquared = dot(foot - endPoint, foot - endPoint),
						 .target = foot,
						 .shape = SeamClosureShape::EndToWallSide,
						 .partnerFarEnd = partner.end,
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
				addCapAndBacking(points, best->target, best->partnerFarEnd, partner.half);
			} else {
				for (const Vec2i64& corner : cap) {
					points.push_back(footOnLine(corner, partner.start, partner.end));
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

		// The closure of two flush walls back to back across the seam, if they are: on opposite sides of it, every end
		// of each a flush pair's distance from the other's centre line (so the two run side by side), overlapping along
		// it.
		std::optional<SeamClosure> backToBackClosure(
			const ConstructionWorld& world, const SeamScene& scene, const StandingWall& first, const StandingWall& second
		) {
			const Vec2i64	   direction = first.end - first.start;
			const Vec2i64	   otherDirection = second.end - second.start;
			const std::int64_t apart = first.half + second.half + 2 * kSafetyMm;
			for (const Vec2i64& point : {second.start, second.end}) {
				if (!lineDistanceWithin(point, first.start, first.end, apart - kSeamSlackMm, apart + kSeamSlackMm)) {
					return std::nullopt;
				}
			}
			for (const Vec2i64& point : {first.start, first.end}) {
				if (!lineDistanceWithin(point, second.start, second.end, apart - kSeamSlackMm, apart + kSeamSlackMm)) {
					return std::nullopt;
				}
			}
			const bool beside = projectsWithin(second.start, first.start, direction) || projectsWithin(second.end, first.start, direction) ||
								projectsWithin(first.start, second.start, otherDirection) || projectsWithin(first.end, second.start, otherDirection);
			if (!beside) {
				return std::nullopt;
			}
			// The two lie on either side of the seam: neither's middle on the other's foundation.
			if (geometry::pointInPolygon(middleOf(second.start, second.end), world.get(first.host)->ring) ==
					geometry::PointInPolygon::Inside ||
				geometry::pointInPolygon(middleOf(first.start, first.end), world.get(second.host)->ring) ==
					geometry::PointInPolygon::Inside) {
				return std::nullopt;
			}

			// The stretch along `first` where the two lie beside each other, in millimetres from its start. An end of
			// that stretch at a wall's junction carries the fill on to the corner's outer face, so the slot is solid
			// up to the foundations' outline.
			const double length = lengthOf(direction);
			const auto	 alongFirst = [&](const Vec2i64& point) { return dot(point - first.start, direction).toDouble() / length; };
			const auto	 junctionReach = [&scene](VertexId vertex, std::int64_t half) {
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
			const double low = std::max(0.0, std::min(ends[2].position, ends[3].position));
			const double high = std::min(length, std::max(ends[2].position, ends[3].position));
			if (!(high > low)) {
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

		// The junction on `host` whose walls stand flush at the corner `index` of its outline, if one does.
		std::optional<VertexId> junctionAtCorner(const SeamScene& scene, FoundationId host, const geometry::Ring& ring, std::size_t index) {
			const auto on = scene.wallsOn.find(host);
			if (on == scene.wallsOn.end()) {
				return std::nullopt;
			}
			for (const std::size_t wallIndex : on->second) {
				const StandingWall& wall = scene.walls[wallIndex];
				const Vec2i64		flush = outerFaceFlushCorner(ring, index, wall.half);
				for (const auto& [vertex, point] : {std::pair{wall.startVertex, wall.start}, std::pair{wall.endVertex, wall.end}}) {
					if (scene.degree(vertex) >= 2 && withinDistance(point, flush, kSeamSlackMm)) {
						return vertex;
					}
				}
			}
			return std::nullopt;
		}

		// Two junctions at a corner where `host` and `neighbour` touch at a point, the pinch between their bands' outer
		// corners closed, unless a closure already joins a wall at one to a wall at the other.
		void addCornerClosures(
			const ConstructionWorld&  world,
			const SeamScene&		  scene,
			FoundationId			  host,
			FoundationId			  neighbour,
			std::vector<SeamClosure>& closures
		) {
			const geometry::Ring& ring = world.get(host)->ring;
			const geometry::Ring& other = world.get(neighbour)->ring;
			for (std::size_t index = 0; index < ring.size(); ++index) {
				for (std::size_t otherIndex = 0; otherIndex < other.size(); ++otherIndex) {
					if (!withinDistance(ring[index], other[otherIndex], kFoundationTouchToleranceMm)) {
						continue;
					}
					const std::optional<VertexId> mine = junctionAtCorner(scene, host, ring, index);
					const std::optional<VertexId> theirs = junctionAtCorner(scene, neighbour, other, otherIndex);
					if (!mine || !theirs) {
						continue;
					}
					const std::vector<std::size_t>& atMine = scene.wallsAt.at(*mine);
					const std::vector<std::size_t>& atTheirs = scene.wallsAt.at(*theirs);
					const auto						isAt = [&scene](const std::vector<std::size_t>& walls, SegmentId id) {
						 return std::ranges::any_of(walls, [&](std::size_t wall) { return scene.walls[wall].id == id; });
					};
					const bool joined = std::ranges::any_of(closures, [&](const SeamClosure& closure) {
						return (isAt(atMine, closure.wall) && isAt(atTheirs, closure.partner)) ||
							   (isAt(atTheirs, closure.wall) && isAt(atMine, closure.partner));
					});
					if (joined) {
						continue;
					}
					std::vector<Vec2i64> points{ring[index]};
					SegmentId			 lowestMine = kInvalidSegment;
					SegmentId			 lowestTheirs = kInvalidSegment;
					for (const auto& [vertex, walls, lowest] :
						 {std::tuple{*mine, &atMine, &lowestMine}, std::tuple{*theirs, &atTheirs, &lowestTheirs}}) {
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
						 .end = *mine,
						 .partnerEnd = *theirs,
						 .links =
							 {{scene.walls[atMine.front()].startVertex == *mine ? scene.walls[atMine.front()].start
																				: scene.walls[atMine.front()].end,
							   scene.walls[atTheirs.front()].startVertex == *theirs ? scene.walls[atTheirs.front()].start
																					: scene.walls[atTheirs.front()].end,
							   lowestMine,
							   lowestTheirs}},
						 .fill = geometry::convexHull(std::move(points))}
					);
				}
			}
		}

		std::vector<SeamClosure> closuresOf(const ConstructionWorld& world, const SeamScene& scene) {
			std::vector<SeamClosure> closures;
			if (scene.partners.empty()) {
				return closures;
			}
			for (const StandingWall& wall : scene.walls) {
				if (scene.partners.find(wall.host) == scene.partners.end()) {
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
			for (const auto& [host, neighbours] : scene.partners) {
				for (const FoundationId neighbour : neighbours) {
					if (neighbour < host) {
						continue;
					}
					for (const std::size_t first : scene.wallsOn.at(host)) {
						for (const std::size_t second : scene.wallsOn.at(neighbour)) {
							if (!boxesWithin(scene.walls[first].box, scene.walls[second].box, kSeamSlackMm)) {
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
			for (const auto& [host, neighbours] : scene.partners) {
				for (const FoundationId neighbour : neighbours) {
					if (neighbour > host) {
						addCornerClosures(world, scene, host, neighbour, closures);
					}
				}
			}
			std::ranges::sort(closures, [](const SeamClosure& first, const SeamClosure& second) {
				return std::tuple(first.shape, first.wall, first.partner, first.end) < std::tuple(second.shape, second.wall, second.partner, second.end);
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

		// A wall end at its foundation's inset corner where that corner touches a seam partner's corner, and the point
		// they touch at, numbered from kTouchPointBase so it is no vertex's id.
		struct CornerEnd {
			VertexId vertex = kInvalidVertex;
			VertexId touchPoint = kInvalidVertex;
		};
		constexpr VertexId kTouchPointBase = VertexId{1} << 62;

		// Every wall end at an inset corner where two seam partners touch. Such an end closes there once the walls of
		// both foundations meet at the corner (corner to corner, or along the seam), and every room through that
		// corner is bounded by such a meeting, so until it comes the end is waiting, not a gap.
		std::vector<CornerEnd> cornerEnds(const ConstructionWorld& world, const SeamScene& scene) {
			std::vector<CornerEnd> ends;
			VertexId			   touchPoint = kTouchPointBase;
			for (const auto& [host, neighbours] : scene.partners) {
				for (const FoundationId neighbour : neighbours) {
					if (neighbour < host) {
						continue;
		}
					const geometry::Ring& ring = world.get(host)->ring;
					const geometry::Ring& other = world.get(neighbour)->ring;
					for (std::size_t index = 0; index < ring.size(); ++index) {
						for (std::size_t otherIndex = 0; otherIndex < other.size(); ++otherIndex) {
							if (!withinDistance(ring[index], other[otherIndex], kFoundationTouchToleranceMm)) {
								continue;
		}
							++touchPoint;
							for (const auto& [foundation, outline, corner] :
								 {std::tuple{host, &ring, index}, std::tuple{neighbour, &other, otherIndex}}) {
								for (const std::size_t wallIndex : scene.wallsOn.at(foundation)) {
									const StandingWall& wall = scene.walls[wallIndex];
									const Vec2i64		flush = outerFaceFlushCorner(*outline, corner, wall.half);
									for (const auto& [vertex, point] :
										 {std::pair{wall.startVertex, wall.start}, std::pair{wall.endVertex, wall.end}}) {
										if (withinDistance(point, flush, kSeamSlackMm)) {
											ends.push_back({vertex, touchPoint});
		}
		}
		}
							}
						}
					}
				}
			}
			return ends;
	}

		// Whether `first` and `second` connect through shared vertices, closures, and the corners two seam partners
		// touch at, walking only along walls whose bands come within `clearanceMm` of both.
		bool connectedNearby(
			const SeamScene&				scene,
			const std::vector<SeamClosure>& closures,
			const std::vector<CornerEnd>&	corners,
			const StandingWall&				first,
			const StandingWall&				second,
			std::int64_t					clearanceMm
	) {
			std::unordered_map<VertexId, VertexId> parent;
			const auto							   join = [&parent](VertexId one, VertexId other) {
				parent[rootOf(parent, one)] = rootOf(parent, other);
			};
			for (const CornerEnd& corner : corners) {
				join(corner.vertex, corner.touchPoint);
		}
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
		for (const StandingWall& wall : scene.walls) {
				const bool nearBoth =
					&wall == &first || &wall == &second ||
					(boxesWithin(wall.box, first.box, clearanceMm) && boxesWithin(wall.box, second.box, clearanceMm) &&
					 bandsCloserThan(wall.band, first.band, clearanceMm) && bandsCloserThan(wall.band, second.band, clearanceMm));
				if (nearBoth) {
					join(wall.startVertex, wall.endVertex);
				}
					}
			return rootOf(parent, first.startVertex) == rootOf(parent, second.startVertex);
				}

	} // namespace

	bool areSeamPartners(const Foundation& first, const Foundation& second) {
		if (first.id == second.id || first.mergeTarget == second.id || second.mergeTarget == first.id) {
			return false;
			}
		for (const Vec2i64& corner : first.ring) {
			if (geometry::vertexTouchesRing(corner, second.ring, kFoundationTouchToleranceMm)) {
				return true;
			}
		}
		for (const Vec2i64& corner : second.ring) {
			if (geometry::vertexTouchesRing(corner, first.ring, kFoundationTouchToleranceMm)) {
				return true;
			}
		}
		return false;
	}

	bool bandsCloserThan(const geometry::Ring& first, const geometry::Ring& second, std::int64_t thresholdMm) {
		for (const Vec2i64& corner : first) {
			for (std::size_t k = 0; k < second.size(); ++k) {
				if (geometry::closerThanToSegment(corner, second[k], second[(k + 1) % second.size()], thresholdMm)) {
					return true;
				}
			}
		}
		for (const Vec2i64& corner : second) {
			for (std::size_t k = 0; k < first.size(); ++k) {
				if (geometry::closerThanToSegment(corner, first[k], first[(k + 1) % first.size()], thresholdMm)) {
					return true;
				}
			}
		}
		return false;
	}

	std::vector<SeamClosure> seamClosures(const ConstructionWorld& world, SeamWalls walls, SegmentId takenAsBuilt) {
		return closuresOf(world, seamScene(world, walls, takenAsBuilt));
	}

	SeamState seamState(const ConstructionWorld& world, SeamWalls walls, std::int64_t clearanceMm) {
		const SeamScene				 scene = seamScene(world, walls, kInvalidSegment);
		SeamState					 state{.closures = closuresOf(world, scene)};
		const std::vector<CornerEnd> corners = cornerEnds(world, scene);
		for (const auto& [host, neighbours] : scene.partners) {
			for (const FoundationId neighbour : neighbours) {
				if (neighbour < host) {
					continue;
				}
				for (const std::size_t first : scene.wallsOn.at(host)) {
					const StandingWall&	 wall = scene.walls[first];
					for (const std::size_t second : scene.wallsOn.at(neighbour)) {
						const StandingWall& other = scene.walls[second];
						if (!boxesWithin(wall.box, other.box, clearanceMm) || !bandsCloserThan(wall.band, other.band, clearanceMm) ||
							connectedNearby(scene, state.closures, corners, wall, other, clearanceMm)) {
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

	std::optional<std::pair<double, double>>
	seamClosureStretch(const ConstructionWorld& world, const SeamClosure& closure, SegmentId wallId) {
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
		const Vec2i64 start = world.getVertex(wall->v0)->pos;
		const Vec2i64 direction = world.getVertex(wall->v1)->pos - start;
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
