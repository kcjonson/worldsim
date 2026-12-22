#include "NavInputBuilder.h"

#include "construction/OpeningGeometry.h"
#include "construction/SeamClosure.h"
#include "construction/StructureFrame.h"

#include <assets/placement/InstanceTransform.h>
#include <cedar/utils/Log.h>
#include <contour/ClipRing.h>
#include <core/Vec2i64.h>
#include <nav/LimitPolygon.h>
#include <offset/WallOffset.h>
#include <polygon/Polygon.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <unordered_map>
#include <utility>

namespace nav {

	namespace {

		namespace gnav = geometry::nav;

		constexpr std::int64_t kTileMm = geometry::kMillimetersPerMeter; // 1 tile == 1 m == 1000 mm

		// `key` as an offset into the tag range `range`, stopping the game when it does not fit.
		std::int64_t tagInRange(std::int64_t range, std::uint64_t key) {
			assert(range < kBlockerGroupTagRanges);
			if (key >= static_cast<std::uint64_t>(kBlockerGroupTagRange)) {
				LOG_ERROR(Engine, "[Nav] A blocker group key outgrew its tag range");
				std::abort();
			}
			return geometry::nav::kBlockerGroupTagBase + range * kBlockerGroupTagRange + static_cast<std::int64_t>(key);
		}

		std::uint64_t packedPair(std::uint64_t lower, std::uint64_t higher) {
			if (lower >= higher || higher >= (std::uint64_t{1} << kPackedIdBits)) {
				LOG_ERROR(Engine, "[Nav] A seam closure's ids outgrew the bits its tag packs them in");
				std::abort();
			}
			return (lower << kPackedIdBits) | higher;
		}

	} // namespace

	std::int64_t junctionTag(construction::VertexId vertex) {
		return tagInRange(0, vertex);
	}

	std::int64_t seamEndTag(construction::VertexId end) {
		return tagInRange(1, end);
	}

	std::int64_t seamBackToBackTag(construction::SegmentId lower, construction::SegmentId higher) {
		return tagInRange(2, packedPair(lower, higher));
	}

	std::int64_t seamCornerTag(construction::VertexId lower, construction::VertexId higher) {
		return tagInRange(3, packedPair(lower, higher));
	}

	gnav::NavInputPolygon meshLimit(const geometry::Vec2i64& centreMm, std::int64_t rangeMm) {
		return {gnav::limitPolygon(centreMm, rangeMm), false, kProvenanceBorder};
	}

	geometry::Ring limitOnSheet(const geometry::Ring& outline, const SheetRows& rows) {
		const auto [west, east] = std::minmax_element(
			outline.begin(), outline.end(), [](const geometry::Vec2i64& a, const geometry::Vec2i64& b) { return a.x < b.x; }
		);
		// Only the rows cut: the box is a millimetre wider than the outline east and west.
		std::vector<geometry::Ring> pieces = geometry::clipRingToRect(outline, {{west->x - 1, rows.lowMm}, {east->x + 1, rows.highMm}});
		assert(pieces.size() == 1 && "a convex outline round a place on the sheet is cut to one piece");
		return std::move(pieces.front());
	}

	void appendChunkWater(
		world::ChunkCoordinate chunk, const world::ChunkTerrainPolygons& polygons, std::vector<gnav::NavInputPolygon>& out
	) {
		const geometry::Vec2i64 corner = sheetMillimeters(world::WorldPoint(chunk, glm::dvec2(0.0)));
		for (const world::TerrainRing& terrain : polygons.navRings) {
			if (terrain.ring.size() < 3) {
				continue;
			}
			geometry::Ring ring;
			ring.reserve(terrain.ring.size());
			for (const geometry::Vec2i64& vertex : terrain.ring) {
				ring.push_back(corner + vertex);
			}
			if (terrain.blocksMovement) {
				out.push_back({std::move(ring), true, kProvenanceWater, gnav::kNoOpening, terrain.holeCapable});
			} else {
				out.push_back({.ring = std::move(ring), .blocked = true, .provenanceId = kProvenanceFord, .coverOnly = true});
			}
		}
	}

