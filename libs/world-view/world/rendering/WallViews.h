#pragma once

// Everything walls draw with height (docs/technical/rendering/walls-with-height.md, sections 5.6, 7.5, 8, and 9): each
// wall graph's shape, cached against ConstructionWorld::version() and the view config revision, its depth strips, cut
// from its footprint, each wall's height in steps, read every frame from the work done on it, and its views, one a
// level of `walls detailLevels`, each cached against its shape, strips, region steps, lift, level, and both config
// revisions, resident on the GPU one mesh a chunk and drawn through the base shader. The reference level's view is
// built on this thread the frame a graph is new or its shape, cut, lift, or a config moves, so a wall is never
// missing; for a height step alone it is built off this thread and the view that stands draws until it lands; the
// others are built off it by a LevelBuilder the first time the camera's density picks them, uploaded within the
// frame's UploadBudget, and released when nothing has drawn them for kEvictAfterFrames. A level's view that was keyed
// anew while it built still goes up if the graph kept its form, and the key that stands is asked for after it, so
// walls that rise faster than a level builds are drawn a build behind and never held at an old height. Each graph is laid
// (turned to the screen, cut, and lit) for the turn its building stands at (world::GroundTurn::footing) and drawn turned by
// what that has moved since; past the redraw step it is laid again, a few graphs a frame and only near the view, and its
// levels draw on as they were laid until the builder's take their places. A graph draws strip by strip
// in the depth-sorted stream, each frame at the level the camera picks or the nearest one resident. Main thread only.

#include "world/rendering/LevelBuilder.h"
#include "world/rendering/RenderBudgets.h"
#include "world/rendering/WallView.h"

#include <assets/DepthStrips.h>
#include <assets/DetailLevels.h>
#include <assets/ViewConfig.h>
#include <assets/placement/WorldDepthSort.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallShape.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <cedar/primitives/InstanceData.h>
#include <cedar/primitives/Primitives.h>
#include <assets/placement/RenderFrame.h>

#include <glm/vec2.hpp>

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ecs {
	class DoorSystem;
	class PlayerVisibilitySystem;
}

namespace worldview {

	struct WallViewsSync {
		const construction::ConstructionWorld& world;
		/// Where the work done on each wall is read (section 5.6). Without it a built wall stands whole and a blueprint
		/// has nothing standing. Which doors the player is shown open is asked of its systems
		/// (PlayerVisibilitySystem::showsDoorOpen); without it every door is shut.
		ecs::World*				  entities = nullptr;
		const assets::ViewConfig& config;
		std::uint64_t						   viewRevision = 0;
		std::uint64_t						   renderingRevision = 0;
		WallLook							   look = WallLook::ShortWalls;
		/// The frame to be drawn: how each graph's place stands turned, and which are near the view. Without one nothing
		/// is turned.
		const assets::RenderFrame* frame = nullptr;
	};

	struct WallViewsFrame {
		const assets::RenderFrame& frame;
		/// The frame's uploads of built levels, shared with the other renderers. The reference level uploads outside it.
		UploadBudget& uploads;
	};

	/// One graph as `what=walls` reports it (section 10.3).
	struct WallGraphReport {
		std::size_t segments = 0;
		std::size_t chunks = 0; ///< of the view it last drew
		std::size_t strips = 0; ///< of its cut
		std::size_t regions = 0;
		float		level = 0.0F; ///< the density of the level it last drew, the reference level's before any draw
		std::size_t viewsResident = 0;
		double		turn = 0.0; ///< its strips are laid for, in radians; what it draws may be older
		/// Per segment, in the shape's order, how many height steps of it stand (section 5.6).
		std::vector<std::uint16_t> heightSteps;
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
		std::uint16_t				 fullHeightSteps = 0; ///< a whole wall's height in steps
		std::vector<WallLevelReport> levels;
		std::vector<WallGraphReport> graphs;
		std::uint32_t				 stripsDrawn = 0; ///< in the last frame
		std::uint32_t				 chunksDrawn = 0; ///< chunks the last frame drew a strip of
		/// Reference views built since the game started: on the main thread for a new or reshaped graph, a view switch,
		/// or a config change, and taken from the builder for a height step. Still at rest, and still in a frame that
		/// asks for another level.
		std::uint64_t viewBuilds = 0;
		/// Views of other levels taken from the builder since the game started.
		std::uint64_t levelBuilds = 0;
		/// Graphs keyed since the game started: still at rest, as viewBuilds is.
		std::uint64_t viewKeys = 0;
		/// Graphs the last draw saw whose view at the camera's level was not on the GPU yet: queued, building, or
		/// waiting to upload. Each drew the nearest level it had.
		std::size_t pending = 0;
		/// Graphs whose reference view is a height step behind their walls: the builder has it, and the view that
		/// stands draws.
		std::size_t stepsBehind = 0;
	};

