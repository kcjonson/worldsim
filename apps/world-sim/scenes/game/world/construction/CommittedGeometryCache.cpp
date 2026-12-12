#include "CommittedGeometryCache.h"

#include <assets/ConstructionRegistry.h>
#include <construction/OpeningGeometry.h>
#include <construction/WallShape.h>
#include <offset/WallOffset.h>
#include <cedar/utils/Log.h>
#include <cedar/vector/Tessellator.h>

#include <algorithm>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace world_sim {

	namespace {

		using assets::ConstructionRegistry;
		using assets::StyleColor;
		namespace ec = construction;

		cedar::Color toColor(StyleColor c) {
			return {c.r, c.g, c.b, c.a};
		}

		// Material palette color (front entry) with a config fallback.
		cedar::Color materialColor(const std::string& name, StyleColor fallback) {
			const auto* m = ConstructionRegistry::Get().getMaterial(name);
			if (m != nullptr && !m->pattern.palette.empty()) {
				const auto& c = m->pattern.palette.front();
				return {c.r / 255.0F, c.g / 255.0F, c.b / 255.0F, 1.0F};
			}
			return toColor(fallback);
		}

		cedar::Vec2 toWorld(geometry::Vec2i64 mm) {
			const auto w = geometry::dequantize(mm);
			return {w.x, w.y};
		}

		cedar::Rect boundsOf(std::span<const cedar::Vec2> pts) {
			if (pts.empty()) {
				return {0.0F, 0.0F, 0.0F, 0.0F};
			}
			float minX = pts[0].x;
			float maxX = pts[0].x;
			float minY = pts[0].y;
			float maxY = pts[0].y;
			for (const auto& p : pts) {
				minX = std::min(minX, p.x);
				maxX = std::max(maxX, p.x);
				minY = std::min(minY, p.y);
				maxY = std::max(maxY, p.y);
			}
			return {minX, minY, maxX - minX, maxY - minY};
		}

		std::vector<cedar::Vec2> dequantizeRing(const geometry::Ring& ring) {
			std::vector<cedar::Vec2> out;
			out.reserve(ring.size());
			for (const auto& v : ring) {
				out.push_back(toWorld(v));
			}
			return out;
		}

	} // namespace

	void CommittedGeometryCache::refresh(const construction::ConstructionWorld& world, std::span<const construction::SegmentId> undrawable) {
		const std::uint64_t renderingRevision = ConstructionRegistry::Get().renderingRevision();
		if (world.version() == builtVersion_ && renderingRevision == builtRenderingRevision_ &&
			std::equal(undrawable.begin(), undrawable.end(), builtUndrawable_.begin(), builtUndrawable_.end())) {
			return;
		}
		builtUndrawable_.assign(undrawable.begin(), undrawable.end());
		rebuild(world, undrawable);
		builtVersion_ = world.version();
		builtRenderingRevision_ = renderingRevision;
	}

	void CommittedGeometryCache::rebuild(const construction::ConstructionWorld& world, std::span<const construction::SegmentId> undrawable) {
		foundations_.clear();
		removals_.clear();
		flatWalls_.clear();
		openings_.clear();
		fallbackCenterlines_.clear();

		const auto& style = ConstructionRegistry::Get().rendering();

		// --- Foundations: dequantized ring + tessellated fill ----------------
		cedar::Tessellator	  tessellator;
		cedar::TessellatedMesh mesh;
		for (const auto& f : world.foundations()) {
			if (f.ring.size() < 3) {
				continue;
			}
			FoundationGeom g;
			g.ring = dequantizeRing(f.ring);
			// Triangulated in world space: the camera transform is affine, so the
			// triangles stay valid once the vertices are projected each frame. A ring
			// the tessellator refuses (past its 16-bit index range) is skipped, not
			// drawn wrong.
			if (!tessellator.Tessellate(cedar::VectorPath{g.ring, true}, mesh) || mesh.indices.size() < 3) {
				LOG_WARNING(Game, "Foundation #%llu (%zu vertices) failed to tessellate, not rendered", static_cast<unsigned long long>(f.id), f.ring.size());
				continue;
			}
			g.fillVertices = std::move(mesh.vertices);
			g.fillIndices = std::move(mesh.indices);
			g.aabb = boundsOf(g.ring);
			g.matColor = materialColor(f.material, style.foundation.fallbackColor);
			g.built = (f.state == ec::FoundationState::Built);
			g.entity = f.entity;
			foundations_.push_back(std::move(g));
		}
		for (const auto& removal : world.removals()) {
			RemovalGeom part;
			part.ring = dequantizeRing(removal.piece);
			if (!tessellator.Tessellate(cedar::VectorPath{part.ring, true}, mesh) || mesh.indices.size() < 3) {
				LOG_WARNING(Game, "Removal #%llu failed to tessellate, not rendered", static_cast<unsigned long long>(removal.id));
				continue;
			}
			part.fillVertices = std::move(mesh.vertices);
			part.fillIndices = std::move(mesh.indices);
			part.aabb = boundsOf(part.ring);
			removals_.push_back(std::move(part));
		}

		// --- Walls: each graph's flat region, one geometry per unbuilt wall ---------
		// A graph the offsetter rejects is drawn as bare centerlines (reject-don't-repair), alone: every other graph
		// keeps its bands. A built wall is drawn by the wall views; its openings with it.
		std::unordered_set<ec::SegmentId>	 drawnWithHeight;
		std::set<std::vector<std::int64_t>> rejectedGraphs;
		for (const ec::WallGraphShape& shape : ec::wallGraphShapes(world, 0.0)) {
			// A graph whose wall view could not be built is drawn as a rejected one; the wall views log why.
			const bool unviewable = std::binary_search(undrawable.begin(), undrawable.end(), shape.segments.front());
			if (!shape.accepted() || unviewable) {
				std::vector<std::int64_t> signature;
				signature.reserve(shape.segments.size() * 6);
				for (std::size_t member = 0; member < shape.segments.size(); ++member) {
					const geometry::WallSegment& segment = shape.geometrySegments[member];
					signature.insert(signature.end(),
									 {static_cast<std::int64_t>(shape.segments[member]), segment.a.x, segment.a.y, segment.b.x, segment.b.y,
									  segment.halfThicknessMm});
				}
				if (!unviewable && !loggedRejectedGraphs_.contains(signature)) {
					LOG_WARNING(
						Game,
						"Wall graph of %zu segment(s) rejected by the band offsetter (status %d), drawn as centerlines",
						shape.segments.size(),
						static_cast<int>(shape.bands.status)
					);
				}
				rejectedGraphs.insert(std::move(signature));
				for (const geometry::WallSegment& segment : shape.geometrySegments) {
					fallbackCenterlines_.push_back({toWorld(segment.a), toWorld(segment.b)});
				}
				continue;
			}

			// Built walls are one region and the rest the other; a junction goes to a built wall meeting there, so a
			// cap reaches its corner and a flat wall beside it draws its own pieces under it.
			std::vector<std::vector<geometry::WallGap>> gaps(shape.segments.size());
			std::vector<std::size_t>					regionOf(shape.segments.size(), 0);
			std::vector<std::uint32_t>					rank(shape.segments.size(), 0);
			bool										anyFlat = false;
			for (std::size_t member = 0; member < shape.segments.size(); ++member) {
				if (shape.built[member] != 0U) {
					regionOf[member] = 1;
					rank[member] = 1;
					drawnWithHeight.insert(shape.segments[member]);
				} else if (const ec::WallSegment* segment = world.getSegment(shape.segments[member])) {
					gaps[member] = ec::openingGaps(world, *segment, {}).gaps;
					anyFlat = true;
				}
			}
			if (!anyFlat) {
				continue;
			}
			const geometry::WallRegionOutlines outlines = geometry::wallRegionOutlines(
				shape.geometrySegments, gaps, shape.bands, regionOf, geometry::junctionOwnersByRank(shape.bands, rank)
			);

			std::vector<std::vector<geometry::Ring>> rings(shape.segments.size());
			for (std::size_t member = 0; member < shape.segments.size(); ++member) {
				if (shape.built[member] == 0U) {
					rings[member] = outlines.pieces[member];
				}
			}
			for (std::size_t junction = 0; junction < shape.bands.junctions.size(); ++junction) {
				const std::size_t owner = outlines.junctionOwner[junction];
				if (owner < shape.segments.size() && shape.built[owner] == 0U) {
					rings[owner].push_back(shape.bands.junctions[junction]);
				}
			}
			std::vector<std::vector<std::array<cedar::Vec2, 2>>> outlineOf(shape.segments.size());
			for (const std::vector<geometry::RegionEdge>& loop : outlines.regions[0]) {
				for (const geometry::RegionEdge& edge : loop) {
					outlineOf[edge.index].push_back({toWorld(edge.from), toWorld(edge.to)});
				}
			}

			for (std::size_t member = 0; member < shape.segments.size(); ++member) {
				if (shape.built[member] != 0U || (rings[member].empty() && outlineOf[member].empty())) {
					continue;
				}
				const ec::WallSegment* segment = world.getSegment(shape.segments[member]);
				FlatWallGeom		   wall;
				wall.matColor = materialColor(segment != nullptr ? segment->material : std::string(), style.wall.fallbackColor);
				wall.entity = segment != nullptr ? segment->entity : ecs::kInvalidEntity;
				// Its rings tile without overlap, so each is tessellated alone and appended.
				for (const geometry::Ring& ring : rings[member]) {
					if (!tessellator.Tessellate(cedar::VectorPath{dequantizeRing(ring), true}, mesh) || mesh.indices.size() < 3) {
						continue;
					}
					const auto base = static_cast<std::uint16_t>(wall.fillVertices.size());
					wall.fillVertices.insert(wall.fillVertices.end(), mesh.vertices.begin(), mesh.vertices.end());
					for (const std::uint16_t index : mesh.indices) {
						wall.fillIndices.push_back(static_cast<std::uint16_t>(base + index));
					}
				}
				wall.outline = std::move(outlineOf[member]);
				std::vector<cedar::Vec2> points = wall.fillVertices;
				for (const auto& edge : wall.outline) {
					points.insert(points.end(), edge.begin(), edge.end());
				}
				wall.aabb = boundsOf(points);
				flatWalls_.push_back(std::move(wall));
			}
		}
		loggedRejectedGraphs_ = std::move(rejectedGraphs);

		// --- Openings on flat walls and on rejected graphs' walls ------------------
		for (const auto& op : world.openings()) {
			if (drawnWithHeight.contains(op.segment)) {
				continue;
			}
			const geometry::Ring footprint = ec::openingFootprint(world, op);
			if (footprint.size() < 4) {
				continue;
			}
			const auto* type = ConstructionRegistry::Get().getOpeningType(op.type);
			if (type == nullptr) {
				continue;
			}
			OpeningGeom g;
			g.footprint = dequantizeRing(footprint);
			g.aabb = boundsOf(g.footprint);
			g.matColor = materialColor(type->material, style.opening.doorFallbackColor);
			g.window = !type->pathable; // windows are not pathable; doors are
			g.built = (op.state == ec::FoundationState::Built);
			g.entity = op.entity;
			openings_.push_back(std::move(g));
		}
	}

} // namespace world_sim
