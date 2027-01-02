#pragma once

// EntityRenderer - Renders placed entities on top of the ground.
// Uses view frustum culling for efficiency, and draws only the chunks it is given, those in view whose ground is drawn:
// what drawing a chunk holds is built when it enters the view and dropped when no view holds the chunk (ViewBakes).
//
// This class is a thin orchestrator: it owns shared state (the view's bakes
// and the per-frame metrics) and delegates each render path to a
// dedicated sub-renderer.

#include "assets/placement/BakedEntityMesh.h"
#include "assets/placement/DrawBound.h"
#include "assets/placement/PlacementExecutor.h"
#include "assets/placement/RenderContext.h"
#include "assets/placement/WorldDepthSort.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/rendering/BakedChunkRenderer.h"
#include "world/rendering/CropRenderer.h"
#include "world/rendering/FloorViews.h"
#include "world/rendering/GroundcoverRenderer.h"
#include "world/rendering/InstancedEntityRenderer.h"
#include "world/rendering/RenderStats.h"
#include "world/rendering/ViewBakes.h"
#include "world/rendering/SelectionOutline.h"
#include "world/rendering/TilledGroundRenderer.h"
#include "world/rendering/WallViews.h"

#include <cstdint>
#include <span>
#include <vector>

namespace worldview {

/// Renders entities placed by the PlacementExecutor.
/// Groups entities by asset type and batches them for efficient rendering.
class EntityRenderer {
  public:
	/// Draws what `executor` places on `ground`, following its removals. `templates` is what a bake job draws a static with.
	EntityRenderer(world::globe::GroundKeeper& ground, assets::PlacementExecutor& executor, assets::TemplateLookup templates = registryTemplates());

	/// Destructor - releases GPU resources
	~EntityRenderer();

	// Non-copyable, non-movable (owns GPU resources that require explicit release)
	EntityRenderer(const EntityRenderer&) = delete;
	EntityRenderer& operator=(const EntityRenderer&) = delete;
	EntityRenderer(EntityRenderer&&) = delete;
	EntityRenderer& operator=(EntityRenderer&&) = delete;

	/// Follow the view (ViewBakes), then render the entities placed in `shown`, plus additional
	/// dynamic entities
	/// @param shown The chunks in view whose ground is drawn, the nearest to its middle first: no entity stands over
	/// ground not drawn
	/// @param dynamicEntities Additional entities to render (e.g., from ECS)
	/// @param dynamicOrigin The chunk the dynamic entities' positions are measured from
	/// @param drawBound What the frame can show, in the render frame; every path culls to it as to the view
	/// @param frame The render frame (world-coordinates.md section 7)
	void render(std::span<const world::ChunkCoordinate> shown,
				const std::vector<assets::EntitySprite>& dynamicEntities,
				world::ChunkCoordinate dynamicOrigin,
				const assets::DrawBound& drawBound,
				const assets::RenderFrame& frame);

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
	/// The chunks last frame's walks visited (RenderStats::chunksWalked)
	[[nodiscard]] uint32_t lastChunksWalked() const { return lastWalked; }
	/// The detail levels last frame's upright stream drew, and the level requests still pending
	[[nodiscard]] const InstancedEntityRenderer::LevelStats& lastUprightLevels() const { return instancedDynamic.levelStats(); }

	/// What drawing a placed chunk's entities holds for it, in bytes: its baked mesh on the GPU, and on the CPU while it
	/// waits for its upload; its groundcover instance lists; and the depth gather's sorted statics.
	struct ChunkBytes {
		size_t bakedGpu = 0;
		size_t bakedPending = 0;
		size_t groundcover = 0;
		size_t depthStatics = 0;
	};
	[[nodiscard]] ChunkBytes chunkBytes(world::ChunkCoordinate chunk) const;

	/// The renderer of the upright stream, whose item view cache the placement ghost draws from.
	[[nodiscard]] InstancedEntityRenderer& itemViews() { return instancedDynamic; }

	/// For a loading scene, once a frame: follow the view and upload every bake that has arrived, unbudgeted. True once
	/// every placed chunk in view is baked and uploaded.
	[[nodiscard]] bool bakeView(std::span<const world::ChunkCoordinate> inView);