	bool faceInFord(const gnav::PatchableMesh& mesh, std::int32_t tri) {
		const std::vector<gnav::RingId>& cover = mesh.cover(tri);
		return std::any_of(cover.begin(), cover.end(), [&mesh](gnav::RingId ring) {
			return ring != gnav::kGroundToken && mesh.ring(ring).polygon.provenanceId == kProvenanceFord;
		});
	}

	std::optional<gnav::NavInputPolygon>
	placedObstacleRing(world::WorldPoint at, const assets::PlacedEntity& entity, const assets::AssetRegistry& registry) {
		geometry::Ring ring;
		if (!placedObstacleOutline(at, entity, registry, ring)) {
			return std::nullopt;
		}
		return gnav::NavInputPolygon{std::move(ring), true, kProvenancePlaced};
	}

	namespace {

		// How far the pad can add to a collider's reach: its corner, at scale 1.
		float padCornerReachMeters() {
			return std::sqrt(2.0F) * static_cast<float>(kPlacedObstaclePadMm) / static_cast<float>(kTileMm);
		}

	} // namespace

	float placedObstacleReachMeters(const assets::AssetRegistry& registry) {
		return registry.maxCollisionReachMeters() + padCornerReachMeters() * registry.maxCollidingScale();
	}

	std::span<const assets::CollisionShape> placedObstacleColliders(const assets::AssetDefinition& def, std::uint8_t ageClass) {
		if (def.parts != nullptr) {
			return def.partsColliders;
		}
		const assets::CollisionShape& collision = def.collisionFor(ageClass);
		return collision.blocks() ? std::span<const assets::CollisionShape>(&collision, 1) : std::span<const assets::CollisionShape>{};
	}

	float placedObstacleLocalReachMeters(const assets::CollisionShape& collision) {
		return collision.reachMeters() + padCornerReachMeters();
	}

	bool placedObstacleOutline(
		world::WorldPoint at, const assets::PlacedEntity& entity, const assets::AssetRegistry& registry, geometry::Ring& ring
	) {
		const assets::AssetDefinition* def = registry.getDefinition(entity.defName);
		if (def == nullptr) {
			ring.clear();
			return false;
		}
		return placedObstacleOutline(at, entity, def->collisionFor(entity.traits.ageClass), ring);
	}

	bool placedObstacleOutline(
		world::WorldPoint at, const assets::PlacedEntity& entity, const assets::CollisionShape& collision, geometry::Ring& ring
	) {
		ring.clear();
		if (!collision.blocks()) {
			return false;
		}

		// Every shape goes to the world through the one instance transform: a rect as its four
		// corners, padded in its local frame before scale, a polygon as its points. Each corner is
		// its offset from the entity's point, rounded to the millimetre once from the exact point, and taken as the copy
		// nearest the entity's own millimetres: those jump by the period at the half-width line, which an
		// outline astride it would otherwise be torn across.
		const assets::InstanceTransform transform({0.0F, 0.0F}, entity.rotation, entity.scale);
		const geometry::Vec2i64			middle = sheetMillimeters(at);
		const std::int64_t				period = sheetPeriodMillimeters(at.sheet());
		const auto						cornerAt = [&](glm::vec2 local) {
			 return geometry::lift(sheetMillimeters(at + glm::dvec2(transform.toWorld(local))), middle, period);
		};
		if (collision.type == assets::CollisionShapeType::Rect) {
			const float		pad	  = static_cast<float>(kPlacedObstaclePadMm) / static_cast<float>(kTileMm);
			const glm::vec2 reach = collision.halfExtentsMeters + glm::vec2{pad, pad};
			ring.reserve(4);
			for (const glm::vec2 corner : {glm::vec2{-1.0F, -1.0F}, glm::vec2{1.0F, -1.0F}, glm::vec2{1.0F, 1.0F}, glm::vec2{-1.0F, 1.0F}}) {
				ring.push_back(cornerAt(collision.offsetMeters + corner * reach));
			}
		} else if (collision.type == assets::CollisionShapeType::Polygon) {
			ring.reserve(collision.pointsMeters.size());
			for (const glm::vec2& point : collision.pointsMeters) {
				ring.push_back(cornerAt(point));
			}
		}

		// A negative entity scale would flip winding; normalize so blocked rings
		// are CCW like the rest, and drop anything degenerate.
		if (ring.size() < 3) {
			return false;
		}
		geometry::ensureCounterClockwise(ring);
		return geometry::windingOrder(ring) != geometry::Winding::Degenerate;
	}

