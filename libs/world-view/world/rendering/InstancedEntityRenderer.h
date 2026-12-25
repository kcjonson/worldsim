#pragma once

// InstancedEntityRenderer - dynamic ECS entities via GPU instancing.
// Dynamic entities (from ECS) change position each frame, so we rebuild their
// instance batches per frame and draw one batch per run of one template mesh. Shared
// mesh geometry (VBO/IBO) is uploaded once per template and detail level and reused.

#include "assets/DetailLevels.h"
#include "assets/placement/PlacementExecutor.h"
#include "assets/placement/RenderContext.h"
#include "assets/placement/WorldDepthSort.h"
#include <cedar/primitives/InstanceData.h>
#include <cedar/primitives/Primitives.h>
#include "world/rendering/ItemViewIndex.h"
#include "world/rendering/LevelBuilder.h"
#include "world/rendering/RenderBudgets.h"
#include "world/rendering/RenderStats.h"
#include "world/rendering/RunPlanner.h"
#include "world/rendering/SelectionOutline.h"
#include "world/rendering/StripRuns.h"
#include "world/rendering/WallViews.h"

#include <assets/ItemView.h>
#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <cedar/vector/Types.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace worldview {

/// Emits the Y-sorted upright stream (tall static occluders + dynamic ECS
/// entities) so that every pair of entities whose drawn areas can overlap is
/// submitted in depth order, except two that are both a few pixels across.
/// Non-animated entities are gathered into runs of one template mesh, each one
/// GPU-instanced draw, which a RunPlanner picks: entities that cannot touch reorder
/// freely, so variants interleaved by depth still share a draw. Animated colonists
/// (per-part deformed) and the selection outline draw on the CPU path at their
/// sorted position, after every run opened before them.
///
/// A template whose def declares <detailLevels> draws at the level the camera's density
/// picks (assets::detailLevelFor). The registry holds the reference level's mesh, uploaded the
/// first time its template is drawn; the others are built on request by a LevelBuilder
/// off this thread, uploaded here within the frame's UploadBudget (RenderBudgets.h), and until a level is
/// uploaded its template draws the nearest one that is. A level not drawn for kEvictAfterFrames is released.
/// A parts item's views (template, turn, level) choose their level the same way (rotatable-placed-items 6.8, 10).
class InstancedEntityRenderer {
  public:
	InstancedEntityRenderer();
	/// What the last frame drew at which detail level, for /api/state?what=uprights.
	struct LevelStats {
		struct Use {
			float	 pixelsPerMeter = 0.0F; // the level's density
			uint32_t instances = 0;
		};
		float			 screenPixelsPerMeter = 0.0F;
		std::vector<Use> uses;				// instances of leveled templates, by the level they drew
		std::vector<Use> viewUses;			// parts items of defs with levels, by the level their views drew
		uint32_t		 pendingRequests = 0; // levels wanted and not yet uploaded
		uint32_t		 residentLevels = 0;  // non-reference level meshes on the GPU
		size_t			 residentBytes = 0;   // and their vertex, index, and instance buffer bytes
		uint32_t		 figuresDrawn = 0;	  // skeleton figures in the stream
		uint32_t		 figureTriangles = 0; // and their meshes' triangles
		uint32_t		 figureUploads = 0;	  // figure meshes uploaded this frame
		size_t			 figureBytes = 0;	  // and the bytes of all those on the GPU
		uint32_t		 residentViews = 0;	  // parts item views on the GPU
		size_t			 residentViewBytes = 0; // and their vertex, index, and instance buffer bytes
	};

	/// Emit the pre-sorted upright stream in order (ascending anchorY). stripUprights is how many of the items are
	/// depth strips, parts items' and walls' (WorldDepthGather::stripUprightCount), which bounds the strips' planner
	/// mesh ids. Built levels waiting to upload spend from `uploads`, the frame's budget over every renderer. A wall's
	/// strip draws from `walls`, between WallViews::beginFrame and endFrame (walls-with-height 8.3).
	void emitSorted(
		const std::vector<assets::DepthSortItem>& items,
		uint32_t								   stripUprights,
		const assets::RenderContext&			   ctx,
		RenderStats&							   stats,
		UploadBudget&							   uploads,
		WallViews&								   walls
	);