	/// The view's bakes, for the tests and the dev views.
	[[nodiscard]] const ViewBakes& viewBakes() const { return bakes; }

	/// Follows the world, the work done on its walls and the doors the player is shown open (both read from `entities`),
	/// the look, and the running configs with the wall views, before the committed pass, which draws flat every graph
	/// whose view could not be built (wallsDrawnFlat).
	void syncWalls(const construction::ConstructionWorld& world, ecs::World& entities, WallLook look, const assets::RenderFrame& frame);

	/// Every segment of a graph whose wall view could not be built, ascending, as of the last syncWalls.
	[[nodiscard]] const std::vector<construction::SegmentId>& wallsDrawnFlat() const { return walls.undrawableSegments(); }

	/// Follows the world and the running configs with the floor views (walls-with-height 17.10), beside syncWalls.
	void syncFloors(const construction::ConstructionWorld& world, const assets::RenderFrame& frame);

	/// Built floors, drawn at once and before the committed pass, so everything that pass draws, the walls, and
	/// every upright lie over them: each visible group at the detail level the camera's density picks, or the nearest
	/// one resident. Nothing may be queued with the primitives when it runs, or that would land over the floors at
	/// the next flush.
	void drawFloors(const assets::RenderFrame& frame);

	/// The ground colonists have worked, drawn at once over the terrain and under everything else: before drawFloors, and
	/// like it with nothing queued. What stands on it is taken from here too, and drawn by render().
	void drawTilledGround(const SownGround& sown, const assets::RenderFrame& frame);

	/// What the floor views hold and last drew, for `what=floors`.
	[[nodiscard]] FloorViewsReport floorReport() const { return floors.report(); }

	/// What the wall views hold and last drew, for `what=walls`.
	[[nodiscard]] WallViewsReport wallReport() const { return walls.report(); }

	/// Set (or clear) the selected entity's outline for the next render, injected
	/// into the depth-sorted entity stream so nearer entities occlude it.
	void setSelectionOutline(SelectionOutline o) { instancedDynamic.setSelectionOutline(std::move(o)); }

  private:
	/// Takes the view's changes since the last call: drops what the chunks that left hold, and queues the bakes that
	/// arrived for upload.
	void followView(std::span<const world::ChunkCoordinate> inView);

	uint32_t m_lastEntityCount = 0;
	uint32_t m_lastDrawCallCount = 0;
	uint32_t m_lastTriangleCount = 0;
	uint32_t m_lastUprightDrawCallCount = 0;
	uint32_t m_lastUprightTriangleCount = 0;
	uint32_t m_lastUprightOverlapSplits = 0;
	uint32_t m_lastItemDrawCallCount = 0;
	uint32_t lastWalked = 0;
	/// The frame's chunks to draw, kept to reuse its storage.
	std::vector<world::ChunkCoordinate> placedInView;

	world::globe::GroundKeeper&		 ground;
	const assets::PlacementExecutor& executor;
	ViewBakes						 bakes;

	// --- Path sub-renderers (owned by value) ---
	BakedChunkRenderer		 baked;
	GroundcoverRenderer		 groundcover;
	CropRenderer			 crops;
	InstancedEntityRenderer	 instancedDynamic;
	WallViews				 walls;
	FloorViews				 floors;
	TilledGroundRenderer	 tilledGround;
	/// The frame's uploads of built detail levels, over the floors, the walls, and the uprights; a new one after each
	/// render().
	UploadBudget			 uploads;
	/// Floors draw before render(), and would spend the frame's upload budget first every frame: they spend it first
	/// one frame and after the walls the next, so neither waits on the other frame after frame.
	bool floorsUploadFirst = true;

	// Gathers + sorts the visible upright stream (tall statics + wall strips + dynamic ECS) each
	// frame; m_sortedUprights is reused to keep its capacity across frames.
	assets::WorldDepthGather		   uprightGather;
	std::vector<assets::DepthSortItem> m_sortedUprights;
};

}  // namespace worldview
