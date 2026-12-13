#include "ConstructionValidator.h"

#include "ConstructionWorld.h"
#include "ItemClearance.h"
#include "OpeningGeometry.h"
#include "SeamClosure.h"
#include "SnapGuidesDetail.h"
#include "WallJoin.h"

#include "../ecs/components/StructureBlueprint.h"

#include <assets/ConstructionRegistry.h>

#include <boolean/RingBoolean.h>
#include <offset/WallOffset.h>
#include <polygon/ChainSplice.h>
#include <polygon/Polygon.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <unordered_set>

namespace construction {

	namespace {

		geometry::Ring quantizeRing(const std::vector<::cedar::Vec2>& meters) {
			geometry::Ring ring;
			ring.reserve(meters.size());
			for (const auto& p : meters) {
				ring.push_back(geometry::quantize(p));
			}
			return ring;
		}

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
			const WallSegment&		 other,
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
		bool acrossASeam(const ConstructionWorld& world, FoundationId host, FoundationId other) {
			const Foundation* first = world.get(host);
			const Foundation* second = world.get(other);
			return first != nullptr && second != nullptr && areSeamPartners(*first, *second);
		}

		// Whether any of `added` comes within `clearanceMm` of a wall of `world` across a seam. The foundations meeting
		// come first, from their boxes, so a world where none of the added walls' foundations meets another reads no
		// wall; then only the walls on the foundations that do.
		bool nearAWallAcrossASeam(const ConstructionWorld& world, const std::vector<AddedWall>& added, std::int64_t clearanceMm) {
			const SeamNeighbourhood neighbourhood(world, 0);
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
				const Vertex*				   first = world.getVertex(other.v0);
				const Vertex*				   second = world.getVertex(other.v1);
				const assets::ThicknessPreset* preset = registry.getThicknessPreset(other.material, other.thicknessPreset);
				if (first == nullptr || second == nullptr || preset == nullptr || preset->halfThicknessMm <= 0) {
					continue;
				}
				const geometry::Ring band = geometry::band(first->pos, second->pos, preset->halfThicknessMm);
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
			const geometry::Vec2i64& point,
			std::int64_t			 halfThicknessMm,
			FoundationId			 host,
			FoundationId			 neighbour
		) {
			const Foundation* own = world.get(host);
			const Foundation*  other = world.get(neighbour);
			const std::int64_t reach = halfThicknessMm + snap_guides::kFlushInsetSafetyMm + kSeamSlackMm;
			return own != nullptr && other != nullptr && areSeamPartners(*own, *other) &&
				   geometry::vertexTouchesRing(point, other->ring, reach);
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

		// A wall standing within the clearance of a new one, or joining it.
		struct NearbyWall {
			const WallSegment* wall;
			geometry::Ring	   band;
			std::int64_t	   halfThicknessMm;
			bool			   joined;
		};

		// The wall being judged, before it is committed, on `host`. An end is free when it joins no wall; `goesOnTo` is
		// the chain's first point when the chain may go on from `end` straight back to it.
		struct NewWall {
			geometry::Vec2i64				 start;
			geometry::Vec2i64				 end;
			std::int64_t					 halfThicknessMm;
			FoundationId					 host;
			geometry::Ring					 band;
			bool							 startJoined;
			bool							 endJoined;
			std::optional<geometry::Vec2i64> goesOnTo;
		};

		// Whether a wall end at `end`, coming from `from`, on `host`, may close a seam against `partner`: it lies
		// within a flush wall's reach of the partner's foundation, which meets `host` at a seam, and the partner's band
		// comes within `clearanceMm` of its cap. Whether it does is the seam rule's to judge (checkSeamClosures), so
		// the gap there is not this rule's.
		bool closesAtSeam(
			const ConstructionWorld& world,
			const geometry::Vec2i64& end,
			const geometry::Vec2i64& from,
			std::int64_t			 halfThicknessMm,
			FoundationId			 host,
			const NearbyWall&		 partner,
			std::int64_t			 clearanceMm
		) {
			return partner.wall->hostFoundation != host &&
				   endWithinFlushReachOf(world, end, halfThicknessMm, host, partner.wall->hostFoundation) &&
				   bandsCloserThan(endCap(end, from, halfThicknessMm), partner.band, clearanceMm);
		}

		// Whether a free end of the stored wall `wall` (one no other wall meets) may close a seam against `partner`.
		bool storedEndClosesAtSeam(const ConstructionWorld& world, const NearbyWall& wall, const NearbyWall& partner, std::int64_t clearanceMm) {
			const Vertex* first = world.getVertex(wall.wall->v0);
			const Vertex* second = world.getVertex(wall.wall->v1);
			for (const auto& [end, from] : {std::pair{first, second}, std::pair{second, first}}) {
				if (end->segments.size() == 1 &&
					closesAtSeam(world, end->pos, from->pos, wall.halfThicknessMm, wall.wall->hostFoundation, partner, clearanceMm)) {
					return true;
				}
			}
			return false;
		}

		// Whether two bands touch, to within the rounding of a millimetre point: no ground opens between them there.
		bool touching(const geometry::Ring& first, const geometry::Ring& second) {
			return bandsCloserThan(first, second, kSeamSlackMm);
		}

		// Whether the walls joined to `candidate` reach `other` along walls that each come within the clearance of
		// both, through shared vertices, touching bands, and the ends that may close a seam, as the seam rule closes a
		// gap (connectedNearby in SeamClosure.cpp): the gap between the two is then a corner of walls, not open ground.
		bool connectedAlongNearbyWalls(
			const ConstructionWorld&	   world,
			const NewWall&				   candidate,
			const NearbyWall&			   other,
			const std::vector<NearbyWall>& nearby,
			std::int64_t				   clearanceMm
		) {
			std::vector<VertexId>		   reachedVertices;
			std::vector<const NearbyWall*> reachedWalls;
			const auto					   reach = [&](const NearbyWall& wall) {
				  reachedWalls.push_back(&wall);
				  reachedVertices.push_back(wall.wall->v0);
				  reachedVertices.push_back(wall.wall->v1);
			};
			const auto touchesReached = [&](const NearbyWall& wall) {
				return std::ranges::find(reachedVertices, wall.wall->v0) != reachedVertices.end() ||
					   std::ranges::find(reachedVertices, wall.wall->v1) != reachedVertices.end() ||
					   std::ranges::any_of(reachedWalls, [&](const NearbyWall* reached) {
						   return touching(wall.band, reached->band) || storedEndClosesAtSeam(world, wall, *reached, clearanceMm) ||
								  storedEndClosesAtSeam(world, *reached, wall, clearanceMm);
					   });
			};
			if (candidate.goesOnTo) {
				const geometry::Ring closing = geometry::band(candidate.end, *candidate.goesOnTo, candidate.halfThicknessMm);
				const VertexId		 first = world.vertexAt(*candidate.goesOnTo);
				if (first != kInvalidVertex && bandsCloserThan(closing, other.band, clearanceMm)) {
					reachedVertices.push_back(first);
				}
			}
			std::vector<const NearbyWall*> waiting;
			for (const NearbyWall& wall : nearby) {
				if (&wall == &other || !bandsCloserThan(wall.band, other.band, clearanceMm)) {
					continue;
				}
				const bool closesCandidate =
					(!candidate.startJoined &&
					 closesAtSeam(world, candidate.start, candidate.end, candidate.halfThicknessMm, candidate.host, wall, clearanceMm)) ||
					(!candidate.endJoined &&
					 closesAtSeam(world, candidate.end, candidate.start, candidate.halfThicknessMm, candidate.host, wall, clearanceMm));
				if (wall.joined || closesCandidate || touching(candidate.band, wall.band)) {
					reach(wall);
				} else {
					waiting.push_back(&wall);
				}
			}
			for (bool grew = true; grew;) {
				grew = false;
				for (const NearbyWall*& wall : waiting) {
					if (wall != nullptr && touchesReached(*wall)) {
						reach(*wall);
						wall = nullptr;
						grew = true;
					}
				}
			}
			return touchesReached(other);
		}

		// Whether `candidate` leaves open ground narrower than the clearance between itself and `other`, a wall it
		// doesn't join. Bands within the clearance are a pocket or a slot unless the gap is a corner: they meet at the
		// junction angle or more (two walls side by side are a slot whatever joins them), and either touch or reach
		// each other along walls near both with neither having a free end within the clearance of the other (an end
		// stopping short of a wall leaves a slit); an end that may close a seam against a neighbour's wall is the
		// seam rule's.
		// Measured as drawn: rounding to the millimetre moves a band face by up to the seam slack, so a gap drawn at
		// the clearance is never refused for where its corners land.
		bool gapTooNarrow(
			const ConstructionWorld&		world,
			const assets::ConstraintConfig& constraints,
			const NewWall&					candidate,
			const NearbyWall&				other,
			const std::vector<NearbyWall>&	nearby
		) {
			const std::int64_t clearance = constraints.minParallelClearanceMm;
			const std::int64_t measured = clearance - kSeamSlackMm;
			if (!bandsCloserThan(candidate.band, other.band, measured)) {
				return false;
			}
			const double angle = angleBetweenDegrees(candidate.end - candidate.start, other.wall->lineEnd - other.wall->lineStart);
			if (tighterThanJunction(std::min(angle, 180.0 - angle), constraints)) {
				return true;
			}
			if (touching(candidate.band, other.band)) {
				return false;
			}
			const auto closesAtASeam = [&](const geometry::Vec2i64& end, const geometry::Vec2i64& from, std::int64_t half, FoundationId host) {
				return std::ranges::any_of(nearby, [&](const NearbyWall& partner) {
					return closesAtSeam(world, end, from, half, host, partner, clearance);
				});
			};
			const auto freeEndWithin = [&](const geometry::Vec2i64& end,
										   const geometry::Vec2i64& from,
										   std::int64_t				half,
										   FoundationId				host,
										   const geometry::Ring&	band) {
				return bandsCloserThan(endCap(end, from, half), band, measured) && !closesAtASeam(end, from, half, host);
			};
			if ((!candidate.startJoined &&
				 freeEndWithin(candidate.start, candidate.end, candidate.halfThicknessMm, candidate.host, other.band)) ||
				(!candidate.endJoined && !candidate.goesOnTo &&
				 freeEndWithin(candidate.end, candidate.start, candidate.halfThicknessMm, candidate.host, other.band))) {
				return true;
			}
			const Vertex* first = world.getVertex(other.wall->v0);
			const Vertex* second = world.getVertex(other.wall->v1);
			for (const auto& [end, from] : {std::pair{first, second}, std::pair{second, first}}) {
				if (end->segments.size() == 1 && !(candidate.goesOnTo && end->pos == *candidate.goesOnTo) &&
					freeEndWithin(end->pos, from->pos, other.halfThicknessMm, other.wall->hostFoundation, candidate.band)) {
					return true;
				}
			}
			return !connectedAlongNearbyWalls(world, candidate, other, nearby, clearance);
		}

		std::optional<geometry::Ring> bandOf(const ConstructionWorld& world, const WallSegment& wall) {
			const Vertex*				   start = world.getVertex(wall.v0);
			const Vertex*				   end = world.getVertex(wall.v1);
			const assets::ThicknessPreset* preset =
				assets::ConstructionRegistry::Get().getThicknessPreset(wall.material, wall.thicknessPreset);
			if (start == nullptr || end == nullptr || preset == nullptr || preset->halfThicknessMm <= 0) {
				return std::nullopt;
			}
			return geometry::band(start->pos, end->pos, preset->halfThicknessMm);
		}

		// Whether `opening`, with the opening margin either side, comes over the stretch of its wall a seam closure
		// meets, in millimetres along the wall.
		bool openingMeetsSeamClosure(
			const ConstructionWorld& world, const std::vector<SeamClosure>& closures, const Opening& opening, double marginMeters
		) {
			const WallSegment*			  wall = world.getSegment(opening.segment);
			const assets::OpeningTypeDef* type = assets::ConstructionRegistry::Get().getOpeningType(opening.type);
			if (wall == nullptr || type == nullptr) {
				return false;
			}
			const geometry::Vec2i64 direction = world.getVertex(wall->v1)->pos - world.getVertex(wall->v0)->pos;
			const double			length = std::sqrt(geometry::dot(direction, direction).toDouble());
			const double			reach = (static_cast<double>(type->widthMeters) / 2.0 + marginMeters) * static_cast<double>(geometry::kMillimetersPerMeter);
			const double			centre = static_cast<double>(opening.t) * length;
			return std::ranges::any_of(closures, [&](const SeamClosure& closure) {
				const std::optional<std::pair<double, double>> stretch = seamClosureStretch(world, closure, wall->id);
				return stretch.has_value() && centre - reach < stretch->second && centre + reach > stretch->first;
			});
		}

		// Two foundations with disjoint interiors must, everywhere, either touch
		// (snapped edge-to-edge) or keep at least `clearanceMm` apart; anything in
		// between is a sliver no colonist can path through. Their boundaries don't
		// cross (interiors are disjoint), so each gap narrows to a vertex of one
		// ring and is probed there, vertex-to-edge, both ways.
		bool foundationsTooClose(const geometry::Ring& a, const geometry::Ring& b, std::int64_t clearanceMm) {
			// Judged per vertex, so touching in one place never excuses a sliver in
			// another: a vertex closer than clearance to the other ring is a violation
			// unless that vertex itself touches it. Where a shared run ends and one
			// edge angles away, the vertex at the end of the run is the touching one.
			auto sliverFrom = [clearanceMm](const geometry::Ring& points, const geometry::Ring& edges) {
				const std::size_t n = edges.size();
				for (const auto& p : points) {
					if (geometry::vertexTouchesRing(p, edges, kFoundationTouchToleranceMm)) {
						continue;
					}
					for (std::size_t i = 0; i < n; ++i) {
						if (geometry::closerThanToSegment(p, edges[i], edges[(i + 1) % n], clearanceMm)) {
							return true;
						}
					}
				}
				return false;
			};
			return sliverFrom(a, b) || sliverFrom(b, a);
		}

		// A stretch of an edge, in millimetres along it from its start (a point when the two are equal).
		struct EdgeStretch {
			double from = 0.0;
			double to = 0.0;
		};

		// Where `ring` touches the edge from `start` to `end`: each edge of `ring` lying along it (both ends within the touch
		// tolerance of its line) as the stretch they share, each corner of `ring` on it, and each of its ends on `ring`, as a
		// point. A point at an end that stays on the cut's outline is the cut's own end, not a touch of the part, and is left out.
		std::vector<EdgeStretch> contactAlong(
			const geometry::Ring&	 ring,
			const geometry::Vec2i64& start,
			const geometry::Vec2i64& end,
			bool					 startStays,
			bool					 endStays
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
			const std::size_t		 corners = ring.size();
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
			for (const geometry::Vec2i64& point : {start, end}) {
				for (std::size_t k = 0; k < corners; ++k) {
					if (geometry::withinDistanceOfSegment(point, ring[k], ring[(k + 1) % corners], kFoundationTouchToleranceMm)) {
						const double touching = point == start ? 0.0 : length;
						stretches.push_back({touching, touching});
						break;
					}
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

		// Whether foundation outline `ring`, outside `removal`'s target, touches the edge of the part being removed that
		// faces out of the target (the stretches of the piece's ring on the target's ring) anywhere `before`, the
		// foundation's ring as it stands when it is being changed, does not (null for a new foundation). Once that floor
		// is gone a foundation there would stand by open ground the clearance rule never judged; a touch it already had
		// may stay, or shrink.
		bool touchesRemovedPart(
			const geometry::Ring& ring,
			const geometry::Ring* before,
			const FloorRemoval&	  removal,
			const geometry::Ring& targetRing
		) {
			const std::size_t pieceCorners = removal.piece.size();
			for (std::size_t i = 0; i < pieceCorners; ++i) {
				const geometry::Vec2i64& start = removal.piece[i];
				const geometry::Vec2i64& end = removal.piece[(i + 1) % pieceCorners];
				const geometry::Vec2i64	 middle{(start.x + end.x) / 2, (start.y + end.y) / 2};
				if (!geometry::pointOnOutline(targetRing, middle)) {
					continue; // a stretch of the cut chain, inside the target
				}
				const bool startStays = geometry::pointOnOutline(removal.outline, start);
				const bool endStays = geometry::pointOnOutline(removal.outline, end);
				const std::vector<EdgeStretch> now = contactAlong(ring, start, end, startStays, endStays);
				const std::vector<EdgeStretch> had =
					before != nullptr ? contactAlong(*before, start, end, startStays, endStays) : std::vector<EdgeStretch>{};
				for (const EdgeStretch& stretch : now) {
					if (!coveredBy(stretch, had)) {
						return true;
					}
				}
			}
			return false;
		}

		// A span meeting an opening's wall at a sine below this is never far: a shallow wedge trims a band much
		// further than a square one, so the cheap exit is not taken and the trial split decides.
		constexpr double kFarExitMinSine = 0.2;
		constexpr double kFarExitSlackMeters = 0.005;

		// The along-the-wall distance, in meters, from the edge of `opening` to `point`, which must lie on the opening's
		// wall; negative when the point is within the opening's own span.
		double
		gapToOpening(const ConstructionWorld& world, const Opening& opening, const geometry::Vec2i64& point, double halfWidthMeters) {
			const WallSegment*		wall = world.getSegment(opening.segment);
			const geometry::Vec2i64 start = world.getVertex(wall->v0)->pos;
			const geometry::Vec2i64 along = world.getVertex(wall->v1)->pos - start;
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
		std::optional<EndClearances>
		endClearances(const ConstructionWorld& world, const Opening& opening, double halfWidthMeters, double marginMeters) {
			const std::optional<OpeningRange> range = openingRange(world, opening.segment, halfWidthMeters * 2.0, marginMeters);
			if (!range) {
				return std::nullopt;
			}
			const double centre = static_cast<double>(opening.t) * range->lengthMeters;
			return EndClearances{
				.atStart = centre - halfWidthMeters - range->trimAtV0Meters,
				.atEnd = range->lengthMeters - centre - halfWidthMeters - range->trimAtV1Meters,
			};
		}

		// Whether the span's meeting with `opening`'s wall is too far from the opening for the junction's trim to reach it:
		// the meeting point's gap exceeds the margin plus the widest trim a wedge of these thicknesses can cut, which for an
		// angle phi between the span and the wall is (stem half + host half) / sin(phi). A span nearly along the wall, or
		// one that does not meet it at one point, is not far.
		bool openingFarFromSpan(
			const ConstructionWorld& world,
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
			const geometry::Vec2i64 wallAlong = wallEnd->pos - wallStart->pos;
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
			return gapToOpening(world, opening, contact.meetingPoint, halfWidthMeters) >= marginMeters + trimBound;
		}

	} // namespace

	// A band corner inside-or-on the ring plus no band edge crossing a ring edge means the convex band lies
	// within the (possibly non-convex) ring: corners alone miss a band bulging over a concave notch, the
	// edge-cross check catches it.
	bool bandContainedInRing(
		const geometry::Vec2i64& start,
		const geometry::Vec2i64& end,
		std::int64_t			 halfThicknessMillimeters,
		const geometry::Ring&	 ring
	) {
		const geometry::Ring band =
			halfThicknessMillimeters > 0 ? geometry::band(start, end, halfThicknessMillimeters) : geometry::Ring{start, end};
		for (const auto& corner : band) {
			if (geometry::pointInPolygon(corner, ring) == geometry::PointInPolygon::Outside) {
				return false;
			}
		}
		const std::size_t bandCorners = band.size();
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
		return true;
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
			case ValidationCode::ModifyAddFromInside:
				return "must attach to the foundation from outside";
			case ValidationCode::ModifyCutFromOutside:
				return "must attach to the foundation from inside";
			case ValidationCode::BeingDemolished:
				return "being demolished";
			case ValidationCode::BeingRemoved:
				return "being removed";
		}
		return {};
	}

	std::vector<SegmentId> wallsOutsideOutline(const ConstructionWorld& world, FoundationId host, const geometry::Ring& outline) {
		std::vector<SegmentId> walls;
		for (const WallSegment& wall : world.segments()) {
			if (wall.hostFoundation != host) {
				continue;
			}
			const Vertex* start = world.getVertex(wall.v0);
			const Vertex* end = world.getVertex(wall.v1);
			if (start != nullptr && end != nullptr && !bandContainedInRing(start->pos, end->pos, halfThicknessMm(wall), outline)) {
				walls.push_back(wall.id);
			}
		}
		return walls;
	}

	ValidationResult ConstructionValidator::checkShape(const std::vector<geometry::Vec2i64>& ring, bool closed) const {
		ValidationResult result = checkSpacing(ring, closed);
		if (result.ok()) {
			result = checkAngles(ring, closed);
		}
		if (result.ok()) {
			result = checkSimple(ring, closed);
		}
		if (result.ok()) {
			result = checkEdgeClearance(ring, closed);
		}
		return result;
	}

	ValidationResult ConstructionValidator::checkSpacing(const std::vector<geometry::Vec2i64>& ring, bool closed) const {
		const auto&		  c = *constraints_;
		const std::size_t n = ring.size();

		// Consecutive vertices, plus the closing pair when closed.
		const std::size_t spacingPairs = closed ? n : (n - 1);
		for (std::size_t i = 0; i < spacingPairs; ++i) {
			const std::size_t j = (i + 1) % n;
			const auto		  d = ring[j] - ring[i];
			const auto		  sq = geometry::dot(d, d);
			if (sq < geometry::Int128::product(c.minVertexSpacingMm, c.minVertexSpacingMm)) {
				const double mm = std::sqrt(sq.toDouble());
				return {ValidationCode::VerticesTooClose, i, j, mm / static_cast<double>(geometry::kMillimetersPerMeter)};
			}
		}
		return {};
	}

	ValidationResult ConstructionValidator::checkAngles(const std::vector<geometry::Vec2i64>& ring, bool closed) const {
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
				if (angle < c.minCornerAngleDegrees) {
					return {ValidationCode::AngleTooSharp, i % n, 0, angle};
				}
			}
		}
		return {};
	}

	ValidationResult ConstructionValidator::checkSimple(const std::vector<geometry::Vec2i64>& ring, bool closed) const {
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

	ValidationResult ConstructionValidator::checkEdgeClearance(const std::vector<geometry::Vec2i64>& ring, bool closed) const {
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
					// Endpoint distance probes are enough at editor scale: check the
					// four segment-endpoint distances against the clearance. Strict
					// < so a gap exactly equal to segmentClearance passes, matching
					// minVertexSpacing and geometry::minEdgeClearance.
					const bool tooClose = geometry::closerThanToSegment(b0, a0, a1, c.segmentClearanceMm) ||
										  geometry::closerThanToSegment(b1, a0, a1, c.segmentClearanceMm) ||
										  geometry::closerThanToSegment(a0, b0, b1, c.segmentClearanceMm) ||
										  geometry::closerThanToSegment(a1, b0, b1, c.segmentClearanceMm);
					if (tooClose) {
						return {ValidationCode::EdgeClearanceTooSmall, i, k, 0.0};
					}
				}
			}
		}

