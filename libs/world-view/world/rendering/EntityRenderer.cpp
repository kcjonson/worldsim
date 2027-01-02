#include "EntityRenderer.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>

#include <limits>
#include <utility>

namespace worldview {

	EntityRenderer::EntityRenderer(world::globe::GroundKeeper& ground, assets::PlacementExecutor& executor, assets::TemplateLookup templates)
		: ground(ground),
		  executor(executor),
		  bakes(ground, executor, templates),
		  baked(std::move(templates)),
		  groundcover(executor) {}

	EntityRenderer::~EntityRenderer() = default;

	void EntityRenderer::followView(std::span<const world::ChunkCoordinate> inView) {
		ViewDrawingChanges changes = bakes.update(inView);
		for (const world::ChunkCoordinate& coord : changes.dropped) {
			baked.forgetChunk(coord);
			groundcover.forgetChunk(coord);
			uprightGather.forgetChunk(coord);
		}
		for (ViewBake& bake : changes.baked) {
			baked.queueBakedChunk(std::move(bake));
		}
	}

	bool EntityRenderer::bakeView(std::span<const world::ChunkCoordinate> inView) {
		followView(inView);
		baked.processPendingUploads(std::numeric_limits<size_t>::max());
		return bakes.viewBaked(inView) && baked.uploadsDone();
	}

	void EntityRenderer::render(
		std::span<const world::ChunkCoordinate> shown,
		const std::vector<assets::EntitySprite>& dynamicEntities,
		world::ChunkCoordinate					 dynamicOrigin,
		const assets::DrawBound&				 drawBound,
		const assets::RenderFrame&				 frame
	) {
		followView(shown);
		// One whose ground was made again keeps its old index until it is placed again.
		placedInView.clear();
		for (const world::ChunkCoordinate& coord : shown) {
			if (ground.isPlaced(coord, world::globe::GroundScope::View)) {
				placedInView.push_back(coord);
			}
		}
		// The per-frame inputs, frozen into one context shared by every render path.
		const assets::RenderContext ctx{
			.executor = executor,
			.viewChunks = placedInView,
			.dynamicEntities = &dynamicEntities,
			.frame = frame,
			.drawBound = drawBound,
			.dynamicOrigin = frame.origin(dynamicOrigin),
		};

		// Canonical per-frame metrics: reset once, then each sub-renderer adds to it.
		RenderStats stats;

		// Integrate baked meshes: budgeted upload of worker-baked chunks (capped bytes per frame), then a re-bake of the
		// sub-regions in view a baked static was removed from or marked in.
		baked.processPendingUploads();
		for (const world::ChunkCoordinate& coord : placedInView) {
			++stats.chunksWalked;
			baked.rebakeEditedSubChunks(executor, coord);
		}

		// Background: baked SHORT flora only (tall occluders are gathered live
		// below). Single glDrawElements per chunk sub-region, no instancing overhead.
		baked.renderBakedChunks(ctx, stats);

		// Groundcover (grass) via GPU instancing. Skipped by the baked path and
		// drawn here as instanced variant tufts, with a zoom LOD that fades to the
		// grass tile texture when zoomed out.
		groundcover.render(ctx, stats);
		crops.draw(ctx, stats);

		// Y-sorted upright stream: visible tall static occluders merged with the
		// built walls' depth strips and the dynamic ECS entities, stable-sorted
		// ascending by ground-contact anchorY, then emitted in that order so
		// submission order == depth order (larger anchorY drawn later / in front).
		// The floors, the walls, and the uprights spend one upload budget.
		const std::span<const assets::WallStretch> wallStrips = walls.beginFrame({
			.frame = frame,
			.uploads = uploads,
		});
		if (!floorsUploadFirst) {
			floors.uploadBuilt(uploads);
		}
		uprightGather.gather(ctx, wallStrips, m_sortedUprights);
		stats.chunksWalked += uprightGather.chunksWalked();
		instancedDynamic.emitSorted(m_sortedUprights, uprightGather.stripUprightCount(), ctx, stats, uploads, walls);
		walls.endFrame();
		uploads = UploadBudget{};
		floorsUploadFirst = !floorsUploadFirst;

		m_lastEntityCount = stats.entities;
		m_lastDrawCallCount = stats.drawCalls;
		m_lastTriangleCount = stats.triangles;
		m_lastUprightDrawCallCount = stats.uprightDrawCalls;
		m_lastUprightTriangleCount = stats.uprightTriangles;
		m_lastUprightOverlapSplits = stats.uprightOverlapSplits;
		m_lastItemDrawCallCount = stats.itemDrawCalls;
		lastWalked = stats.chunksWalked;
	}

	void EntityRenderer::syncWalls(const construction::ConstructionWorld& world, ecs::World& entities, WallLook look, const assets::RenderFrame& frame) {
		const assets::GameViewConfig& viewConfig = assets::GameViewConfig::Get();
		walls.sync({
			.world = world,
			.entities = &entities,
			.config = viewConfig.config(),
			.viewRevision = viewConfig.revision(),
			.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
			.look = look,
			.frame = &frame,
		});
	}

	void EntityRenderer::syncFloors(const construction::ConstructionWorld& world, const assets::RenderFrame& frame) {
		const assets::GameViewConfig& viewConfig = assets::GameViewConfig::Get();
		floors.sync({
			.world = world,
			.config = viewConfig.config(),
			.viewRevision = viewConfig.revision(),
			.patternRevision = assets::ConstructionRegistry::Get().floorPatternRevision(),
			.frame = &frame,
		});
	}

	void EntityRenderer::drawFloors(const assets::RenderFrame& frame) {
		floors.draw({
			.frame = frame,
			.uploads = uploads,
			.uploadsFirst = floorsUploadFirst,
		});
	}

	void EntityRenderer::drawTilledGround(const SownGround& sown, const assets::RenderFrame& frame) {
		crops.follow(sown, frame);
		tilledGround.draw(sown.worked, frame, crops.overSoil(frame.scale()));
	}

	EntityRenderer::ChunkBytes EntityRenderer::chunkBytes(world::ChunkCoordinate chunk) const {
		const BakedChunkRenderer::ChunkBytes bakedBytes = baked.chunkBytes(chunk);
		return {
			.bakedGpu = bakedBytes.gpu,
			.bakedPending = bakedBytes.pendingCpu,
			.groundcover = groundcover.chunkBytes(chunk),
			.depthStatics = uprightGather.chunkBytes(chunk)
		};
	}

} // namespace worldview
