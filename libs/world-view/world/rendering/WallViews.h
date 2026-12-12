#pragma once

// Everything walls draw with height (docs/technical/rendering/walls-with-height.md, sections 7.5 and 9): each wall
// graph's shape, cached against ConstructionWorld::version() and the view config revision, and its views, one a level
// of `walls detailLevels`, each cached against its shape, region steps, lift, level, and both config revisions,
// resident on the GPU one mesh a chunk and drawn through the base shader. The reference level's view is built on this
// thread the frame its key moves, so a wall is never missing; the others are built off it by a LevelBuilder the first
// time the camera's density picks them, uploaded within the frame's UploadBudget, and released when nothing has drawn
// them for kEvictAfterFrames. A graph draws once a frame, at the level the camera picks or the nearest one resident.
// Main thread only.

#include "world/rendering/LevelBuilder.h"
#include "world/rendering/RenderBudgets.h"
#include "world/rendering/WallView.h"

#include <assets/DetailLevels.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallShape.h>
#include <cedar/primitives/InstanceData.h>
#include <world/camera/WorldCamera.h>

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace worldview {

	struct WallViewsSync {
		const construction::ConstructionWorld& world;
		const assets::ViewConfig&			   config;
		std::uint64_t						   viewRevision = 0;
		std::uint64_t						   renderingRevision = 0;
		WallLook							   look = WallLook::ShortWalls;
	};

	struct WallViewsDraw {
		const world::WorldCamera& camera;
		int						  viewportWidth = 0;
		int						  viewportHeight = 0;
		float					  pixelsPerMeter = 1.0F; // at zoom 1
		/// The frame's uploads of built levels, shared with the other renderers. The reference level uploads outside it.
		UploadBudget& uploads;
	};

	/// One graph as `what=walls` reports it (section 10.3).
	struct WallGraphReport {
		std::size_t segments = 0;
		std::size_t chunks = 0; ///< of the view it last drew
		std::size_t strips = 0;
		std::size_t regions = 0;
		float		level = 0.0F; ///< the density of the level it last drew, the reference level's before any draw
		std::size_t viewsResident = 0;
	};

	/// One level of `walls detailLevels` as `what=walls` reports it.
	struct WallLevelReport {
		float		pixelsPerMeter = 0.0F;
		std::size_t viewsResident = 0;
	};

	struct WallViewsReport {
		WallLook					 look = WallLook::ShortWalls;
		float						 lift = 0.0F;
		float						 level = 0.0F; ///< the density of the level the camera picked at the last draw
		std::vector<WallLevelReport> levels;
		std::vector<WallGraphReport> graphs;
		std::uint32_t				 stripsDrawn = 0;
		std::uint32_t				 chunksDrawn = 0;
		/// Views built on the main thread since the game started, the reference level's: still at rest, and still in a
		/// frame that asks for another level.
		std::uint64_t viewBuilds = 0;
		/// Views of other levels taken from the builder since the game started.
		std::uint64_t levelBuilds = 0;
		/// Graphs keyed since the game started: still at rest, as viewBuilds is.
		std::uint64_t viewKeys = 0;
		/// Graphs the last draw saw whose view at the camera's level was not on the GPU yet: queued, building, or
		/// waiting to upload. Each drew the nearest level it had.
		std::size_t pending = 0;
	};

	/// One graph's view at one level, as a LevelBuilder names it. The snapshot is everything the build reads at the
	/// reference level's density, shared and never written; the build takes its own copy at `pixelsPerMeter`.
	struct WallViewKey {
		std::uint64_t					 graph = 0; ///< the graph's serial
		std::uint64_t					 viewKey = 0;
		std::uint8_t					 level = 0;
		float							 pixelsPerMeter = 0.0F;
		std::shared_ptr<const WallBuild> snapshot;

		/// The view key holds the shape, the region steps, the lift, the level's density, and both revisions.
		bool operator==(const WallViewKey& other) const { return graph == other.graph && viewKey == other.viewKey && level == other.level; }

		struct Hash {
			std::size_t operator()(const WallViewKey& key) const noexcept;
		};
	};

	class WallViews {
	  public:
		WallViews();
		/// Tests cut chunks under another budget and hold them to another limit (WallBuild::chunkVertexBudget,
		/// chunkVertexLimit). The limit is at most kWallChunkVertexLimit: a chunk's indices are 16-bit, and one past it
		/// would wrap.
		WallViews(std::uint32_t chunkVertexBudget, std::uint32_t chunkVertexLimit);
		WallViews(const WallViews&) = delete;
		WallViews& operator=(const WallViews&) = delete;
		WallViews(WallViews&&) = delete;
		WallViews& operator=(WallViews&&) = delete;
		~WallViews() = default;

		/// Follows the world and the configs: shapes again when the world's version or the view config moved, and a
		/// graph's reference view again where its key moved. A graph that kept its shape keeps its views. A level whose
		/// shape, steps, lift, or density moved is released; one whose config alone moved draws on until its
		/// replacement is uploaded.
		void sync(const WallViewsSync& input);

		/// Takes the builder's finished views and uploads those waiting within the budget; then, for each graph whose
		/// box the camera sees, uploads its reference view if it is not resident, asks for the camera's level if that
		/// is not, and draws each chunk of the nearest resident level. Last, in the frame one falls due, releases the
		/// levels nothing has drawn for kEvictAfterFrames.
		void draw(const WallViewsDraw& input);

		[[nodiscard]] WallViewsReport report() const;

		/// Each graph's reference view on the CPU, in shape order, for tests.
		[[nodiscard]] std::vector<const WallView*> views() const;

		/// Each graph's view key revisions, (view config, rendering), for tests.
		[[nodiscard]] std::vector<std::pair<std::uint64_t, std::uint64_t>> viewRevisions() const;

		/// Every segment of a graph whose reference view could not be built, ascending: the flat pass draws those graphs
		/// as rejected (sections 5.3, 7.6, 7.7).
		[[nodiscard]] const std::vector<construction::SegmentId>& undrawableSegments() const { return undrawable; }

	  private:
		/// A graph's view at one level, on the GPU or on its way there.
		struct LevelView {
			std::vector<cedar::InstancedMeshHandle> handles;		 // one a chunk; empty while not resident
			std::uint64_t							residentKey = 0; // the view key the resident meshes were built under
			std::optional<WallView>					built;			 // back from the builder, waiting to upload
			std::uint64_t							builtKey = 0;
			std::uint64_t							failedKey = 0; // a build under this key gave no view
			std::uint64_t							lastDrawnFrame = 0;
		};

		struct Graph {
			construction::WallGraphShape		  shape;
			std::vector<std::uint16_t>			  steps; // per segment
			std::vector<construction::WallRegion> regions;
			std::uint64_t						  serial = 0;
			/// Per level: what the view's geometry follows (shape, steps, lift, wall height, density), and that with
			/// both config revisions.
			std::array<std::uint64_t, assets::kMaxDetailLevels> formKeys{};
			std::array<std::uint64_t, assets::kMaxDetailLevels> viewKeys{};
			std::uint64_t										viewRevision = 0;
			std::uint64_t										renderingRevision = 0;
			WallView											view; // the reference level's
			/// What a level build reads, as of the reference view's build.
			std::shared_ptr<const WallBuild>				   snapshot;
			std::array<LevelView, assets::kMaxDetailLevels> levelViews;
			std::uint8_t									   drawnLevel = 0;
			/// The plan box of the footprint in world metres, grown by the stroke reach and up by the lift.
			float minX = 0.0F;
			float minY = 0.0F;
			float maxX = 0.0F;
			float maxY = 0.0F;
		};

		struct Waiting {
			std::uint64_t graph = 0; // by serial
			std::uint8_t  level = 0;
		};

		void buildView(Graph& graph, const WallViewsSync& input);
		void collectFinished();
		void uploadWaiting(UploadBudget& uploads);
		void wantLevel(Graph& graph, std::uint8_t level);
		void releaseUndrawn();
		[[nodiscard]] Graph* graphOf(std::uint64_t serial);

		std::vector<Graph>							   graphs;
		std::unordered_map<std::uint64_t, std::size_t> graphBySerial;
		std::uint64_t								   nextSerial = 1;
		std::vector<float>							   levels; // walls detailLevels, as of the last sync that read them
		std::uint8_t								   referenceLevel = 0;
		std::uint8_t								   cameraLevel = 0;
		std::deque<Waiting>							   uploadQueue; // built views, oldest first
		std::uint64_t								   frame = 0;
		/// The first frame a level could be due for release: releaseUndrawn walks the graphs then and not before.
		std::uint64_t								   nextReleaseFrame = std::numeric_limits<std::uint64_t>::max();
		std::uint64_t								   shapesVersion = ~0ULL;
		std::uint64_t								   shapesViewRevision = ~0ULL;
		std::uint64_t								   builds = 0;
		std::uint64_t								   levelBuilds = 0;
		std::uint64_t								   keyComputations = 0;
		std::uint64_t								   keysRenderingRevision = ~0ULL;
		float										   keysHeightMeters = 0.0F;
		std::vector<construction::SegmentId>		   undrawable;
		WallLook									   look = WallLook::ShortWalls;
		float										   lift = 0.0F;
		std::uint32_t								   chunksDrawn = 0;
		std::uint32_t								   levelsAwaited = 0; // in the last draw
		std::uint32_t								   chunkVertexBudget = kWallChunkVertexBudget;
		std::uint32_t								   chunkVertexLimit = kWallChunkVertexLimit;

		LevelBuilder<WallViewKey, WallView> builder; // last: its worker is joined before anything above goes
	};

} // namespace worldview