	/// The mesh of the view the placement ghost of (template, turn) draws at a screen density (rotatable-placed-items
	/// 14.4), from the item view cache: the reference level built on this thread at its first want and left Built (on
	/// the CPU, not uploaded, until an item in the stream wants it), and the density's level asked of the view builder
	/// once the ghost has stood at that turn for a frame. The density's level is drawn when Ready or Built, else the
	/// reference, never another level; null while neither is (a refused view). So a pending install's ghost and the item
	/// a colonist installs there draw from one view. Called on the GL thread after the frame's emitSorted; the pointer is
	/// valid until the next call.
	[[nodiscard]] const cedar::TessellatedMesh* ghostView(uint32_t templateId, uint32_t turnQuanta, float screenPixelsPerMeter);

	/// Item views built so far, on any path (this thread, the first frame's task pool, the view builder), replacements
	/// for a view config change included.
	[[nodiscard]] uint64_t viewBuilds() const { return viewBuildCount.load(std::memory_order_relaxed); }

	/// What the item view cache holds for (template, turn, level): its state, the view config revision of the view it
	/// draws, and that view's mesh (null unless Ready or Built). Nullopt when it holds nothing there.
	struct CachedView {
		ViewState						 state = ViewState::Absent;
		uint64_t						 revision = 0;
		const cedar::TessellatedMesh* mesh = nullptr;
	};
	[[nodiscard]] std::optional<CachedView> cachedView(uint32_t templateId, uint32_t turnQuanta, uint8_t level) const;

	/// Set (or clear) the selected entity's outline for this frame. Injected into
	/// the depth-sort stream at its anchorY so nearer entities occlude it.
	void setSelectionOutline(SelectionOutline o) { selectionOutline = std::move(o); }

	[[nodiscard]] const LevelStats& levelStats() const { return lastLevelStats; }

  private:
	// Instance room a mesh handle starts with. A run that outgrows its handle re-uploads
	// it at the next power of two that holds the run, so a template drawn a few times a
	// frame costs 128 KB and one carpeting a zoomed-out view grows to fit.
	static constexpr uint32_t kInitialInstanceCapacity = 4096;

	// Instance room an item view's mesh handle starts with (rotatable-placed-items 9.1): a view is drawn a few times
	// a frame, so 512 bytes, doubling as a run outgrows it.
	static constexpr uint32_t kInitialViewInstanceCapacity = 16;

	// An entity whose screen bounds are at most this many pixels on their longer side is small,
	// and two small entities may draw in either order: they share a few pixels at most, and
	// which of two specks of foliage is on top is not something a player can pick out. Order
	// against anything larger is kept. Measured on the river view at zoom 0.25 (trees about
	// 2 px across): 154 of 5.3M pixels changed against exact ordering, and upright draws fell
	// from 6,505 to 550. Trees grew 2.25x since, so the same trees at that zoom are about 5 to
	// 8 px across now; the bound grew with them.
	static constexpr float kUnorderedFootprintPixels = 8.0F;

	enum class SlotState : uint8_t {
		Absent,	   // not built
		Requested, // with the level builder
		Waiting,   // built, waiting for an upload
		Ready,	   // on the GPU
		Failed,	   // the build or upload failed (logged); never retried
	};

