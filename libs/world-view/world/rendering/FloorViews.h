#pragma once

// Every built floor as it is drawn (docs/technical/rendering/walls-with-height.md, section 17.10): the floor groups,
// cached against ConstructionWorld::version(), the view config revision, and the foundation height, and each
// group's views, one a level of `walls detailLevels`, each cached against the group's shape, the lift, the level,
// and both config revisions, resident on the GPU one mesh a chunk and drawn through the base shader. Kept as
// WallViews keeps walls: the reference level's view is built on this thread the frame its key moves, so a floor is
// in the frame its foundation is built; the others are built off it by a LevelBuilder the first time the camera's
// density picks them, uploaded within the frame's UploadBudget, and released when nothing has drawn them for
// kEvictAfterFrames. The wall view setting is in no key. Main thread only.

#include "world/rendering/FloorView.h"
#include "world/rendering/LevelBuilder.h"
#include "world/rendering/RenderBudgets.h"

#include <assets/DetailLevels.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <construction/FloorShape.h>
#include <cedar/primitives/InstanceData.h>
#include <world/camera/WorldCamera.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace worldview {

	struct FloorViewsSync {
		const construction::ConstructionWorld& world;
		const assets::ViewConfig&			   config;
		std::uint64_t						   viewRevision = 0;
		/// ConstructionRegistry::renderingRevision(), which the materials' patterns move.
		std::uint64_t renderingRevision = 0;
	};

	struct FloorViewsDraw {
		const world::WorldCamera& camera;
		int						  viewportWidth = 0;
		int						  viewportHeight = 0;
		float					  pixelsPerMeter = 1.0F; // at zoom 1
		/// The frame's uploads of built levels, shared with the other renderers. The reference level uploads outside it.
		UploadBudget& uploads;
	};

	/// One group as `what=floors` reports it: the view it last drew, the reference level's before any draw.
	struct FloorGroupReport {
		std::size_t	  foundations = 0;
		std::size_t	  chunks = 0;
		float		  level = 0.0F; ///< the density of that view's level
		std::uint32_t joints = 0;
		std::uint32_t faceEdges = 0;
		std::uint32_t seams = 0;
		std::size_t	  viewsResident = 0;
	};

	struct FloorViewsReport {
		/// Screen metres the step shows below a south edge (floorLiftFor).
		float						  lift = 0.0F;
		std::vector<FloorGroupReport> groups;
		std::uint32_t				  chunksDrawn = 0;
		/// Views built on the main thread since the game started, the reference level's: still at rest, still when the
		/// wall view switches, and still for a group nothing changed.
		std::uint64_t viewBuilds = 0;
		/// Views of other levels taken from the builder since the game started.
		std::uint64_t levelBuilds = 0;
	};

	/// One group's view at one level, as a LevelBuilder names it. The snapshot is everything the build reads at the
	/// reference level's density, shared and never written; the build takes its own copy at `pixelsPerMeter`.
	struct FloorViewKey {
		std::uint64_t					  group = 0; ///< the group's serial
		std::uint64_t					  viewKey = 0;
		std::uint8_t					  level = 0;
		float							  pixelsPerMeter = 0.0F;
		std::shared_ptr<const FloorBuild> snapshot;

		/// The view key holds the group's shape, the lift, the level's density, and both revisions.
		bool operator==(const FloorViewKey& other) const { return group == other.group && viewKey == other.viewKey && level == other.level; }

		struct Hash {
			std::size_t operator()(const FloorViewKey& key) const noexcept;
		};
	};

	class FloorViews {
	  public:
		FloorViews();
		/// Tests cut chunks under another budget and limit (FloorBuild::chunkVertexBudget, chunkVertexLimit).
		FloorViews(std::uint32_t chunkVertexBudget, std::uint32_t chunkVertexLimit);
		FloorViews(const FloorViews&) = delete;
		FloorViews& operator=(const FloorViews&) = delete;
		FloorViews(FloorViews&&) = delete;
		FloorViews& operator=(FloorViews&&) = delete;
		~FloorViews() = default;

		/// Follows the world and the configs: groups again when the world's version, the view config, or the
		/// foundation height moved, and a group's reference view again where its key moved. A group that kept its
		/// shape keeps its views. A level whose shape, lift, or density moved is released; one whose config alone moved
		/// draws on until its replacement is uploaded.
		void sync(const FloorViewsSync& input);

		/// Takes the builder's finished views and uploads those waiting within the budget; then, for each group whose
		/// box the camera sees, uploads its reference view if it is not resident, asks for the camera's level if that
		/// is not, and draws each chunk of the nearest resident level, at once. Last, in the frame one falls due,
		/// releases the levels nothing has drawn for kEvictAfterFrames.
		void draw(const FloorViewsDraw& input);

		[[nodiscard]] FloorViewsReport report() const;

		/// Each group's reference view on the CPU, in group order, for tests.
		[[nodiscard]] std::vector<const FloorView*> views() const;

	  private:
		/// What a view drew, by count, kept after its meshes are on the GPU.
		struct Counts {
			std::uint32_t joints = 0;
			std::uint32_t faceEdges = 0;
			std::uint32_t seams = 0;
		};

		/// A group's view at one level, on the GPU or on its way there.
		struct LevelView {
			std::vector<cedar::InstancedMeshHandle> handles;		 // one a chunk; empty while not resident
			std::uint64_t							residentKey = 0; // the view key the resident meshes were built under
			Counts									counts;			 // the resident view's
			std::optional<FloorView>				built;			 // back from the builder, waiting to upload
			std::uint64_t							builtKey = 0;
			std::uint64_t							failedKey = 0; // a build under this key gave no view
			std::uint64_t							lastDrawnFrame = 0;
		};

		struct Group {
			construction::FloorGroup shape;
			std::uint64_t			 serial = 0;
			/// Per level: what the view's geometry follows (shape, lift, density), and that with both config revisions.
			std::array<std::uint64_t, assets::kMaxDetailLevels> formKeys{};
			std::array<std::uint64_t, assets::kMaxDetailLevels> viewKeys{};
			FloorView											view; // the reference level's
			/// What a level build reads, as of the reference view's build.
			std::shared_ptr<const FloorBuild>				snapshot;
			std::array<LevelView, assets::kMaxDetailLevels> levelViews;
			std::uint8_t									drawnLevel = 0;
			/// The floor's plan box in world metres, grown by the stroke reach and down the screen by the lift.
			float minX = 0.0F;
			float minY = 0.0F;
			float maxX = 0.0F;
			float maxY = 0.0F;
		};

		struct Waiting {
			std::uint64_t group = 0; // by serial
			std::uint8_t  level = 0;
		};

		void buildView(Group& group, const FloorViewsSync& input);
		void collectFinished();
		void uploadWaiting(UploadBudget& uploads);
		void wantLevel(Group& group, std::uint8_t level);
		void releaseUndrawn();
		[[nodiscard]] Group* groupOf(std::uint64_t serial);

		std::vector<Group>							   groups;
		std::unordered_map<std::uint64_t, std::size_t> groupBySerial;
		std::uint64_t								   nextSerial = 1;
		std::vector<float>							   levels; // walls detailLevels, as of the last sync that read them
		std::uint8_t								   referenceLevel = 0;
		std::uint8_t								   cameraLevel = 0;
		std::deque<Waiting>							   uploadQueue; // built views, oldest first
		std::uint64_t								   frame = 0;
		/// The first frame a level could be due for release: releaseUndrawn walks the groups then and not before.
		std::uint64_t nextReleaseFrame = std::numeric_limits<std::uint64_t>::max();
		std::uint64_t groupsVersion = ~0ULL;
		std::uint64_t groupsViewRevision = ~0ULL;
		std::uint64_t keysRenderingRevision = ~0ULL;
		float		  keysHeightMeters = 0.0F;
		float		  lift = 0.0F;
		std::uint64_t builds = 0;
		std::uint64_t levelBuilds = 0;
		std::uint32_t chunksDrawn = 0;
		std::uint32_t chunkVertexBudget = kFloorChunkVertexBudget;
		std::uint32_t chunkVertexLimit = kFloorChunkVertexLimit;

		LevelBuilder<FloorViewKey, FloorView> builder; // last: its worker is joined before anything above goes
	};

} // namespace worldview
