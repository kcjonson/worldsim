#include "EntityRenderer.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>

namespace worldview {

	EntityRenderer::EntityRenderer() = default;

	EntityRenderer::~EntityRenderer() = default;

	void EntityRenderer::render(
		const assets::PlacementExecutor&				  executor,
		const std::unordered_set<world::ChunkCoordinate>& processedChunks,
		const std::vector<assets::EntitySprite>&		  dynamicEntities,
		world::ChunkCoordinate							  dynamicOrigin,
		const assets::DrawBound&						  drawBound,
		const assets::RenderFrame&						  frame
	) {
		// Increment frame counter for LRU tracking, then freeze the per-frame
		// inputs into one context shared by every render path.
		frameCounter++;
		const assets::RenderContext ctx{
			.executor = executor,
			.processedChunks = processedChunks,
			.dynamicEntities = &dynamicEntities,
			.frame = frame,
			.frameCounter = frameCounter,
			.drawBound = drawBound,
			.dynamicOrigin = frame.origin(dynamicOrigin),
		};

		// Canonical per-frame metrics: reset once, then each sub-renderer adds to it.
		RenderStats stats;

		// Integrate baked meshes: budgeted upload of worker-baked chunks (capped
		// bytes per frame), then a synchronous re-bake only for processed chunks
		// whose baked mesh was LRU-evicted and later revisited (new chunks arrive
		// via the queue), and of the sub-regions a baked static was removed from.
		baked.processPendingUploads();
		for (const auto& coord : processedChunks) {
			if (baked.needsBake(coord)) {
				baked.buildBakedChunkMesh(executor, coord, frameCounter);
			} else {
				baked.rebakeEditedSubChunks(executor, coord);
			}
		}

		// Background: baked SHORT flora only (tall occluders are gathered live
		// below). Single glDrawElements per chunk sub-region, no instancing overhead.
		baked.renderBakedChunks(ctx, stats);

		// Groundcover (grass) via GPU instancing. Skipped by the baked path and
		// drawn here as instanced variant tufts, with a zoom LOD that fades to the
		// grass tile texture when zoomed out.
		groundcover.render(ctx, stats);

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
		instancedDynamic.emitSorted(m_sortedUprights, uprightGather.stripUprightCount(), ctx, stats, uploads, walls);
		walls.endFrame();
		uploads = UploadBudget{};
		floorsUploadFirst = !floorsUploadFirst;

		// LRU cache eviction.
		baked.evictLRU(processedChunks);
		groundcover.evictLRU(processedChunks);

		m_lastEntityCount = stats.entities;
		m_lastDrawCallCount = stats.drawCalls;
		m_lastTriangleCount = stats.triangles;
		m_lastUprightDrawCallCount = stats.uprightDrawCalls;
		m_lastUprightTriangleCount = stats.uprightTriangles;
		m_lastUprightOverlapSplits = stats.uprightOverlapSplits;
		m_lastItemDrawCallCount = stats.itemDrawCalls;
	}

	void EntityRenderer::syncWalls(const construction::ConstructionWorld& world, const ecs::World& entities, WallLook look) {
		const assets::GameViewConfig& viewConfig = assets::GameViewConfig::Get();
		walls.sync({
			.world = world,
			.entities = &entities,
			.config = viewConfig.config(),
			.viewRevision = viewConfig.revision(),
			.renderingRevision = assets::ConstructionRegistry::Get().renderingRevision(),
			.look = look,
		});
	}

	void EntityRenderer::syncFloors(const construction::ConstructionWorld& world) {
		const assets::GameViewConfig& viewConfig = assets::GameViewConfig::Get();
		floors.sync({
			.world = world,
			.config = viewConfig.config(),
			.viewRevision = viewConfig.revision(),
			.patternRevision = assets::ConstructionRegistry::Get().floorPatternRevision(),
		});
	}

	void EntityRenderer::drawFloors(const assets::RenderFrame& frame) {
		floors.draw({
			.frame = frame,
			.uploads = uploads,
			.uploadsFirst = floorsUploadFirst,
		});
	}

	// A worker bake arrives with each placement of a chunk, the first and every reload: the baked
	// mesh is replaced by it, and the groundcover built from the index before it is dropped.
	void EntityRenderer::uploadBakedChunk(const world::ChunkCoordinate& coord, assets::BakedChunkCPUData&& cpuData) {
		baked.uploadBakedChunk(coord, std::move(cpuData), frameCounter);
		groundcover.forgetChunk(coord);
	}

	EntityRenderer::ChunkBytes EntityRenderer::chunkBytes(world::ChunkCoordinate coord) const {
		const BakedChunkRenderer::ChunkBytes bakedBytes = baked.chunkBytes(coord);
		return {
			.bakedGpu = bakedBytes.gpu,
			.bakedPending = bakedBytes.pendingCpu,
			.groundcover = groundcover.chunkBytes(coord),
			.depthStatics = uprightGather.chunkBytes(coord)
		};
	}

	void EntityRenderer::queueBakedChunk(const world::ChunkCoordinate& coord, assets::BakedChunkCPUData&& cpuData) {
		baked.queueBakedChunk(coord, std::move(cpuData), frameCounter);
		groundcover.forgetChunk(coord);
	}

} // namespace worldview