	// GPU mesh per (template id, detail level): the SHARED geometry (VBO/IBO) every instance
	// draws, the room in its instance buffer, and the mesh's local bounds. Each handle
	// releases its buffers when its slot is released or the vector is destroyed.
	struct MeshSlot {
		cedar::InstancedMeshHandle			 handle;
		const cedar::TessellatedMesh*		 registryMesh = nullptr; // the reference level's, which the registry keeps
		std::optional<cedar::TessellatedMesh> builtMesh;				 // any other level's, built for this renderer
		uint32_t								 capacity = 0;
		uint32_t								 triangles = 0;
		cedar::Vec2						 boundsMin{0.0F, 0.0F};
		cedar::Vec2						 boundsMax{0.0F, 0.0F};
		float									 radius = 0.0F; // furthest vertex from the origin, for a rotated instance
		uint64_t								 lastDrawnFrame = 0;
		uint64_t								 wantedFrame = 0;
		SlotState								 state = SlotState::Absent;

		[[nodiscard]] const cedar::TessellatedMesh* mesh() const { return builtMesh.has_value() ? &*builtMesh : registryMesh; }
	};
	std::vector<MeshSlot> meshSlots;

	[[nodiscard]] static uint32_t slotIndex(uint32_t templateId, uint8_t level) {
		return (templateId * static_cast<uint32_t>(assets::kMaxDetailLevels)) + level;
	}

	static constexpr uint32_t kNoUse = UINT32_MAX;
	static constexpr uint32_t kNoSlot = UINT32_MAX;

	// Per template id: its registry mesh (the reference level's) and def's detail levels, which
	// levels are on the GPU, and what this frame settled for it once, at its first instanced
	// entity: the slot it draws, that mesh's bounds, and its LevelStats::uses entry.
	struct TemplateLevels {
		const cedar::TessellatedMesh* mesh = nullptr; // the registry's; null: nothing to draw
		std::span<const float>			 densities;		 // empty: one level, 0
		uint8_t							 reference = 0;
		uint8_t							 readyMask = 0; // bit i: level i is Ready
		bool							 resolved = false;
		bool							 viewed = false; // a parts def's or a garment's: its mesh is built from the view config
		uint64_t						 frame = 0;
		uint32_t						 drawSlot = kNoSlot; // kNoSlot: no level is ready
		cedar::Vec2				 boundsMin{0.0F, 0.0F};
		cedar::Vec2				 boundsMax{0.0F, 0.0F};
		float							 radius = 0.0F;
		uint32_t						 use = kNoUse;
	};
	std::vector<TemplateLevels> templateLevels;

	// The view config revision is part of a template level's key, and with the registry generation part of a view's: a
	// mesh built before a config change or a clear is not the one wanted after it.
	struct TemplateLevelKey {
		uint32_t templateId = 0;
		uint8_t	 level = 0;
		uint64_t revision = 0;
		bool	 operator==(const TemplateLevelKey&) const = default;
		struct Hash {
			size_t operator()(const TemplateLevelKey& key) const {
				return std::hash<uint64_t>{}((static_cast<uint64_t>(key.templateId) << 8U) ^ key.level ^ (key.revision << 48U));
			}
		};
	};
	struct ItemViewKey {
		uint32_t templateId = 0;
		uint32_t turnQuanta = 0;
		uint8_t	 level = 0;
		uint64_t generation = 0;
		uint64_t revision = 0;
		bool	 operator==(const ItemViewKey&) const = default;
		struct Hash {
			size_t operator()(const ItemViewKey& key) const {
				return std::hash<uint64_t>{}((static_cast<uint64_t>(key.templateId) << 24U) ^ (static_cast<uint64_t>(key.turnQuanta) << 8U) ^ key.level ^
											 (key.generation << 56U) ^ (key.revision << 40U));
			}
		};
	};

	// Counted by every path that builds an item view; the view builder's workers add to it.
	std::atomic<uint64_t> viewBuildCount{0};

	LevelBuilder<TemplateLevelKey, cedar::TessellatedMesh> levelBuilder;
	LevelBuilder<ItemViewKey, assets::ItemView>				  viewBuilder;

	// A mesh waiting for its upload, oldest first: a template level's slot, an item view's, or a view's replacement.
	enum class UploadKind : uint8_t { TemplateLevel, View, Replacement };
	struct Upload {
		uint32_t   index = 0;
		UploadKind kind = UploadKind::TemplateLevel;
	};
	std::deque<Upload> uploadQueue;
	uint64_t		   frameIndex = 0;
	double			   preparedAtTurn = 0.0; // what the view's turn lays items for, when prepareFirstViews last ran
	LevelStats		   lastLevelStats;