	/// The strips of a graph a frame's stream holds: `count` consecutive strips of its cut from `first` on.
	struct WallStripStretch {
		std::uint32_t first = 0;
		std::uint32_t count = 0;
	};

	/// What drawing a run of strips came to.
	struct WallStripsDrawn {
		std::uint32_t triangles = 0;
		std::uint32_t draws = 0;
	};

	/// A graph's strips as laid for one turn.
	struct WallLaid {
		double						  turn = 0.0; ///< of the ground on the screen, in radians
		std::uint64_t				  cutKey = 0;
		std::shared_ptr<const assets::StripCut> cut;
		/// One a strip of the cut, in its order, ascending anchor: measured from the middle of the origin's chunk along
		/// the axes it was laid for.
		std::vector<assets::Upright> uprights;
		/// Where the graph's origin is, and the plan box of the footprint, both measured as the uprights are.
		glm::vec2 origin{0.0F};
		glm::vec2 low{0.0F};
		glm::vec2 high{0.0F};
		/// The farthest corner of the footprint's box from the origin.
		float reach = 0.0F;
	};

	/// One graph's view at one level, as a LevelBuilder names it. The snapshot is everything the build reads at the
	/// reference level's density, shared and never written; the build takes its own copy at `pixelsPerMeter`.
	struct WallViewKey {
		std::uint64_t					 graph = 0; ///< the graph's serial
		std::uint64_t					 viewKey = 0;
		/// What the view shows (Graph::formKeys): a view of another form is never drawn.
		std::uint64_t formKey = 0;
		std::uint8_t					 level = 0;
		float							 pixelsPerMeter = 0.0F;
		std::shared_ptr<const WallBuild> snapshot;
		/// The strips the snapshot was cut into, placed, for the turn it was laid for.
		std::shared_ptr<WallLaid>		 laid;

		/// The view key holds the shape as turned, the strip cut, the region steps, the lift, the level's density, and both revisions.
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

		/// Follows the world, the work on its walls, how they stand turned, and the configs: shapes again when the world's
		/// version or the view config moved, a graph's strip cut again where its footprint or the config's strip keys moved
		/// or it was laid again for its turn, each wall's height step from its work every call, and a graph's reference view again where its key moved: here, or by
		/// the builder for a height step or a turn alone, whose view a later call takes. A graph that
		/// kept its shape keeps its views. A level whose shape, cut, lift, or density moved is released; one whose
		/// steps or config alone moved draws on until its replacement is uploaded.
		void sync(const WallViewsSync& input);

		/// Opens a frame: takes the builder's finished views and uploads those waiting within the budget; then, for
		/// each graph whose box the camera sees, uploads its reference view if it is not resident, asks for the
		/// camera's level if that is not, and settles the level it draws, the nearest resident. The answer is one
		/// stretch a graph with strips in the view's rows, those strips' uprights ascending by anchor, for
		/// WorldDepthGather::gather; they stay valid until the next sync.
		[[nodiscard]] std::span<const assets::WallStretch> beginFrame(const WallViewsFrame& input);

		/// The stretch of the graph an upright names that beginFrame put in the stream. A graph numbers its strips'
		/// planner meshes over these alone: the rest of its cut is not in the count the planner is sized by.
		[[nodiscard]] WallStripStretch streamedStrips(std::uint32_t graph) const;

		/// A strip of a graph in view, in the view the frame draws it from: its chunk, index range, and box in metres
		/// from the graph's origin. Null where the view draws nothing in that strip.
		[[nodiscard]] const WallViewStrip* strip(std::uint32_t graph, std::uint32_t strip) const;

		/// Draws `count` strips of a graph from `first` on, which share a chunk and all draw something, the graph's origin
		/// at `position` in the render frame: as one ranged draw where every door in them shows shut, and in ranges round
		/// each that shows open (section 7.10).
		WallStripsDrawn drawStrips(
			std::uint32_t graph, std::uint32_t first, std::uint32_t count, const cedar::Primitives::WorldCamera& camera, cedar::Vec2 position
		);