	void shiftWalls(std::vector<gnav::NavInputPolygon>& polys, std::size_t firstPolygon, std::vector<gnav::DoorPortal>& doors,
					std::size_t firstDoor, const geometry::Vec2i64& offsetMm) {
		if (offsetMm == geometry::Vec2i64{0, 0}) {
			return;
		}
		for (std::size_t index = firstPolygon; index < polys.size(); ++index) {
			for (geometry::Vec2i64& point : polys[index].ring) {
				point = point + offsetMm;
			}
		}
		for (std::size_t index = firstDoor; index < doors.size(); ++index) {
			doors[index].a = doors[index].a + offsetMm;
			doors[index].b = doors[index].b + offsetMm;
		}
	}

	void extractWalls(const construction::ConstructionWorld& world, const construction::StructureGroup& structure,
					  const assets::ConstructionRegistry& registry, std::vector<gnav::NavInputPolygon>& outPolys,
					  std::vector<gnav::DoorPortal>& outDoors, std::vector<WallJunction>* outJunctions) {
		const world::Frame& frame = structure.frame;
		// The BUILT segments as the offsetter takes them, with a parallel list of their ids for
		// door spans and provenance.
		std::vector<geometry::WallSegment>				   geoSegments;
		std::vector<construction::SegmentId>			   segmentIds;
		std::vector<std::array<construction::VertexId, 2>> segmentEnds;
		for (const construction::WallSegment& seg : world.segments()) {
			if (!construction::isBuilt(seg) || !structure.holdsWall(seg.id)) {
				continue;
			}
			const std::optional<geometry::Vec2i64> v0 = construction::vertexInFrame(frame, world, seg.v0);
			const std::optional<geometry::Vec2i64> v1 = construction::vertexInFrame(frame, world, seg.v1);
			if (!v0 || !v1) {
				continue;
			}
			const auto* preset = registry.getThicknessPreset(seg.material, seg.thicknessPreset);
			const std::int64_t half = (preset != nullptr) ? preset->halfThicknessMm : 0;
			if (half <= 0) {
				continue;
			}
			geoSegments.push_back({*v0, *v1, half});
			segmentIds.push_back(seg.id);
			segmentEnds.push_back({seg.v0, seg.v1});
		}

		if (geoSegments.empty()) {
			return;
		}

		std::unordered_map<construction::SegmentId, std::size_t> segIndexById;
		for (std::size_t i = 0; i < segmentIds.size(); ++i) {
			segIndexById[segmentIds[i]] = i;
		}
		std::vector<std::uint8_t> hostsDoor(geoSegments.size(), 0);

		for (const construction::Opening& op : world.openings()) {
			if (op.state != construction::FoundationState::Built) {
				continue;
			}
			const auto* type = registry.getOpeningType(op.type);
			if (type == nullptr) {
				continue;
			}
			// The footprint is the band over the opening's clear-width sub-span,
			// CCW with 4 verts walked aLeft, bLeft, bRight, aRight (geometry::band).
			// Its two SHORT edges are the jambs: aLeft-aRight and bLeft-bRight. The
			// jamb POINTS that bound the passage are the centerline-crossing midpoints
			// of those short edges, which sit on the wall centerline. Computed for
			// windows too so every opening is spatially addressable.
			const geometry::Ring footprint = construction::openingFootprint(world, frame, op);
			if (footprint.size() < 4) {
				continue;
			}
			const geometry::Vec2i64 aLeft	= footprint[0];
			const geometry::Vec2i64 bLeft	= footprint[1];
			const geometry::Vec2i64 bRight	= footprint[2];
			const geometry::Vec2i64 aRight	= footprint[3];
			const geometry::Vec2i64 jambA{(aLeft.x + aRight.x) / 2, (aLeft.y + aRight.y) / 2};
			const geometry::Vec2i64 jambB{(bLeft.x + bRight.x) / 2, (bLeft.y + bRight.y) / 2};

			if (!type->pathable) {
				// Window: leave the band solid, emit a zero-clearance portal carrying
				// the jamb points so a later vision pass can locate the opening.
				outDoors.push_back({static_cast<std::int64_t>(op.id), jambA, jambB, 0});
				continue;
			}
			auto idxIt = segIndexById.find(op.segment);
			if (idxIt == segIndexById.end()) {
				continue; // door on a non-built / missing segment: nothing to cut
			}
			const geometry::WallSegment& host = geoSegments[idxIt->second];
			if (host.a == host.b) {
				continue;
			}
			hostsDoor[idxIt->second] = 1;
			outDoors.push_back({static_cast<std::int64_t>(op.id), jambA, jambB, type->widthMm});
		}

		// Each connected wall graph is resolved on its own, so a graph the offsetter rejects
		// (a wall its corners cut away, or a degenerate band) changes no other. Its walls are their
		// raw bands, untrimmed and with no junctions, which overlap at the corners: blocked ground
		// is safer than a hole in the navmesh. Their doors are cut out all the same, as sight cuts
		// them. Bands come out in segment order, then the junctions.
		struct Junction {
			geometry::Ring						 ring;
			construction::VertexId				 vertex = construction::kInvalidVertex;
			std::vector<construction::SegmentId> walls;
		};
		std::vector<std::vector<gnav::NavInputPolygon>> polygonsOfSegment(geoSegments.size());
		std::vector<Junction>							junctions;
		for (const std::vector<std::size_t>& graph : geometry::connectedWallGraphs(geoSegments)) {
			std::vector<geometry::WallSegment> members;
			members.reserve(graph.size());
			for (const std::size_t i : graph) {
				members.push_back(geoSegments[i]);
			}
			geometry::WallBands bands = geometry::resolveWallBands(members, geometry::kDefaultMiterLimit);
			if (!geometry::bandsAccepted(bands)) {
				bands = {.trimAtA = std::vector<std::int64_t>(members.size(), 0), .trimAtB = std::vector<std::int64_t>(members.size(), 0)};
				for (const geometry::WallSegment& member : members) {
					bands.bands.push_back(geometry::band(member.a, member.b, member.halfThicknessMm));
				}
			}

			// A segment hosting doors is its trimmed band in spans: the door spans are blocked faces
			// carrying their opening (truth -> walkable, belief -> gated at query time), the solid
			// spans carry none. Windows leave the band solid.
			std::vector<std::vector<geometry::WallGap>>			gaps(members.size());
			std::vector<std::vector<construction::OpeningId>> gapOpenings(members.size());
			bool												anyDoor = false;
			for (std::size_t k = 0; k < graph.size(); ++k) {
				if (hostsDoor[graph[k]] == 0) {
					continue;
				}
				construction::OpeningGaps doors =
					construction::openingGaps(world, *world.getSegment(segmentIds[graph[k]]), {.doorsOnly = true, .builtOnly = true});
				gaps[k]		   = std::move(doors.gaps);
				gapOpenings[k] = std::move(doors.openings);
				anyDoor		   = anyDoor || !gaps[k].empty();
			}
			const std::vector<std::vector<geometry::WallSpan>> spans =
				anyDoor ? geometry::wallSpans(members, gaps, bands) : std::vector<std::vector<geometry::WallSpan>>{};

			for (std::size_t k = 0; k < graph.size(); ++k) {
				const std::int64_t						 provenance = static_cast<std::int64_t>(segmentIds[graph[k]]);
				std::vector<gnav::NavInputPolygon>& polygons = polygonsOfSegment[graph[k]];
				if (gaps[k].empty()) {
					if (bands.bands[k].size() >= 3) {
						polygons.push_back({bands.bands[k], true, provenance});
					}
					continue;
				}
				for (const geometry::WallSpan& span : spans[k]) {
					const std::int64_t opening =
						span.gap == geometry::kSolidSpan ? gnav::kNoOpening : static_cast<std::int64_t>(gapOpenings[k][span.gap]);
					polygons.push_back({span.ring, true, provenance, opening});
				}
			}

			// Each junction is named by the vertex its walls meet at and lists every wall meeting there.
			for (std::size_t junctionIndex = 0; junctionIndex < bands.junctions.size(); ++junctionIndex) {
				if (bands.junctions[junctionIndex].size() < 3) {
					continue;
				}
				// resolveWallBands makes a junction only where two or more segments meet.
				assert(junctionIndex < bands.junctionSegments.size() && bands.junctionSegments[junctionIndex].size() >= 2);
				const std::vector<std::size_t>&				 incident = bands.junctionSegments[junctionIndex];
				const std::array<construction::VertexId, 2>& first	  = segmentEnds[graph[incident[0]]];
				const std::array<construction::VertexId, 2>& second	  = segmentEnds[graph[incident[1]]];
				const bool startMeets = (first[0] == second[0]) || (first[0] == second[1]);
				assert(startMeets || (first[1] == second[0]) || (first[1] == second[1]));
				Junction junction{.ring = bands.junctions[junctionIndex], .vertex = startMeets ? first[0] : first[1]};
				for (const std::size_t k : incident) {
					junction.walls.push_back(segmentIds[graph[k]]);
				}
				junctions.push_back(std::move(junction));
			}
		}

		for (std::vector<gnav::NavInputPolygon>& polygons : polygonsOfSegment) {
			std::move(polygons.begin(), polygons.end(), std::back_inserter(outPolys));
		}
		for (Junction& junction : junctions) {
			gnav::NavInputPolygon polygon{.ring = std::move(junction.ring), .blocked = true, .provenanceId = junctionTag(junction.vertex)};
			for (const construction::SegmentId wall : junction.walls) {
				polygon.blockerGroup.push_back(static_cast<std::int64_t>(wall));
			}
			if (outJunctions != nullptr) {
				outJunctions->push_back({outPolys.size(), std::move(junction.walls)});
			}
			outPolys.push_back(std::move(polygon));
		}
	}

