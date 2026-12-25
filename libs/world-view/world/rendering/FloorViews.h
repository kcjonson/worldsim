#pragma once

// Every built floor as it is drawn (docs/technical/rendering/walls-with-height.md, section 17.10): the floor groups,
// cached against what the grouping reads (construction::builtFloorsHash, the view config revision, and the foundation
// height), and each group's views, one a level of `walls detailLevels`, each cached against the group's shape, the
// lift, the level, the view config revision, and the floor patterns' revision, resident on the GPU one mesh a chunk
// and drawn through the base shader. A group with nothing on the GPU has its reference level built on this thread
// the first frame the camera sees it, within kFloorBuildVertexBudget a frame, so a floor is in the frame its
// foundation is built. Every other view is built off this thread by a LevelBuilder, uploaded within the frame's
// UploadBudget, and, but for the reference level, released when nothing has drawn it for kEvictAfterFrames; a
// group's resident views draw on meanwhile, and the reference level's stays if the build of its replacement fails,
// so a floor that draws never goes missing. A group is laid for the turn its building stands at (world::GroundTurn::footing), since
// its step faces the viewer whichever way the ground lies, and each view draws turned by what that has moved since; past
// the redraw step the group is laid again, a few a frame, and its views draw on until the builder's take their places. Only the meshes and their counts are kept. The wall view setting is in
// no key. Main thread only.

#include "world/rendering/FloorView.h"
#include "world/rendering/LevelBuilder.h"
#include "world/rendering/RenderBudgets.h"

