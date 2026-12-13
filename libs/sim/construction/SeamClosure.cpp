#include "SeamClosure.h"

#include "SnapGuidesDetail.h"

#include <assets/ConstructionRegistry.h>
#include <core/Int128.h>
#include <offset/WallOffset.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>

namespace construction {

	namespace {

		using geometry::Int128;
		using geometry::Vec2i64;

		constexpr std::int64_t kSafetyMm = snap_guides::kFlushInsetSafetyMm;

		// A wall the closures read: its ends, half thickness, and host.
		struct StandingWall {
			SegmentId	 id = kInvalidSegment;
			VertexId	 startVertex = kInvalidVertex;
			VertexId	 endVertex = kInvalidVertex;
			Vec2i64		 start;
			Vec2i64		 end;
			std::int64_t half = 0;
			FoundationId host = kInvalidFoundation;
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
				walls.push_back(
					{.id = segment.id,
					 .startVertex = segment.v0,
					 .endVertex = segment.v1,
					 .start = first->pos,
					 .end = second->pos,
					 .half = preset->halfThicknessMm,
					 .host = segment.hostFoundation}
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

		// Whether two directions are at least the junction angle (30 degrees) apart, or as far from opposite: the
		// sine of the angle between them is at least a half, 4 cross^2 >= |first|^2 |second|^2.
		bool atJunctionAngle(const Vec2i64& first, const Vec2i64& second) {
			const Int128 crossValue = cross(first, second);
			return Int128::compareSquareToProduct(crossValue + crossValue, dot(first, first), dot(second, second)) >= 0;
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

		// Whether the end of a wall at `endPoint`, coming from `otherEnd`, faces the seam with `neighbour`: within a
		// flush wall's reach of an edge of its outline that the wall meets at the junction angle or more.
		bool facesSeam(const Vec2i64& endPoint, const Vec2i64& otherEnd, std::int64_t half, const geometry::Ring& neighbour) {
			const std::int64_t reach = half + kSafetyMm + kSeamSlackMm;
			const Vec2i64	   direction = endPoint - otherEnd;
			for (std::size_t edge = 0; edge < neighbour.size(); ++edge) {
				const Vec2i64& edgeStart = neighbour[edge];
				const Vec2i64& edgeEnd = neighbour[(edge + 1) % neighbour.size()];
				if (geometry::withinDistanceOfSegment(endPoint, edgeStart, edgeEnd, reach) && atJunctionAngle(direction, edgeEnd - edgeStart)) {
					return true;
				}
			}
			return false;
		}

		// Whether the wall lies flush along an edge of its host: both ends within a flush wall's reach of that edge's
		// line, and its middle beside the edge itself. An end at a reflex corner's inset lies past the edge's end.
		bool flushAlongAnEdge(const StandingWall& wall, const geometry::Ring& host) {
			const std::int64_t reach = wall.half + kSafetyMm + kSeamSlackMm;
			const Vec2i64	   middle{wall.start.x + (wall.end.x - wall.start.x) / 2, wall.start.y + (wall.end.y - wall.start.y) / 2};
			for (std::size_t edge = 0; edge < host.size(); ++edge) {
				const Vec2i64& edgeStart = host[edge];
				const Vec2i64& edgeEnd = host[(edge + 1) % host.size()];
				if (lineDistanceWithin(wall.start, edgeStart, edgeEnd, 0, reach) && lineDistanceWithin(wall.end, edgeStart, edgeEnd, 0, reach) &&
					geometry::withinDistanceOfSegment(middle, edgeStart, edgeEnd, reach)) {
					return true;
				}
			}
			return false;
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

	namespace {

		// The walls, their seam partners, and how many walls meet at each vertex: what every closure reads.
		struct SeamScene {
			std::vector<StandingWall>									walls;
			std::map<FoundationId, std::vector<FoundationId>>			partners;
			std::unordered_map<FoundationId, std::vector<std::size_t>> wallsOn;
			std::unordered_map<VertexId, int>							degree;
		};

		SeamScene seamScene(const ConstructionWorld& world, SeamWalls which, SegmentId takenAsBuilt) {
			SeamScene scene;
			scene.walls = standingWalls(world, which, takenAsBuilt);
			std::vector<FoundationId> hosts;
			for (std::size_t index = 0; index < scene.walls.size(); ++index) {
				const StandingWall& wall = scene.walls[index];
				scene.wallsOn[wall.host].push_back(index);
				++scene.degree[wall.startVertex];
				++scene.degree[wall.endVertex];
				hosts.push_back(wall.host);
			}
			std::ranges::sort(hosts);
			hosts.erase(std::unique(hosts.begin(), hosts.end()), hosts.end());
			for (std::size_t i = 0; i < hosts.size(); ++i) {
				for (std::size_t j = i + 1; j < hosts.size(); ++j) {
					if (areSeamPartners(*world.get(hosts[i]), *world.get(hosts[j]))) {
						scene.partners[hosts[i]].push_back(hosts[j]);
						scene.partners[hosts[j]].push_back(hosts[i]);
					}
				}
			}
			return scene;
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
				if (!facesSeam(endPoint, otherEnd, wall.half, neighbour.ring)) {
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
						if (!capsWithin(cap, capCorners(partnerEnd, partnerOther, partner.half), reach)) {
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
					const Vec2i64 foot = footOnLine(endPoint, partner.start, partner.end);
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
				.linkFrom = endPoint,
				.linkTo = best->target,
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
			const Vec2i64 firstMiddle{first.start.x + (first.end.x - first.start.x) / 2, first.start.y + (first.end.y - first.start.y) / 2};
			const Vec2i64 secondMiddle{
				second.start.x + (second.end.x - second.start.x) / 2, second.start.y + (second.end.y - second.start.y) / 2
			};
			if (geometry::pointInPolygon(secondMiddle, world.get(first.host)->ring) == geometry::PointInPolygon::Inside ||
				geometry::pointInPolygon(firstMiddle, world.get(second.host)->ring) == geometry::PointInPolygon::Inside) {
				return std::nullopt;
			}

			// The stretch along `first` where the two lie beside each other, in millimetres from its start. An end of
			// that stretch at a wall's junction carries on to the corner's outer face, so the slot is closed up to
			// the foundations' outline.
			const double length = lengthOf(direction);
			const auto	 alongFirst = [&](const Vec2i64& point) { return dot(point - first.start, direction).toDouble() / length; };
			const auto	 junctionReach = [&scene](VertexId vertex, std::int64_t half) {
				  const auto count = scene.degree.find(vertex);
				  return count != scene.degree.end() && count->second >= 2 ? static_cast<double>(half + kSafetyMm) : 0.0;
			};
			struct StretchEnd {
				double position = 0.0;
				double reach = 0.0;
			};
			std::vector<StretchEnd> ends{
				{0.0, junctionReach(first.startVertex, first.half)},
				{length, junctionReach(first.endVertex, first.half)},
				{alongFirst(second.start), junctionReach(second.startVertex, second.half)},
				{alongFirst(second.end), junctionReach(second.endVertex, second.half)},
			};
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
			const Vec2i64 lowPoint = along(first.start, direction, low - lowReach);
			const Vec2i64 highPoint = along(first.start, direction, high + highReach);
			return SeamClosure{
				.shape = SeamClosureShape::BackToBack,
				.wall = std::min(first.id, second.id),
				.partner = std::max(first.id, second.id),
				.fill = geometry::convexHull(
					{lowPoint, highPoint, footOnLine(lowPoint, second.start, second.end), footOnLine(highPoint, second.start, second.end)}
				),
			};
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
					if (scene.degree.at(atStart ? wall.startVertex : wall.endVertex) != 1) {
						continue;
					}
					if (std::optional<SeamClosure> closure = endClosure(world, scene, wall, atStart)) {
						closures.push_back(std::move(*closure));
					}
				}
			}
			// Two free ends that take each other close the seam once.
			std::erase_if(closures, [&closures](const SeamClosure& closure) {
				return closure.shape == SeamClosureShape::EndToEnd && closure.partnerEnd < closure.end &&
					   std::ranges::any_of(closures, [&closure](const SeamClosure& other) {
						   return other.shape == SeamClosureShape::EndToEnd && other.end == closure.partnerEnd && other.partnerEnd == closure.end;
					   });
			});
			for (const auto& [host, neighbours] : scene.partners) {
				for (const FoundationId neighbour : neighbours) {
					if (neighbour < host) {
						continue;
					}
					for (const std::size_t first : scene.wallsOn.at(host)) {
						for (const std::size_t second : scene.wallsOn.at(neighbour)) {
							if (std::optional<SeamClosure> closure = backToBackClosure(world, scene, scene.walls[first], scene.walls[second])) {
								closures.push_back(std::move(*closure));
							}
						}
					}
				}
			}
			std::ranges::sort(closures, [](const SeamClosure& first, const SeamClosure& second) {
				return std::tuple(first.shape, first.wall, first.partner, first.end) < std::tuple(second.shape, second.wall, second.partner, second.end);
			});
			return closures;
		}

	} // namespace

	std::vector<SeamClosure> seamClosures(const ConstructionWorld& world, SeamWalls walls, SegmentId takenAsBuilt) {
		return closuresOf(world, seamScene(world, walls, takenAsBuilt));
	}

	std::optional<std::pair<double, double>> seamClosureStretch(const ConstructionWorld& world, const SeamClosure& closure, SegmentId wallId) {
		const WallSegment* wall = world.getSegment(wallId);
		if (wall == nullptr || closure.fill.empty()) {
			return std::nullopt;
		}
		// An end closing on a corner closes against every wall meeting there.
		const bool atPartnerCorner =
			closure.shape == SeamClosureShape::EndToEnd && (wall->v0 == closure.partnerEnd || wall->v1 == closure.partnerEnd);
		if (closure.wall != wallId && closure.partner != wallId && !atPartnerCorner) {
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

	std::vector<std::pair<SegmentId, SegmentId>> unclosedSeamPairs(
		const ConstructionWorld& world, const std::vector<SeamClosure>& closures, SeamWalls walls, std::int64_t clearanceMm
	) {
		const SeamScene scene = seamScene(world, walls, kInvalidSegment);
		std::vector<std::pair<SegmentId, SegmentId>> unclosed;
		if (scene.partners.empty()) {
			return unclosed;
		}
		std::set<std::pair<SegmentId, SegmentId>> closed;
		for (const SeamClosure& closure : closures) {
			closed.insert({std::min(closure.wall, closure.partner), std::max(closure.wall, closure.partner)});
		}
		std::unordered_map<SegmentId, std::size_t> indexOf;
		for (std::size_t index = 0; index < scene.walls.size(); ++index) {
			indexOf[scene.walls[index].id] = index;
		}
		std::unordered_map<VertexId, std::vector<SegmentId>> wallsAt;
		for (const StandingWall& wall : scene.walls) {
			wallsAt[wall.startVertex].push_back(wall.id);
			wallsAt[wall.endVertex].push_back(wall.id);
		}
		// `wall` and the walls joined to it at an end that reaches the seam with `neighbour`: within a flush wall's
		// reach, half again so a reflex corner's inset, that reach from both its edges, counts.
		const auto joinedAtSeam = [&](const StandingWall& wall, const Foundation& neighbour) {
			std::vector<SegmentId> joined{wall.id};
			const std::int64_t	   flushReach = wall.half + kSafetyMm + kSeamSlackMm;
			const std::int64_t	   reach = flushReach + flushReach / 2;
			for (const auto& [vertex, point] : {std::pair{wall.startVertex, wall.start}, std::pair{wall.endVertex, wall.end}}) {
				if (!geometry::vertexTouchesRing(point, neighbour.ring, reach)) {
					continue;
				}
				for (const SegmentId other : wallsAt[vertex]) {
					if (other != wall.id) {
						joined.push_back(other);
					}
				}
			}
			return joined;
		};
		for (const auto& [host, neighbours] : scene.partners) {
			for (const FoundationId neighbourId : neighbours) {
				if (neighbourId < host) {
					continue;
				}
				const Foundation& foundation = *world.get(host);
				const Foundation& neighbour = *world.get(neighbourId);
				for (const std::size_t first : scene.wallsOn.at(host)) {
					const StandingWall&	 wall = scene.walls[first];
					const geometry::Ring band = geometry::band(wall.start, wall.end, wall.half);
					for (const std::size_t second : scene.wallsOn.at(neighbourId)) {
						const StandingWall& other = scene.walls[second];
						if (!bandsCloserThan(band, geometry::band(other.start, other.end, other.half), clearanceMm)) {
							continue;
						}
						bool closedBetween = false;
						for (const SegmentId mine : joinedAtSeam(wall, neighbour)) {
							for (const SegmentId theirs : joinedAtSeam(other, foundation)) {
								closedBetween = closedBetween || closed.contains({std::min(mine, theirs), std::max(mine, theirs)});
							}
						}
						if (!closedBetween) {
							unclosed.emplace_back(std::min(wall.id, other.id), std::max(wall.id, other.id));
						}
					}
				}
			}
		}
		std::ranges::sort(unclosed);
		return unclosed;
	}

} // namespace construction