		return {};
	}

	ValidationResult
	ConstructionValidator::validatePoint(const std::vector<::cedar::Vec2>& points, ::cedar::Vec2 candidate) const {
		// First point is always placeable.
		if (points.empty()) {
			return {};
		}

		std::vector<::cedar::Vec2> chain = points;
		chain.push_back(candidate);

		const auto& c = *constraints_;
		if (static_cast<int>(chain.size()) > c.maxPoints) {
			return {ValidationCode::TooManyPoints, chain.size() - 1, 0, static_cast<double>(chain.size())};
		}

		const geometry::Ring ring = quantizeRing(chain);
		return checkShape(ring, /*closed=*/false);
	}

	ValidationResult ConstructionValidator::validateRing(const std::vector<::cedar::Vec2>& ringMeters) const {
		if (ringMeters.size() < 3) {
			return {ValidationCode::TooFewPoints, 0, 0, static_cast<double>(ringMeters.size())};
		}

		return checkOutline(quantizeRing(ringMeters), kInvalidFoundation);
	}

	ValidationResult ConstructionValidator::checkOutline(geometry::Ring ring, FoundationId ignore) const {
		const auto& c = *constraints_;
		if (static_cast<int>(ring.size()) > c.maxPoints) {
			return {ValidationCode::TooManyPoints, ring.size() - 1, 0, static_cast<double>(ring.size())};
		}

		const ValidationResult shape = checkShape(ring, /*closed=*/true);
		if (!shape.ok()) {
			return shape;
		}

		// Area, using the exact-ish signed area in m^2 (abs because winding is not
		// yet normalized at draw time).
		const double area = std::abs(geometry::signedAreaSquareMeters(ring));
		if (area < static_cast<double>(c.minAreaSquareMeters)) {
			return {ValidationCode::AreaTooSmall, 0, 0, area};
		}
		if (area > static_cast<double>(c.maxAreaSquareMeters)) {
			return {ValidationCode::AreaTooLarge, 0, 0, area};
		}

		// Overlap and clearance against committed foundations. The world's commit
		// path re-checks overlap with CCW-normalized winding; doing it here gives the
		// same reject at draw time so the user never gets a click the commit refuses.
		geometry::ensureCounterClockwise(ring);
		for (const Foundation& other : world_->foundations()) {
			if (other.id == ignore) {
				continue;
			}
			if (geometry::ringsInteriorOverlap(ring, other.ring)) {
				return {ValidationCode::OverlapsExisting, 0, 0, 0.0};
			}
			if (foundationsTooClose(ring, other.ring, c.pathingClearanceMm)) {
				return {ValidationCode::TooCloseToFoundation, 0, 0, 0.0};
			}
		}
		return checkClearOfRemovals(ring, ignore);
	}