		/// How far a graph in view draws turned from how its strips are laid, in radians.
		[[nodiscard]] float drawnTurn(std::uint32_t graph) const { return graphs[graph].drawnTurn; }

		/// Times a graph was laid again for its turn since the game started.
		[[nodiscard]] std::uint64_t laidAgain() const { return timesLaidAgain; }

		/// Closes the frame: in the frame one falls due, releases the levels nothing has drawn for kEvictAfterFrames.
		void endFrame();

		[[nodiscard]] WallViewsReport report() const;

		/// Each graph's reference view on the CPU, in shape order, for tests.
		[[nodiscard]] std::vector<const WallView*> views() const;

		/// Each graph's view key revisions, (view config, rendering), for tests.
		[[nodiscard]] std::vector<std::pair<std::uint64_t, std::uint64_t>> viewRevisions() const;

		/// Every segment of a graph whose reference view could not be built, ascending: the committed pass draws those
		/// graphs as bare lines (sections 5.3, 7.6, 7.7, 8.1).
		[[nodiscard]] const std::vector<construction::SegmentId>& undrawableSegments() const { return undrawable; }

	  private:
		/// A graph's view at one level, on the GPU or on its way there.
		struct LevelView {
			std::vector<cedar::InstancedMeshHandle> handles;		 // one a chunk; empty while not resident
			std::vector<cedar::InstancedMeshHandle> openHandles;	 // one a chunk: its `whenOpen`, none where that is empty
			std::vector<WallViewStrip>				strips;			 // the resident view's, one a strip of the cut
			std::vector<WallDoorPiece>				doorPieces;		 // the resident view's
			/// How far north and south of its anchor any of `strips` draws: its interval, the lift, its strokes, and a
			/// line wall's band, as the view drew them.
			float drawnNorth = 0.0F;
			float drawnSouth = 0.0F;
			std::uint64_t							residentKey = 0; // the view key the resident meshes were built under
			std::shared_ptr<WallLaid>				laid;			 // the strips the resident view was built on
			std::shared_ptr<WallLaid>				builtLaid;		 // and the waiting one
			std::optional<WallView>					built;			 // back from the builder, waiting to upload
			std::uint64_t							builtKey = 0;
			std::uint64_t							failedKey = 0; // a build under this key gave no view
			std::uint64_t							lastDrawnFrame = 0;
		};

		struct Graph {
			construction::WallGraphShape		  onGround; // as the world has it
			construction::WallGraphShape		  shape;	// as laid on the screen (turnedShape)
			std::vector<ecs::EntityID>			  entities; // per segment, where its work is read
			std::vector<std::uint16_t>			  steps;	// per segment
			std::vector<std::uint8_t>			  takenDown; // per segment: a blueprint being taken down again
			std::vector<construction::WallRegion> regions;
			std::uint64_t						  serial = 0;
			/// `shape` cut into depth strips and placed, and the same for the view `view` is, laid for an older turn while a
			/// new one is with the builder.
			std::shared_ptr<WallLaid> laid;
			std::shared_ptr<WallLaid> viewLaid;
			/// An end of its first wall, which tells the building it is part of.
			world::WorldPoint place;
			/// How far the view it draws stands turned from how that was laid.
			float drawnTurn = 0.0F;
			/// The stretch of the uprights the last beginFrame put in the stream; none when it gave the graph no stretch.
			WallStripStretch streamed;
			/// Per chunk of the level it draws, the last frame a strip of it drew.
			std::vector<std::uint64_t> chunkFrames;
			/// Per level: what the view shows (the shape on the ground, the strip keys, lift, wall height, density), and that
			/// with the turn it is laid for, the walls' steps, and both config revisions.
			std::array<std::uint64_t, assets::kMaxDetailLevels> formKeys{};
			std::array<std::uint64_t, assets::kMaxDetailLevels> viewKeys{};
			std::uint64_t										viewRevision = 0;
			std::uint64_t										renderingRevision = 0;
			WallView											view; // the reference level's
			/// The key `view` was built under: the reference level's own, or an older one while a height step's view
			/// is with the builder.
			std::uint64_t referenceKey = 0;
			/// What a level build reads, as of the reference view's build.
			std::shared_ptr<const WallBuild>				   snapshot;
			std::array<LevelView, assets::kMaxDetailLevels> levelViews;
			/// Per level, the request that is with the builder, wanted again until it lands (WallViews::want), and the
			/// frame it was last wanted in.
			std::array<std::optional<WallViewKey>, assets::kMaxDetailLevels> asked;
			std::array<std::uint64_t, assets::kMaxDetailLevels>			 askedFrame{};
			std::uint8_t									   drawnLevel = 0;
			/// What the views draw past the footprint: the strokes on every side, and the lift up the screen.
			float strokeReach = 0.0F;
			float liftReach = 0.0F;
		};