	// A parts item's view (def, turn, level) on the GPU (rotatable-placed-items 9.2 and 10), uploaded once: its
	// mesh, kept to re-upload when its instance buffer grows and for the placement ghost to draw, and each depth
	// strip's index range and box, in the layout's order. After a view config change, its rebuild waits beside it
	// until uploaded, then takes its place. Its state and when it was wanted and drawn are in itemViews.
	struct ViewSlot {
		cedar::InstancedMeshHandle  handle;
		cedar::TessellatedMesh	   mesh;
		std::vector<assets::ViewStrip> strips;
		uint32_t					   capacity = 0;
		cedar::TessellatedMesh	   replacementMesh;
		std::vector<assets::ViewStrip> replacementStrips;
	};
	std::vector<ViewSlot> viewSlots; // by ItemViewIndex::viewSlot
	ItemViewIndex		  itemViews;
	uint64_t			  followedRevision = 0; // the view config revision the template slots were last brought to

	// A skeleton figure's mesh on the GPU, by FigureMesh::number. A pose is drawn for a frame or two, so it goes after
	// the first frame that does not draw it.
	struct FigureSlot {
		cedar::InstancedMeshHandle handle;
		size_t					   bytes = 0;
		uint64_t				   lastDrawnFrame = 0;
	};
	std::unordered_map<uint64_t, FigureSlot> figureSlots;

	// This frame's runs, by the index the planner gave them; the planner says the order they draw in. A run of a
	// template draws its slot's mesh; a run of a depth strip (view != kNotAView) draws that strip of the view, and
	// itemsApart, set as it closes, is whether its layout's items in the frame are apart on the screen; a run of a
	// wall's depth strip (wallGraph != assets::kNotAWall) draws that strip of the graph, which lies in wallChunk.
	struct Run {
		uint32_t							slot = 0;
		uint32_t							view = kNotAView;
		uint32_t							layout = 0;
		uint32_t							strip = 0;
		uint32_t							wallGraph = assets::kNotAWall;
		uint16_t							wallChunk = 0;
		cedar::Vec2							wallPosition{0.0F, 0.0F}; // where a wall run's graph has its origin, in the render frame
		bool								itemsApart = false;
		std::vector<cedar::InstanceData> instances;
	};
	// Per wall graph, the frame its strips in the stream were last given planner mesh ids, the first of those strips,
	// and that strip's mesh id.
	struct WallFrame {
		uint64_t frame = 0;
		uint32_t firstStrip = 0;
		uint32_t firstMesh = 0;
	};
	std::vector<WallFrame> wallFrames;
	std::vector<Run>	 runs;
	uint32_t			 runCount = 0;
	RunPlanner			 planner;
	std::vector<RunSpan> runSpans; // a close's draws, reused

	// Per-frame CPU geometry for animated entities (per-part deformed, so not GPU-instanceable):
	// their parts are transformed on the CPU and flushed at their sorted position.
	std::vector<cedar::Vec2>  animVertices;
	std::vector<cedar::Color> animColors;
	std::vector<uint16_t>		   animIndices;

	// The selected entity's outline for this frame (valid=false when nothing
	// entity-backed is selected). Its pieces drawn at their anchors inside emitSorted.
	SelectionOutline	   selectionOutline;
	OutlineCursor		   outlineCursor;
	std::vector<float>	   outlineAnchors; // the pieces', this frame
	std::vector<ScreenBox> outlineBoxes;

	/// A template's mesh and detail levels, read from the registry the first time.
	TemplateLevels& levelsOf(uint32_t templateId);

	/// Settles a template's level for this frame, at its first instanced entity: asks for the level
	/// the camera's density picks and the reference level, and draws the nearest one that is ready.
	void settleLevel(uint32_t templateId, TemplateLevels& levels, LevelStats& levelStats);