	ValidationResult ConstructionValidator::checkClearOfRemovals(const geometry::Ring& ring, FoundationId changing) const {
		const Foundation* edited = world_->get(changing);
		for (const FloorRemoval& removal : world_->removals()) {
			const Foundation* target = world_->get(removal.target);
			if (removal.target != changing && target != nullptr &&
				touchesRemovedPart(ring, edited != nullptr ? &edited->ring : nullptr, removal, target->ring)) {
				return {ValidationCode::BeingRemoved, 0, 0, 0.0};
			}
		}
		return {};
	}

	// --- Foundation Modify ----------------------------------------------------

	bool ConstructionValidator::attachNearCorner(const geometry::Ring& ring, const geometry::Vec2i64& point) const {
		const geometry::Int128 onCorner = geometry::Int128::product(geometry::kChainAttachToleranceMm, geometry::kChainAttachToleranceMm);
		const geometry::Int128 spacing = geometry::Int128::product(constraints_->minVertexSpacingMm, constraints_->minVertexSpacingMm);
		for (const geometry::Vec2i64& corner : ring) {
			const geometry::Vec2i64 offset = point - corner;
			const geometry::Int128	squared = geometry::dot(offset, offset);
			if (squared > onCorner && squared < spacing) {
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
		const Foundation* target = world_->get(targetId);
		if (target == nullptr) {
			return {ValidationCode::FoundationNotFound, 0, 0, 0.0};
		}
		const bool candidateOnOutline = geometry::pointOnOutline(target->ring, candidateMm);
		if (pointsMm.empty()) {
			if (!candidateOnOutline) {
				return {ValidationCode::ModifyStartOffEdge, 0, 0, 0.0};
			}
			if (attachNearCorner(target->ring, candidateMm)) {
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
		// A chain back on its first point attaches at one point, which validateModify names.
		if (candidateOnOutline) {
			if (attachNearCorner(target->ring, candidateMm)) {
				return {ValidationCode::ModifyAttachNearCorner, chain.size() - 1, 0, 0.0};
			}
			return {};
		}
		const ValidationResult simple = checkSimple(chain, /*closed=*/false);
		if (!simple.ok()) {
			return simple;
		}
		const geometry::ChainProgress progress = geometry::followChain(target->ring, chain);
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
		if (static_cast<int>(chainMm.size()) > constraints_->maxPoints) {
			return reject({ValidationCode::TooManyPoints, chainMm.size() - 1, 0, static_cast<double>(chainMm.size())});
		}

		const Foundation*			target = world_->get(targetId);
		const geometry::ChainSplice splice = geometry::spliceChain(target->ring, chainMm);
		if (splice.status == geometry::ChainSpliceStatus::StartOffOutline) {
			return rejectCode(ValidationCode::ModifyStartOffEdge);
		}
		if (splice.status == geometry::ChainSpliceStatus::CrossesOutline) {
			return rejectCode(ValidationCode::ModifyCrossesEdge);
		}
		if (attachNearCorner(target->ring, chainMm.front()) || attachNearCorner(target->ring, chainMm.back())) {
			return rejectCode(ValidationCode::ModifyAttachNearCorner);
		}
		if (splice.status == geometry::ChainSpliceStatus::LiesOnOutline) {
			return rejectCode(subtract ? ValidationCode::ModifyNothingToRemove : ValidationCode::ModifyNothingToAdd);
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

		FoundationModifyResult result;
		result.subtract = subtract;
		result.validation = checkOutline(splice.outline, targetId);
		if (!result.validation.ok()) {
			return reject(result.validation);
		}

		if (subtract && target->state == FoundationState::Built && items_ != nullptr) {
			std::vector<glm::vec2> piece;
			piece.reserve(splice.piece.size());
			for (const geometry::Vec2i64& point : splice.piece) {
				const ::cedar::Vec2 meters = geometry::dequantize(point);
				piece.emplace_back(meters.x, meters.y);
			}
			if (itemMeetsArea(*items_, piece)) {
				return rejectCode(ValidationCode::ItemInstalledThere);
			}
		}

		// The exact complement of a wall still on its host, so no wall is left outside the outline.
		if (subtract) {
			result.takenWalls = wallsOutsideOutline(*world_, targetId, splice.outline);
			for (const Opening& opening : world_->openings()) {
				if (std::find(result.takenWalls.begin(), result.takenWalls.end(), opening.segment) != result.takenWalls.end()) {
					result.takenOpenings.push_back(opening.id);
				}
			}
		}

		result.outline = splice.outline;
		result.piece = splice.piece;
		return result;
	}

	// --- Walls --------------------------------------------------------------

	bool ConstructionValidator::bandMeetsRemoval(
		const geometry::Vec2i64& a,
		const geometry::Vec2i64& b,
		std::int64_t			 halfThicknessMillimeters
	) const {
		const geometry::Ring band = halfThicknessMillimeters > 0 ? geometry::band(a, b, halfThicknessMillimeters) : geometry::Ring{a, b};
		return world_->removalMeeting(band) != kInvalidRemoval;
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
		const Foundation* f = world_->get(host);
		return f != nullptr && bandContainedInRing(a, b, halfThicknessMillimeters, f->ring);
	}

	bool closesWallChain(const std::vector<::cedar::Vec2>& points, ::cedar::Vec2 candidate) {
		return points.size() >= kMinClosingWallChainPoints && geometry::quantize(candidate) == geometry::quantize(points.front());
	}

	ValidationResult ConstructionValidator::validateWallPoint(
		const std::vector<::cedar::Vec2>& points,
		::cedar::Vec2					   candidate,
		const assets::ThicknessPreset& thickness,
		FoundationId						   host
	) const {
		// First point: no direction yet, so only the lower bound applies (matches foundation
		// validatePoint otherwise: always placeable).
		if (points.empty()) {
			if (world_->removalAt(geometry::quantize(candidate)) != kInvalidRemoval) {
				return {ValidationCode::BeingRemoved, 0, 0, 0.0};
			}
			if (const ValidationResult onOpening = checkPointClearOfOpenings(candidate); !onOpening.ok()) {
				return {onOpening.code, 0, 0, onOpening.measuredValue};
			}
			return {};
		}

		const auto&				c = *constraints_;
		const geometry::Vec2i64 prev = geometry::quantize(points.back());
		const geometry::Vec2i64 cand = geometry::quantize(candidate);
		const std::size_t		candIndex = points.size();

		// Min segment length: the new segment prev->candidate. Strict-< so a segment
		// exactly minSegmentLength long passes (matches minVertexSpacing convention).
		const auto d = cand - prev;
		const auto sq = geometry::dot(d, d);
		if (sq < geometry::Int128::product(c.minSegmentLengthMm, c.minSegmentLengthMm)) {
			const double mm = std::sqrt(sq.toDouble());
			return {ValidationCode::SegmentTooShort, candIndex, 0, mm / static_cast<double>(geometry::kMillimetersPerMeter)};
		}

		// Junction angle at the previous vertex, between the prior segment and the
		// new one. Only when there is a prior segment to turn off of.
		if (points.size() >= 2) {
			const geometry::Vec2i64 before = geometry::quantize(points[points.size() - 2]);
			const double			angle = cornerAngleDegrees(before, prev, cand);
			if (tighterThanJunction(angle, c)) {
				return {ValidationCode::AngleTooSharp, points.size() - 1, 0, angle};
			}
		}

		// A closing segment also makes a corner at the first vertex, between it and
		// the chain's first segment.
		const bool closing = closesWallChain(points, candidate);
		if (closing) {
			const double angle = cornerAngleDegrees(prev, cand, geometry::quantize(points[1]));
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
			const geometry::Vec2i64 e0 = geometry::quantize(points[i]);
			const geometry::Vec2i64 e1 = geometry::quantize(points[i + 1]);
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
		::cedar::Vec2					   a,
		::cedar::Vec2					   b,
		const assets::ThicknessPreset& thickness,
		FoundationId						   host
	) const {
		if (const ValidationResult span = validateWallSpan(a, b, thickness, host); !span.ok()) {
			return span;
		}
		const geometry::Vec2i64		 start = geometry::quantize(a);
		const geometry::Vec2i64		 end = geometry::quantize(b);
		const std::vector<AddedWall> added{{.start = start, .end = end, .halfThicknessMm = thickness.halfThicknessMm, .host = host}};
		if (!nearAWallAcrossASeam(*world_, added, constraints_->minParallelClearanceMm)) {
			return {};
		}
		ConstructionWorld trial = *world_;
		if (!trial.commitSegment(start, end, thickness.material, thickness.name, host, trial.version()).ok()) {
			return {};
		}
		return judgeSeams(trial, added, std::nullopt).result;
	}

	ValidationResult ConstructionValidator::validateWallSpan(
		::cedar::Vec2					 a,
		::cedar::Vec2					 b,
		const assets::ThicknessPreset&	 thickness,
		FoundationId					 host,
		std::optional<geometry::Vec2i64> chainGoesOnTo
	) const {
		const auto&				c = *constraints_;
		const geometry::Vec2i64 qa = geometry::quantize(a);
		const geometry::Vec2i64 qb = geometry::quantize(b);
		if (chainGoesOnTo == qa || chainGoesOnTo == qb) {
			chainGoesOnTo.reset();
		}

		// Length (strict-< at-threshold passes).
		const auto d = qb - qa;
		const auto sq = geometry::dot(d, d);
		if (sq < geometry::Int128::product(c.minSegmentLengthMm, c.minSegmentLengthMm)) {
			const double mm = std::sqrt(sq.toDouble());
			return {ValidationCode::SegmentTooShort, 0, 0, mm / static_cast<double>(geometry::kMillimetersPerMeter)};
		}

		// Host containment.
		if (!bandContainedInFoundation(qa, qb, thickness.halfThicknessMm, host)) {
			return {ValidationCode::NotContainedInHostFoundation, 0, 0, 0.0};
		}
		if (bandMeetsRemoval(qa, qb, thickness.halfThicknessMm)) {
			return {ValidationCode::BeingRemoved, 0, 0, 0.0};
		}

		// The candidate footprint, built once.
		const std::int64_t	 half = thickness.halfThicknessMm;
		const geometry::Ring candBand = half > 0 ? geometry::band(qa, qb, half) : geometry::Ring{qa, qb};

		const std::int64_t			   clearance = c.minParallelClearanceMm;
		const geometry::Vec2i64		   low{std::min(qa.x, qb.x), std::min(qa.y, qb.y)};
		const geometry::Vec2i64		   high{std::max(qa.x, qb.x), std::max(qa.y, qb.y)};
		std::vector<NearbyWall>		   nearby;
		bool						   startJoined = false;
		bool						   endJoined = false;
		const std::vector<WallContact> contacts = meetWalls(*world_, qa, qb);
		for (std::size_t index = 0; index < contacts.size(); ++index) {
			const WallSegment& s = world_->segments()[index];
			const Vertex*	   sv0 = world_->getVertex(s.v0);
			const Vertex*	   sv1 = world_->getVertex(s.v1);
			if (sv0 == nullptr || sv1 == nullptr) {
				continue;
			}
			const geometry::Vec2i64& e0 = sv0->pos;
			const geometry::Vec2i64& e1 = sv1->pos;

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
				if (const double angle = joinAngleDegrees(qa, qb, s, e0, e1, joint); tighterThanJunction(angle, c)) {
					return {ValidationCode::AngleTooSharp, 0, 0, angle};
				}
				if (joint != e0 && joint != e1 &&
					(!bandContainedInFoundation(e0, joint, otherHalf, s.hostFoundation) ||
					 !bandContainedInFoundation(joint, e1, otherHalf, s.hostFoundation))) {
					return {ValidationCode::NotContainedInHostFoundation, 0, 0, 0.0};
				}
				if (joint != qa && joint != qb &&
					(!bandContainedInFoundation(qa, joint, half, host) || !bandContainedInFoundation(joint, qb, half, host))) {
					return {ValidationCode::NotContainedInHostFoundation, 0, 0, 0.0};
				}
				startJoined = startJoined || joint == qa;
				endJoined = endJoined || joint == qb;
				nearby.push_back({&s, otherHalf > 0 ? geometry::band(e0, e1, otherHalf) : geometry::Ring{e0, e1}, otherHalf, true});
				continue;
			}

			// Bands this far apart neither overlap nor come within the clearance.
			const std::int64_t reach = half + otherHalf + clearance;
			if (std::max(e0.x, e1.x) < low.x - reach || std::min(e0.x, e1.x) > high.x + reach || std::max(e0.y, e1.y) < low.y - reach ||
				std::min(e0.y, e1.y) > high.y + reach) {
				continue;
			}
			const geometry::Ring otherBand = otherHalf > 0 ? geometry::band(e0, e1, otherHalf) : geometry::Ring{e0, e1};
			if (bandsOverlap(candBand, otherBand)) {
				return {ValidationCode::WallsOverlap, 0, 0, 0.0};
			}
			nearby.push_back({&s, otherBand, otherHalf, false});
		}

		// After every overlap, so a wall that overlaps or runs along another reports that first. Across a seam,
		// checkSeamClosures judges walls this near instead.
		const NewWall candidate{
			.start = qa,
			.end = qb,
			.halfThicknessMm = half,
			.host = host,
			.band = candBand,
			.startJoined = startJoined,
			.endJoined = endJoined,
			.goesOnTo = chainGoesOnTo,
		};
		for (const NearbyWall& other : nearby) {
			if (!other.joined && !acrossASeam(*world_, host, other.wall->hostFoundation) &&
				gapTooNarrow(*world_, c, candidate, other, nearby)) {
				return {ValidationCode::WallClearanceTooSmall, 0, 0, 0.0};
			}
		}

		return checkSpanClearOfOpenings(a, b, thickness, host);
	}

	bool ConstructionValidator::reachesAcrossASeam(const std::vector<AddedWall>& walls) const {
		return nearAWallAcrossASeam(*world_, walls, constraints_->minParallelClearanceMm);
	}

	SeamVerdict ConstructionValidator::checkSeamClosures(
		const ConstructionWorld&	  after,
		const std::vector<AddedWall>& added,
		std::optional<AddedWall>	  openEnd
	) const {
		if (!nearAWallAcrossASeam(*world_, added, constraints_->minParallelClearanceMm)) {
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
			seamsBefore_ = seamState(*world_, SeamWalls::Every, clearance);
		}
		const SeamState seamsAfter = seamState(after, SeamWalls::Every, clearance);

		// A pair after is one already unclosed before when each of its walls lies along a wall of a pair before:
		// a commit that splits a wall gives its pieces new ids.
		const auto line = [](const ConstructionWorld& world,
							 SegmentId				  id) -> std::optional<std::pair<geometry::Vec2i64, geometry::Vec2i64>> {
			const WallSegment* wall = world.getSegment(id);
			const Vertex*	   start = wall != nullptr ? world.getVertex(wall->v0) : nullptr;
			const Vertex*	   end = wall != nullptr ? world.getVertex(wall->v1) : nullptr;
			if (start == nullptr || end == nullptr) {
				return std::nullopt;
			}
			return std::pair{start->pos, end->pos};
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
				const std::optional<geometry::Ring> otherBand = bandOf(after, *otherWall);
				if (otherBand && bandsCloserThan(cap, *otherBand, clearance) &&
					endWithinFlushReachOf(after, openEnd->end, openEnd->halfThicknessMm, openEnd->host, otherWall->hostFoundation)) {
					return true;
				}
			}
			return false;
		};
		SeamVerdict verdict;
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
			if (standing != nullptr && openingMeetsSeamClosure(*world_, seamsBefore_->closures, *standing, marginMeters)) {
				continue;
			}
			for (const SeamClosure& closure : seamsAfter.closures) {
				if (openingMeetsSeamClosure(after, {closure}, opening, marginMeters)) {
					verdict.result = {ValidationCode::WallEndsOnOpening, 0, 0, 0.0};
					verdict.walls.push_back(closure.wall);
					verdict.walls.push_back(closure.partner);
				}
			}
		}
		return verdict;
	}

	// --- Openings -----------------------------------------------------------

	ValidationResult ConstructionValidator::checkPointClearOfOpenings(::cedar::Vec2 point) const {
		const geometry::Vec2i64 joint = geometry::quantize(point);
		const SegmentId			landsOn = wallUnderEnd(*world_, joint);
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
			const double				  gap = gapToOpening(*world_, opening, joint, halfWidthMeters);
			if (gap < marginMeters) {
				return {ValidationCode::WallEndsOnOpening, 0, 0, gap};
			}
		}
		return {};
	}

	ValidationResult ConstructionValidator::checkSpanClearOfOpenings(
		::cedar::Vec2 a, ::cedar::Vec2 b, const assets::ThicknessPreset& thickness, FoundationId host
	) const {
		const geometry::Vec2i64 spanStart = geometry::quantize(a);
		const geometry::Vec2i64 spanEnd = geometry::quantize(b);
		const auto&				registry = assets::ConstructionRegistry::Get();
		const double			marginMeters = static_cast<double>(constraints_->openingMarginMeters);

		// The openings whose host wall the span touches (an end on its interior, an end or a pass through one of its
		// vertices, or a run along it; a proper crossing is refused elsewhere), leaving out those too far from the
		// contact for the junction's trim to reach them. A trim the offsetter cannot resolve at all (it rejects the
		// graph) would refuse a far door too; skipping those leaves such a wall to the renderer's centerline fallback,
		// as it is for a wall with no door near it.
		std::vector<OpeningId> touched;
		if (!world_->openings().empty()) {
			const std::vector<WallContact> contacts = meetWalls(*world_, spanStart, spanEnd);
			for (const Opening& opening : world_->openings()) {
				// Contacts are in segments() order, which is ascending id.
				const auto contact = std::ranges::lower_bound(contacts, opening.segment, {}, &WallContact::wall);
				if (contact == contacts.end() || contact->wall != opening.segment || contact->meeting == WallMeeting::Apart || contact->meeting == WallMeeting::Crossing) {
					continue;
				}
				const assets::OpeningTypeDef* type = registry.getOpeningType(opening.type);
				const double				  halfWidthMeters = type != nullptr ? static_cast<double>(type->widthMeters) / 2.0 : 0.0;
				if (!openingFarFromSpan(*world_, opening, halfWidthMeters, spanStart, spanEnd, *contact, thickness.halfThicknessMm, marginMeters)) {
					touched.push_back(opening.id);
				}
			}
		}
		if (touched.empty()) {
			return {};
		}

		// A refused commit means a hard topology rule the wall validators check on their own (the segment validator's
		// loops cover every commitSegment refusal; the point validator defers to the commit), so it is not an opening's.
		ConstructionWorld trial = *world_;
		if (!trial.commitSegment(spanStart, spanEnd, thickness.material, thickness.name, host, trial.version()).ok()) {
			return {};
		}
		// A shortfall of a few micrometres is float round-off from the split's rescale of t, not a lost margin: its
		// measured value is the clearance in meters, to be at least the margin.
		const auto withinTolerance = [marginMeters](const ValidationResult& result) {
			if (result.ok()) {
				return true;
			}
			const bool measuredAgainstMargin =
				result.code == ValidationCode::OpeningMarginTooSmall || result.code == ValidationCode::OpeningOverlap;
			return measuredAgainstMargin && marginMeters - result.measuredValue <= kMarginToleranceMeters;
		};
		const ConstructionValidator before(*constraints_, *world_);
		const ConstructionValidator after(*constraints_, trial);
		for (const OpeningId id : touched) {
			const Opening* standing = world_->getOpening(id);
			const Opening* rehosted = trial.getOpening(id);
			if (standing == nullptr || rehosted == nullptr) {
				continue;
			}
			// The check after the split first: it is the one that usually passes, and the one before does not depend on the span.
			// An OpeningSegmentInvalid here (the offsetter rejects the trial graph) reads as "in the way" for a door that
			// is near the contact; a far door never gets this far (the wall would be drawn as bare centerlines either way).
			const ValidationResult result =
				after.validateOpening(rehosted->segment, rehosted->t, rehosted->type, rehosted->material, rehosted->thicknessPreset, id);
			if (withinTolerance(result)) {
				continue;
			}
			if (withinTolerance(before.validateOpening(
					standing->segment, standing->t, standing->type, standing->material, standing->thicknessPreset, id
				))) {
				return {ValidationCode::WallEndsOnOpening, 0, 0, result.measuredValue};
			}
			// Already wrong where it stands, so not this wall's doing; but the new junction must not take any more of
			// its room. At each end of the piece it now sits on that the span touches, its clearance after must be at
			// least the margin, or, where it was already short of that, no less than it was; a new end, made by a split,
			// had no clearance before and takes the margin. A trial graph the offsetter cannot resolve refuses it, unless
			// the graph as it stands could not be resolved either (nothing got worse).
			const assets::OpeningTypeDef* type = registry.getOpeningType(standing->type);
			const double				  halfWidthMeters = type != nullptr ? static_cast<double>(type->widthMeters) / 2.0 : 0.0;
			const std::optional<EndClearances> afterClearances = endClearances(trial, *rehosted, halfWidthMeters, marginMeters);
			const std::optional<EndClearances> standingClearances = endClearances(*world_, *standing, halfWidthMeters, marginMeters);
			if (!afterClearances) {
				// Unresolvable after: worse than before only if it could be resolved before.
				if (standingClearances) {
					return {ValidationCode::WallEndsOnOpening, 0, 0, result.measuredValue};
				}
				continue;
			}
			const WallSegment*				   oldWall = world_->getSegment(standing->segment);
			const WallSegment*				   newWall = trial.getSegment(rehosted->segment);
			const geometry::Vec2i64			   oldStart = world_->getVertex(oldWall->v0)->pos;
			const geometry::Vec2i64			   oldEnd = world_->getVertex(oldWall->v1)->pos;
			for (const bool atStart : {true, false}) {
				const geometry::Vec2i64 endPos = trial.getVertex(atStart ? newWall->v0 : newWall->v1)->pos;
				if (endPos != spanStart && endPos != spanEnd && !restsOnWallInterior(endPos, spanStart, spanEnd)) {
					continue;
				}
				double wanted = marginMeters;
				if (standingClearances && endPos == oldStart) {
					wanted = std::min(wanted, standingClearances->atStart);
				} else if (standingClearances && endPos == oldEnd) {
					wanted = std::min(wanted, standingClearances->atEnd);
				}
				const double room = atStart ? afterClearances->atStart : afterClearances->atEnd;
				if (room < wanted - kMarginToleranceMeters) {
					return {ValidationCode::WallEndsOnOpening, 0, 0, room};
				}
			}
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
		const WallSegment* wall = world_->getSegment(segment);
		if (wall == nullptr || world_->getVertex(wall->v0) == nullptr || world_->getVertex(wall->v1) == nullptr) {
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
		if (t < range->minT || t > range->maxT) {
			const double clearV0 = t * lengthM - halfWidthM - range->trimAtV0Meters;
			const double clearV1 = (1.0 - t) * lengthM - halfWidthM - range->trimAtV1Meters;
			return {ValidationCode::OpeningMarginTooSmall, 0, 0, std::min(clearV0, clearV1)};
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
			if (gap < marginM) {
				return {ValidationCode::OpeningOverlap, 0, 0, gap};
			}
		}

		// 7. Clear of where a neighbour's wall closes a seam against this one. A closure meets a wall only where a
		// wall across the seam comes within the clearance of it.
		const Opening placed{.segment = segment, .t = t, .type = type};
		const assets::ThicknessPreset* wallPreset = reg.getThicknessPreset(wall->material, wall->thicknessPreset);
		const AddedWall				   standing{
						   .start = world_->getVertex(wall->v0)->pos,
						   .end = world_->getVertex(wall->v1)->pos,
						   .halfThicknessMm = wallPreset != nullptr ? wallPreset->halfThicknessMm : 0,
						   .host = wall->hostFoundation,
		   };
		if (nearAWallAcrossASeam(*world_, {standing}, constraints_->minParallelClearanceMm) &&
			openingMeetsSeamClosure(*world_, seamClosures(*world_, SeamWalls::Every), placed, marginM)) {
			return {ValidationCode::OpeningOntoWall, 0, 0, 0.0};
		}

		return {};
	}

} // namespace construction