		struct Waiting {
			std::uint64_t graph = 0; // by serial
			std::uint8_t  level = 0;
		};

		/// Reads each of a graph's walls' steps from the work done on it, and whether it is a blueprint being taken
		/// down. Whether any moved.
		bool readSteps(Graph& graph, const WallViewsSync& input) const;
		/// Keys a graph's levels. Where a key moved, builds its reference view again here, or for a height step alone
		/// leaves it to the builder.
		void keyViews(Graph& graph, const WallViewsSync& input);
		/// Asks the builder for the reference view of every graph a height step left behind.
		void wantReferences();
		/// Asks the builder for a graph's view at a level: the request it has of that level, or the level's key as it
		/// stands when it has none.
		void want(Graph& graph, std::uint8_t level);
		/// Makes `view`, built under `key` on `laid`, a graph's reference view.
		void takeReference(Graph& graph, WallView view, std::uint64_t key, std::shared_ptr<WallLaid> laid);
		/// Stands a graph's shape as the screen has it at `turn`, and cuts and places its strips.
		static void layOut(Graph& graph, const assets::ViewConfig& config, double turn);
		/// Lays again the graphs near the view that have turned past the redraw step, within kLayAgainTime.
		void layTurned(const WallViewsSync& input);
		/// Where a graph's corner is in the frame, for its uprights to be measured from, laid for `laid`.
		static glm::vec2 originIn(const assets::RenderFrame& frame, const world::Footing& footing, const Graph& graph, const WallLaid& laid);
		/// Whether any of a graph's view laid as `laid` can be within `view`, a box in the frame, turned by `apart`.
		static bool within(const Graph& graph, const WallLaid& laid, glm::vec2 origin, double apart, const assets::VisibleBounds& view);
		void listUndrawable();
		void buildView(Graph& graph, const WallViewsSync& input);
		/// Which doors show open, read again where an answer may have moved. No view's key holds it.
		void readDoors(ecs::World* entities);
		/// Puts a view's chunks on the GPU as the level's, in the place of the ones there.
		static void upload(LevelView& levelView, const WallView& view);
		static void release(LevelView& levelView);
		static void measure(LevelView& levelView);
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
		std::uint64_t								   timesLaidAgain = 0;
		std::size_t									   layNext = 0; // the graph layTurned goes on from
		std::uint64_t								   builds = 0;
		std::uint64_t								   levelBuilds = 0;
		std::uint64_t								   keyComputations = 0;
		std::uint64_t								   keysRenderingRevision = ~0ULL;
		float										   keysHeightMeters = 0.0F;
		/// A full wall's height in steps: the wall height over walls heightStepMeters (section 5.6).
		std::uint16_t fullHeightSteps = 1;
		std::vector<construction::SegmentId>		   undrawable;
		WallLook									   look = WallLook::ShortWalls;
		float										   lift = 0.0F;
		/// What the doors' answers were last read from.
		struct DoorsRead {
			const ecs::PlayerVisibilitySystem* seen = nullptr; // null where the player is shown each door as it is
			const ecs::DoorSystem*			   doors = nullptr;
			std::uint64_t					   revision = 0; // of whichever answers
			std::uint64_t					   shapesVersion = ~0ULL;

			bool operator==(const DoorsRead&) const = default;
		};
		DoorsRead										   doorsRead;
		std::unordered_set<construction::OpeningId>		   openDoors; // the ones that show open
		std::vector<WallDrawRange>						   drawRanges; // drawStrips' scratch
		std::vector<assets::WallStretch>				   stretches; // the frame's graphs in view
		std::uint32_t								   stripsDrawn = 0;
		std::uint32_t								   chunksDrawn = 0;
		std::uint32_t								   levelsAwaited = 0; // in the last frame
		std::uint32_t								   chunkVertexBudget = kWallChunkVertexBudget;
		std::uint32_t								   chunkVertexLimit = kWallChunkVertexLimit;

		LevelBuilder<WallViewKey, WallView> builder; // last: its worker is joined before anything above goes
	};

} // namespace worldview