#include <assets/DetailLevels.h>
#include <assets/ViewConfig.h>
#include <construction/ConstructionWorld.h>
#include <construction/FloorShape.h>
#include <cedar/primitives/InstanceData.h>
#include <assets/placement/RenderFrame.h>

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
		/// ConstructionRegistry::floorPatternRevision(), which a floor pattern's values move.
		std::uint64_t patternRevision = 0;
		/// The frame to be drawn: how each group's place stands turned, and which are near the view. Without one nothing is
		/// turned.
		const assets::RenderFrame* frame = nullptr;
	};

	/// Vertices of reference views built and uploaded on the calling thread in one frame, for groups with nothing to
	/// draw meanwhile. A group a foundation's change made is built in the frame after the change whatever has been
	/// spent, so a foundation just built is never missing, and so is the first group of any frame; past the budget
	/// the rest wait for the next frames, about a dozen ordinary floors a frame (a 9 by 7 m Wood floor is about
	/// 1,400 vertices), which is how a loaded base, or one the camera comes to, is spread.
	inline constexpr std::uint32_t kFloorBuildVertexBudget = 16384;

	struct FloorViewsDraw {
		const assets::RenderFrame& frame;
		/// The frame's uploads of views from the builder, shared with the other renderers.
		UploadBudget& uploads;
		/// Whether the floors spend the budget in this draw, ahead of the renderers that draw after them. When false
		/// the caller runs uploadBuilt once those have spent, so no renderer is first every frame.
		bool uploadsFirst = true;
	};

	/// One group as `what=floors` reports it: the view it last drew, and nothing but its foundations before any is up.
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
		/// Screen metres the step shows below a south edge (floorLiftMicrometers).
		float						  lift = 0.0F;
		std::vector<FloorGroupReport> groups;
		std::uint32_t				  chunksDrawn = 0;
		/// Reference level views built since the game started, on either thread: still at rest, still when the wall
		/// view switches, and still for a group nothing changed.
		std::uint64_t viewBuilds = 0;
		/// Views of other levels taken from the builder since the game started.
		std::uint64_t levelBuilds = 0;
		/// Times the built foundations were grouped: still while walls, openings, and blueprints change.
		std::uint64_t groupings = 0;
	};

	/// One group's view at one level, as a LevelBuilder names it. The snapshot is everything the build reads at the
	/// reference level's density, shared and never written; the build takes its own copy at `pixelsPerMeter`.
	struct FloorViewKey {
		std::uint64_t					  group = 0; ///< the group's serial
		std::uint64_t					  viewKey = 0;
		std::uint8_t					  level = 0;
		float							  pixelsPerMeter = 0.0F;
		std::shared_ptr<const FloorBuild> snapshot;
		double							  laidTurn = 0.0; ///< what the snapshot's shape is turned by

		/// The view key holds the group's shape as turned, the lift, the level's density, and both revisions.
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
		/// Tests build the views off this thread with their own function, to have one fail.
		explicit FloorViews(LevelBuilder<FloorViewKey, FloorView>::BuildFn build);
		FloorViews(const FloorViews&) = delete;
		FloorViews& operator=(const FloorViews&) = delete;
		FloorViews(FloorViews&&) = delete;
		FloorViews& operator=(FloorViews&&) = delete;
		~FloorViews() = default;

		/// Follows the world and the configs: groups again when the built foundations, the view config, or the
		/// foundation height moved, and keys each group's views again. It builds nothing. A group that kept its shape
		/// keeps its views, and so does one whose foundations are as they were and whose neighbours alone moved, as
		/// a change of the face reach moves them. A level whose shape, lift, or density moved is released, but for the
		/// reference level's, which draws on with one whose config alone moved until its replacement is uploaded.
		void sync(const FloorViewsSync& input);

		/// Takes the builder's finished views and, when the floors spend first, uploads those waiting within the
		/// budget; then, for each group whose box the camera sees: builds and uploads its reference view here if the
		/// group has nothing resident (within kFloorBuildVertexBudget), or asks the builder for it if it has; asks
		/// for the camera's level; and draws each chunk of the nearest resident level, at once. Last, in the frame
		/// one falls due, releases the levels nothing has drawn for kEvictAfterFrames.
		void draw(const FloorViewsDraw& input);

		/// Times a group was laid again for its turn since the game started.
		[[nodiscard]] std::uint64_t laidAgain() const { return timesLaidAgain; }

		/// Uploads the builder's views that wait, within the budget: for the frames the floors spend after the others.
		void uploadBuilt(UploadBudget& uploads);

		[[nodiscard]] FloorViewsReport report() const;

		/// Each group's members' floor colours as its next view is built with them, in group order, for tests.
		[[nodiscard]] std::vector<std::vector<cedar::Color>> memberColors() const;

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
			double									laidTurn = 0.0;	 // what they were laid for, in radians
			double									builtTurn = 0.0; // and the waiting view
			Counts									counts;			 // the resident view's
			std::optional<FloorView>				built;			 // back from the builder, waiting to upload
			std::uint64_t							builtKey = 0;
			std::uint64_t							failedKey = 0; // a build under this key gave no view
			std::uint64_t							lastDrawnFrame = 0;
		};

		struct Group {
			/// The group's shape as the world has it, and as laid on the screen for `laidTurn` (turnedShape), the one copy
			/// every snapshot shares.
			std::shared_ptr<const construction::FloorGroup> onGround;
			std::shared_ptr<const construction::FloorGroup> shape;
			double											laidTurn = 0.0;
			/// A corner of its first floor, which tells the building it is part of.
			world::WorldPoint place;
			std::uint64_t									serial = 0;
			/// Per level: what the view shows (the shape on the ground, the lift, the density), and that with the turn it is
			/// laid for and both revisions.
			std::array<std::uint64_t, assets::kMaxDetailLevels> formKeys{};
			std::array<std::uint64_t, assets::kMaxDetailLevels> viewKeys{};
			/// What a build reads at the reference level's density, as of the last time the keys moved.
			std::shared_ptr<const FloorBuild>				snapshot;
			std::array<LevelView, assets::kMaxDetailLevels> levelViews;
			std::uint8_t									drawnLevel = 0;
			/// The frame a group made by a foundation's change first draws in, when its view is built whatever the
			/// frame has spent: the blueprint or the floor it replaces drew the frame before. 0 for any other group.
			std::uint64_t dueFrame = 0;
			/// The floor's plan box on the screen in metres from its origin, grown by the stroke reach and down the screen by the lift.
			float minX = 0.0F;
			float minY = 0.0F;
			float maxX = 0.0F;
			float maxY = 0.0F;
			/// The box's farthest corner from the origin.
			float reach = 0.0F;
		};

		struct Waiting {
			std::uint64_t group = 0; // by serial
			std::uint8_t  level = 0;
		};

		/// Keys a group's levels for the shape it is laid as, and takes a snapshot where a key moved.
		void keyViews(Group& group);
		/// Lays again the groups near the view that have turned past the redraw step, within kLayAgainTime.
		void layTurned(const assets::RenderFrame* frame);
		static void layOut(Group& group, double turn);
		/// Whether any of a group's views, standing at `turn` with its origin at `origin` in the frame, can be within
		/// `view`, a box there.
		static bool within(const Group& group, double turn, glm::vec2 origin, const assets::VisibleBounds& view);
		void takeSnapshot(Group& group);
		void collectFinished();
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
		std::uint64_t seenVersion = ~0ULL;	   // the world's, when builtFloorsHash was last taken
		std::uint64_t groupsFloorsHash = 0;	   // what the groups were made from
		bool		  grouped = false;
		std::uint64_t groupsViewRevision = ~0ULL;
		std::uint64_t keysPatternRevision = ~0ULL;
		std::uint64_t timesLaidAgain = 0;
		std::size_t	  layNext = 0; // the group layTurned goes on from
		/// The view config every snapshot shares, as of groupsViewRevision.
		std::shared_ptr<const assets::ViewConfig> config;
		std::uint64_t							  groupings = 0;
		std::uint32_t							  builtThisFrame = 0; // vertices of reference views built on this thread
		float		  keysHeightMeters = 0.0F;
		std::int64_t  liftMicrometers = 0; // floorLiftMicrometers, as of the last sync that keyed the views
		std::uint64_t builds = 0;
		std::uint64_t levelBuilds = 0;
		std::uint32_t chunksDrawn = 0;
		std::uint32_t chunkVertexBudget = kFloorChunkVertexBudget;
		std::uint32_t chunkVertexLimit = kFloorChunkVertexLimit;

		LevelBuilder<FloorViewKey, FloorView> builder; // last: its worker is joined before anything above goes
	};

} // namespace worldview