	void appendSeamClosures(
		const construction::ConstructionWorld& world, const construction::StructureGroup& structure, std::vector<gnav::NavInputPolygon>& outPolys
	) {
		for (const construction::SeamClosure& closure : construction::seamClosures(world, structure, construction::SeamWalls::Built)) {
			if (closure.fill.size() < 3) {
				continue;
			}
			std::int64_t tag = 0;
			switch (closure.shape) {
				case construction::SeamClosureShape::EndToEnd:
				case construction::SeamClosureShape::EndToWallSide:
					tag = seamEndTag(closure.end);
					break;
				case construction::SeamClosureShape::BackToBack:
					tag = seamBackToBackTag(closure.wall, closure.partner);
					break;
				case construction::SeamClosureShape::CornerToCorner:
					tag = seamCornerTag(std::min(closure.end, closure.partnerEnd), std::max(closure.end, closure.partnerEnd));
					break;
			}
			outPolys.push_back(
				{.ring		   = closure.fill,
				 .blocked	   = true,
				 .provenanceId = tag,
				 .blockerGroup = {static_cast<std::int64_t>(closure.wall), static_cast<std::int64_t>(closure.partner)}}
			);
		}
	}

	gnav::NavInputPolygon borderRing(geometry::Vec2i64 minMm, geometry::Vec2i64 maxMm) {
		geometry::Ring ring = {
			{minMm.x, minMm.y},
			{maxMm.x, minMm.y},
			{maxMm.x, maxMm.y},
			{minMm.x, maxMm.y},
		};
		geometry::ensureCounterClockwise(ring);
		return {std::move(ring), false, kProvenanceBorder};
	}

} // namespace nav