	/// The slot of a template's level, made on first use.
	MeshSlot& slotAt(uint32_t index);

	/// Asks for a template's level this frame: the reference level is the registry's mesh, uploaded
	/// at once; another goes to the level builder until it comes back.
	void want(uint32_t templateId, uint8_t level);

	/// Uploads a slot's mesh and marks its level ready, or logs the failure and marks it Failed.
	void upload(uint32_t index);

	/// Frees a slot's GPU mesh and built mesh, leaving it in `state` and its level not ready.
	void release(uint32_t index, SlotState state);

	/// Takes the level builder's finished meshes, then uploads waiting meshes within the budget.
	void collectAndUpload(UploadBudget& uploads);

	/// Releases the non-reference levels not drawn for kEvictAfterFrames, and counts the rest.
	void evictStale();

	/// Follows a registry clear (every view dropped) and a view config change (each view rebuilt, drawing its old one
	/// meanwhile; each parts template re-uploaded from the registry, its finer levels built again). Idempotent.
	void followSources();

	/// Wants the replacement of every view drawn under an older view config revision, from the view builder.
	void wantReplacements();

	/// Builds an item view, counted.
	assets::ItemView buildView(const assets::AssetDefinition* def, uint32_t templateId, uint32_t turnQuanta, uint8_t level);

	/// Settles a (template, turn)'s view, as settleLevel does a template's level: asks for the level the density picks
	/// and the reference level, and draws the nearest one that is ready. kNotAView when none is. `stream` is whether an
	/// item in the stream asks, or the placement ghost.
	uint32_t settleView(uint32_t templateId, uint32_t turnQuanta, float screenPixelsPerMeter, bool stream);

	/// Asks for a (template, turn)'s view at a level this frame: the reference level is built on this thread and
	/// uploaded at once the first time, so an item draws the frame it first appears; another goes to the view builder.
	void wantView(uint32_t templateId, uint32_t turnQuanta, uint8_t level, uint8_t reference, bool stream);

	/// The view slot's mesh, sized to its slot, for a view that was built (or why not); Ready or Failed after.
	void installView(uint32_t slot, assets::ItemView view);

	/// Uploads a waiting view; Ready, or Failed (logged).
	void uploadView(uint32_t slot);

	/// Uploads a waiting replacement and swaps it in for the slot's view; on a failure (logged) the slot is Failed.
	void uploadReplacement(uint32_t slot);

	/// Logs why a build gave no view, once a build.
	static void logRefusal(const assets::ItemView& view, uint32_t templateId, uint32_t turnQuanta, uint8_t level);

	/// Before the world is first shown, and when the frame's axes have turned and every item in it with them, every view
	/// the frame draws, at its wanted level and the reference level, built on a task pool while this waits, and uploaded (rotatable-placed-items 10, load).
	void prepareFirstViews(const std::vector<assets::DepthSortItem>& items, float screenPixelsPerMeter);

	/// Strokes outline pieces [first, first + count) and flushes, at this point in the stream.
	void drawOutlinePieces(size_t first, size_t count, const assets::RenderContext& ctx);

	/// Append one animated upright's per-part-deformed, screen-space triangles to
	/// the CPU batch (anim*). animVertexBase tracks the batch's 16-bit index base.
	void emitAnimated(
		const assets::Upright&			 upright,
		const cedar::TessellatedMesh* mesh,
		cedar::Vec2 position, const assets::RenderFrame& frame,
		uint32_t& animVertexBase
	);

	/// What of a figure's mesh a record draws: all of it, or its slice.
	[[nodiscard]] static cedar::Primitives::IndexRange figureRange(const assets::Upright& upright);

	/// A skeleton figure's mesh on the GPU, uploaded where it is first drawn; invalid when that failed (logged).
	const cedar::InstancedMeshHandle& figureHandle(const assets::FigureMesh& mesh, LevelStats& levelStats);
};

}  // namespace worldview
