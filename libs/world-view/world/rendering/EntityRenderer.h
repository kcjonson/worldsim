#pragma once

// EntityRenderer - Renders placed entities on top of chunk tiles.
// Uses view frustum culling for efficiency.
//
// This class is a thin orchestrator: it owns shared state (pixelsPerMeter, the
// frame counter, and the per-frame metrics) and delegates each render path to a
// dedicated sub-renderer.

#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/DrawBound.h"
#include "assets/placement/PlacementExecutor.h"
#include "assets/placement/RenderContext.h"
#include "assets/placement/WorldDepthSort.h"
#include "world/camera/WorldCamera.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/rendering/BakedChunkRenderer.h"
#include "world/rendering/FloorViews.h"
#include "world/rendering/GroundcoverRenderer.h"
#include "world/rendering/InstancedEntityRenderer.h"
#include "world/rendering/RenderStats.h"
#include "world/rendering/SelectionOutline.h"
#include "world/rendering/WallViews.h"

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace worldview {

/// Renders entities placed by the PlacementExecutor.
/// Groups entities by asset type and batches them for efficient rendering.
class EntityRenderer {
  public:
	/// Create an entity renderer
	/// @param pixelsPerMeter Scale factor for world-to-screen conversion
	explicit EntityRenderer(float pixelsPerMeter = 16.0F);

	/// Destructor - releases GPU resources
	~EntityRenderer();

	// Non-copyable, non-movable (owns GPU resources that require explicit release)
	EntityRenderer(const EntityRenderer&) = delete;
	EntityRenderer& operator=(const EntityRenderer&) = delete;
	EntityRenderer(EntityRenderer&&) = delete;
	EntityRenderer& operator=(EntityRenderer&&) = delete;

	/// Render entities from processed chunks plus additional dynamic entities
	/// @param executor PlacementExecutor containing entity data
	/// @param processedChunks Set of chunk coordinates that have been processed
	/// @param dynamicEntities Additional entities to render (e.g., from ECS)
	/// @param drawBound What the frame can show; every path culls to it as to the view
	/// @param camera Camera for coordinate transforms
	/// @param viewportWidth Viewport width in pixels
	/// @param viewportHeight Viewport height in pixels
	void render(const assets::PlacementExecutor& executor,
				const std::unordered_set<world::ChunkCoordinate>& processedChunks,
				const std::vector<assets::PlacedEntity>& dynamicEntities,
				const assets::DrawBound& drawBound,
				const world::WorldCamera& camera,
				int viewportWidth,
				int viewportHeight);

	/// Set pixels per meter (zoom level)
	void setPixelsPerMeter(float pixelsPerMeter) { m_pixelsPerMeter = pixelsPerMeter; }
	[[nodiscard]] float pixelsPerMeter() const { return m_pixelsPerMeter; }

	/// Get number of entities rendered in last frame (for profiling)
	[[nodiscard]] uint32_t lastEntityCount() const { return m_lastEntityCount; }

	/// Draw call / triangle counts from last frame (raw GL draws bypass the
	/// BatchRenderer stats, so the metrics system reads them from here)
	[[nodiscard]] uint32_t lastDrawCallCount() const { return m_lastDrawCallCount; }
	[[nodiscard]] uint32_t lastTriangleCount() const { return m_lastTriangleCount; }

	/// The depth-sorted upright stream's share of last frame's draws (RenderStats::upright*)
	[[nodiscard]] uint32_t lastUprightDrawCallCount() const { return m_lastUprightDrawCallCount; }
	[[nodiscard]] uint32_t lastUprightTriangleCount() const { return m_lastUprightTriangleCount; }
	[[nodiscard]] uint32_t lastUprightOverlapSplits() const { return m_lastUprightOverlapSplits; }
	[[nodiscard]] uint32_t lastItemDrawCallCount() const { return m_lastItemDrawCallCount; }
	/// The detail levels last frame's upright stream drew, and the level requests still pending
	[[nodiscard]] const InstancedEntityRenderer::LevelStats& lastUprightLevels() const { return instancedDynamic.levelStats(); }

	/// The renderer of the upright stream, whose item view cache the placement ghost draws from.
	[[nodiscard]] InstancedEntityRenderer& itemViews() { return instancedDynamic; }

	/// Upload a CPU-baked chunk mesh (from a worker thread bake) to the GPU.
	/// Call on the render thread; replaces any existing baked data for the chunk.
	void uploadBakedChunk(const world::ChunkCoordinate& coord, assets::BakedChunkCPUData&& cpuData);

	/// Queue a CPU-baked chunk mesh for budgeted upload (a few sub-chunks per
	/// frame, processed inside render). Avoids multi-ms frame spikes when
	/// several chunk bakes complete at once while scrolling.
	void queueBakedChunk(const world::ChunkCoordinate& coord, assets::BakedChunkCPUData&& cpuData);

	/// Follows the world, the look, and the running configs with the wall views, before the committed pass, which
	/// draws flat every graph whose view could not be built (wallsDrawnFlat).
	void syncWalls(const construction::ConstructionWorld& world, WallLook look);

	/// Every segment of a graph whose wall view could not be built, ascending, as of the last syncWalls.
	[[nodiscard]] const std::vector<construction::SegmentId>& wallsDrawnFlat() const { return walls.undrawableSegments(); }

	/// Built walls with height, drawn after the committed pass's flush (walls-with-height 14.4): each visible graph at
	/// the detail level the camera's density picks, or the nearest one resident. Before render() in a frame: the
	/// floors, the walls, and the uprights spend one upload budget, in that order.
	void drawWalls(const ::world::WorldCamera& camera, int viewportWidth, int viewportHeight);

	/// Follows the world and the running configs with the floor views (walls-with-height 17.10), beside syncWalls.
	void syncFloors(const construction::ConstructionWorld& world);

	/// Built floors, drawn at once and before the committed pass, so everything that pass draws, the walls, and
	/// every upright lie over them: each visible group at the detail level the camera's density picks, or the nearest
	/// one resident. Nothing may be queued with the primitives when it runs, or that would land over the floors at
	/// the next flush.
	void drawFloors(const ::world::WorldCamera& camera, int viewportWidth, int viewportHeight);

	/// What the floor views hold and last drew, for `what=floors`.
	[[nodiscard]] FloorViewsReport floorReport() const { return floors.report(); }

	/// What the wall views hold and last drew, for `what=walls`.
	[[nodiscard]] WallViewsReport wallReport() const { return walls.report(); }

	/// Set (or clear) the selected entity's outline for the next render, injected
	/// into the depth-sorted entity stream so nearer entities occlude it.
	void setSelectionOutline(SelectionOutline o) { instancedDynamic.setSelectionOutline(std::move(o)); }

  private:
	float m_pixelsPerMeter = 16.0F;
	uint32_t m_lastEntityCount = 0;
	uint32_t m_lastDrawCallCount = 0;
	uint32_t m_lastTriangleCount = 0;
	uint32_t m_lastUprightDrawCallCount = 0;
	uint32_t m_lastUprightTriangleCount = 0;
	uint32_t m_lastUprightOverlapSplits = 0;
	uint32_t m_lastItemDrawCallCount = 0;
	uint64_t frameCounter = 0;  // Incremented each render call (for LRU tracking)

	// --- Path sub-renderers (owned by value) ---
	BakedChunkRenderer		 baked;
	GroundcoverRenderer		 groundcover;
	InstancedEntityRenderer	 instancedDynamic;
	WallViews				 walls;
	FloorViews				 floors;
	/// The frame's uploads of built detail levels, over the floors, the walls, and the uprights; a new one after each
	/// render().
	UploadBudget			 uploads;
	/// Floors draw before walls, and would spend the frame's upload budget first every frame: they spend it first
	/// one frame and after the walls the next, so neither waits on the other frame after frame.
	bool floorsUploadFirst = true;

	// Gathers + sorts the visible upright stream (tall statics + dynamic ECS) each
	// frame; m_sortedUprights is reused to keep its capacity across frames.
	assets::WorldDepthGather		   uprightGather;
	std::vector<assets::DepthSortItem> m_sortedUprights;
};

}  // namespace worldview
