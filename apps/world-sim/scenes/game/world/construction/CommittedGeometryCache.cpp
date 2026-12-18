#include "CommittedGeometryCache.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <boolean/RingBoolean.h>
#include <construction/OpeningGeometry.h>
#include <construction/StructureFrame.h>
#include <construction/WallShape.h>
#include <offset/WallOffset.h>
#include <world/rendering/FloorView.h>
#include <cedar/utils/Log.h>
#include <cedar/vector/Tessellator.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <set>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		using assets::ConstructionRegistry;
		using assets::StyleColor;
		namespace ec = construction;

		cedar::Color toColor(StyleColor c) {
			return {c.r, c.g, c.b, c.a};
		}

		cedar::Color toColor(const assets::PatternColor& c) {
			return {static_cast<float>(c.r) / 255.0F, static_cast<float>(c.g) / 255.0F, static_cast<float>(c.b) / 255.0F, 1.0F};
		}

		// A material's wall colour, the front of its wall palette, with a config fallback.
		cedar::Color wallColor(const std::string& name, StyleColor fallback) {
			const auto* material = ConstructionRegistry::Get().getMaterial(name);
			if (material != nullptr && !material->wallPattern.palette.empty()) {
				return toColor(material->wallPattern.palette.front());
			}
			return toColor(fallback);
		}

		// A foundation's floor colour, the one colour of its material's floor palette. A foundation is committed
		// only in a material the registry holds (foundationMaterialRefusal), and every material has that colour.
		cedar::Color floorColor(const std::string& name) {
			const auto* material = ConstructionRegistry::Get().getMaterial(name);
			assert(material != nullptr && !material->floorPattern.palette.empty());
			return toColor(material->floorPattern.palette.front());
		}

		// Millimetres of a frame `offset` from the play frame, as the play frame's metres the committed pass draws in.
		cedar::Vec2 toWorld(geometry::Vec2i64 mm, const geometry::Vec2i64& offset) {
			const auto w = geometry::dequantize(mm + offset);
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

		std::vector<cedar::Vec2> dequantizeRing(const geometry::Ring& ring, const geometry::Vec2i64& offset) {
			std::vector<cedar::Vec2> out;
			out.reserve(ring.size());
			for (const auto& v : ring) {
				out.push_back(toWorld(v, offset));
			}
			return out;
		}

	} // namespace

	void CommittedGeometryCache::refresh(
		const construction::ConstructionWorld& world, std::span<const construction::SegmentId> undrawable, const FoundationStepInputs& step
	) {
		// Walls and openings take their colours under the rendering revision, unbuilt foundations theirs under the
		// floor patterns'.
		const std::uint64_t renderingRevision =
			foundation::hashCombine(ConstructionRegistry::Get().renderingRevision(), ConstructionRegistry::Get().floorPatternRevision());
		const bool			geometryStands = world.version() == builtVersion_ && renderingRevision == builtRenderingRevision_ &&
											 std::equal(undrawable.begin(), undrawable.end(), builtUndrawable_.begin(), builtUndrawable_.end());
		if (!geometryStands) {
			builtUndrawable_.assign(undrawable.begin(), undrawable.end());
			rebuild(world, undrawable);
			builtVersion_ = world.version();
			builtRenderingRevision_ = renderingRevision;
		}
		if (!geometryStands || !stepLinesBuilt_ || !(step == builtStep_)) {
			rebuildStepLines(world, step);
			builtStep_ = step;
			stepLinesBuilt_ = true;
		}
	}

	void CommittedGeometryCache::rebuildStepLines(const construction::ConstructionWorld& world, const FoundationStepInputs& step) {
		++stepLineBuilds_;
		for (FoundationGeom& geom : foundations_) {
			geom.stepLines.clear();
		}
		const assets::ViewConfig& config = assets::GameViewConfig::Get().config();
		if (foundations_.empty() || step.detailLevel >= config.walls.detailLevels.size()) {
			return;
		}
		const std::int64_t liftMm = worldview::floorFaceLiftMm(
			worldview::floorLiftMicrometers(step.foundationHeightMeters, config), config, config.walls.detailLevels[step.detailLevel]
		);
		if (liftMm <= 0) {
			return;
		}
		// An edge a built floor covers has no face, as it would have none once built. Only a built floor whose box
		// comes within the lift of a blueprint's can cover any of its faces.
		struct BuiltFloor {
			const geometry::Ring* ring = nullptr;
			geometry::Vec2i64	  least;
			geometry::Vec2i64	  most;
		};
		const auto boxOf = [](const geometry::Ring& ring) {
			std::pair<geometry::Vec2i64, geometry::Vec2i64> box{ring.front(), ring.front()};
			for (const geometry::Vec2i64& point : ring) {
				box.first = {std::min(box.first.x, point.x), std::min(box.first.y, point.y)};
				box.second = {std::max(box.second.x, point.x), std::max(box.second.y, point.y)};
			}
			return box;
		};
		const std::int64_t reach = liftMm + ec::kFoundationTouchToleranceMm;
		for (FoundationGeom& geom : foundations_) {
			// Read in the blueprint's structure's frame, among the built floors of that structure.
			const ec::Foundation*	  record = world.get(geom.id);
			const ec::StructureGroup* structure = world.structureOfFoundation(geom.id);
			if (record == nullptr || record->ring.empty() || structure == nullptr) {
				continue;
			}
			const world::Frame&					frame = structure->frame;
			const geometry::Vec2i64				offset = ec::playFrameOffsetMillimeters(frame);
			const std::optional<geometry::Ring> outline = ec::inFrame(frame, record->ring);
			if (!outline) {
				continue;
			}
			std::vector<geometry::Ring> builtOutlines;
			for (const ec::FoundationId member : structure->foundations) {
				const ec::Foundation* built = world.get(member);
				if (built != nullptr && built->state == ec::FoundationState::Built && !built->ring.empty()) {
					if (std::optional<geometry::Ring> builtOutline = ec::inFrame(frame, built->ring)) {
						builtOutlines.push_back(std::move(*builtOutline));
					}
				}
			}
			std::vector<BuiltFloor> builtFloors;
			for (const geometry::Ring& builtOutline : builtOutlines) {
				const auto [least, most] = boxOf(builtOutline);
				builtFloors.push_back({.ring = &builtOutline, .least = least, .most = most});
			}
			const geometry::Ring& ring = *outline;
			const auto [least, most] = boxOf(ring);
			std::vector<geometry::Ring> builtRings;
			for (const BuiltFloor& built : builtFloors) {
				if (built.most.x >= least.x - reach && built.least.x <= most.x + reach && built.most.y >= least.y - reach &&
					built.least.y <= most.y + reach) {
					builtRings.push_back(*built.ring);
				}
			}
			const auto			  onRing = [&ring](const geometry::Vec2i64& point) {
				   return geometry::vertexTouchesRing(point, ring, ec::kFoundationTouchToleranceMm);
			};
			std::vector<std::array<geometry::Vec2i64, 2>> lines;
			for (const worldview::FloorFace& face : worldview::floorFaces({{.outer = ring, .holes = {}}}, liftMm, builtRings)) {
				for (const geometry::RegionPolygon& piece : face.pieces) {
					std::vector<const geometry::Ring*> loops{&piece.outer};
					for (const geometry::Ring& hole : piece.holes) {
						loops.push_back(&hole);
					}
					for (const geometry::Ring* loop : loops) {
						for (std::size_t index = 0; index < loop->size(); ++index) {
							const geometry::Vec2i64& from = (*loop)[index];
							const geometry::Vec2i64& to = (*loop)[(index + 1) % loop->size()];
							const geometry::Vec2i64	 middle{from.x + (to.x - from.x) / 2, from.y + (to.y - from.y) / 2};
							// The outline already draws the part on the ring. Two faces that meet below a corner share
							// the line down from it, drawn once.
							const bool onOutline = onRing(from) && onRing(to) && onRing(middle);
							const bool drawn = std::any_of(lines.begin(), lines.end(), [&](const std::array<geometry::Vec2i64, 2>& line) {
								return (line[0] == from && line[1] == to) || (line[0] == to && line[1] == from);
							});
							if (!onOutline && !drawn) {
								lines.push_back({from, to});
							}
						}
					}
				}
			}
			geom.stepLines.reserve(lines.size());
			for (const std::array<geometry::Vec2i64, 2>& line : lines) {
				geom.stepLines.push_back({toWorld(line[0], offset), toWorld(line[1], offset)});
			}
		}
	}

	void CommittedGeometryCache::rebuild(const construction::ConstructionWorld& world, std::span<const construction::SegmentId> undrawable) {
		foundations_.clear();
		removals_.clear();
		openings_.clear();
		fallbackCenterlines_.clear();

		const auto& style = ConstructionRegistry::Get().rendering();

		// --- Unbuilt foundations: dequantized ring + tessellated fill, over the floor only ----------------
		cedar::Tessellator	  tessellator;
		cedar::TessellatedMesh mesh;
		for (const auto& f : world.foundations()) {
			if (f.ring.size() < 3 || f.state == ec::FoundationState::Built) {
				continue; // a built one is the floor views'
			}
			const world::Frame					frame = ec::ringFrame(f.ring);
			const geometry::Vec2i64				offset = ec::playFrameOffsetMillimeters(frame);
			const std::optional<geometry::Ring> outline = ec::inFrame(frame, f.ring);
			if (!outline) {
				continue;
			}
			FoundationGeom g;
			g.id = f.id;
			g.ring = dequantizeRing(*outline, offset);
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
			g.matColor = floorColor(f.material);
			g.entity = f.entity;
			foundations_.push_back(std::move(g));
		}
		for (const auto& removal : world.removals()) {
			if (removal.piece.empty()) {
				continue;
			}
			const world::Frame					frame = ec::ringFrame(removal.piece);
			const geometry::Vec2i64				offset = ec::playFrameOffsetMillimeters(frame);
			const std::optional<geometry::Ring> piece = ec::inFrame(frame, removal.piece);
			if (!piece) {
				continue;
			}
			RemovalGeom part;
			part.ring = dequantizeRing(*piece, offset);
			if (!tessellator.Tessellate(cedar::VectorPath{part.ring, true}, mesh) || mesh.indices.size() < 3) {
				LOG_WARNING(Game, "Removal #%llu failed to tessellate, not rendered", static_cast<unsigned long long>(removal.id));
				continue;
			}
			part.fillVertices = std::move(mesh.vertices);
			part.fillIndices = std::move(mesh.indices);
			part.aabb = boundsOf(part.ring);
			removals_.push_back(std::move(part));
		}

		// --- Walls: the centerlines of the graphs that have no wall view -----------
		// A graph the offsetter rejects is drawn as bare centerlines (reject-don't-repair), alone, its blueprint walls
		// and its built ones alike. Every other graph is the wall views', its blueprint walls as wireframes.
		std::unordered_set<ec::SegmentId>	 withoutView;
		std::set<std::vector<std::int64_t>> rejectedGraphs;
		for (const ec::StructureGroup& structure : world.structures()) {
			const geometry::Vec2i64 offset = ec::playFrameOffsetMillimeters(structure.frame);
			for (const ec::WallGraph& shape : ec::wallGraphs(world, structure)) {
				// A graph whose wall view could not be built is drawn as a rejected one; the wall views log why.
				const bool unviewable = std::binary_search(undrawable.begin(), undrawable.end(), shape.segments.front());
				if (shape.accepted() && !unviewable) {
					continue;
				}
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
					fallbackCenterlines_.push_back({toWorld(segment.a, offset), toWorld(segment.b, offset)});
				}
				withoutView.insert(shape.segments.begin(), shape.segments.end());
			}
		}
		loggedRejectedGraphs_ = std::move(rejectedGraphs);

		// --- Openings on those graphs' walls ----------------------------------------
		for (const auto& op : world.openings()) {
			if (!withoutView.contains(op.segment)) {
				continue;
			}
			const ec::StructureGroup* structure = world.structureOfWall(op.segment);
			if (structure == nullptr) {
				continue;
			}
			const geometry::Vec2i64 offset = ec::playFrameOffsetMillimeters(structure->frame);
			const geometry::Ring	footprint = ec::openingFootprint(world, structure->frame, op);
			if (footprint.size() < 4) {
				continue;
			}
			const auto* type = ConstructionRegistry::Get().getOpeningType(op.type);
			if (type == nullptr) {
				continue;
			}
			OpeningGeom g;
			g.footprint = dequantizeRing(footprint, offset);
			g.aabb = boundsOf(g.footprint);
			g.matColor = wallColor(type->material, style.opening.doorFallbackColor);
			g.window = !type->pathable; // windows are not pathable; doors are
			g.built = (op.state == ec::FoundationState::Built);
			openings_.push_back(std::move(g));
		}
	}

} // namespace world_sim
