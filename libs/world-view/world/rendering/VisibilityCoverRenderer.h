#pragma once

// The player visibility cover (player-visibility.md 3.4, sight-softening.md 7): two masked fills over
// the view after the world is drawn. The tint darkens everything out of every player colonist's sight;
// the unseen fill, opaque over it, hides everything outside the seen record and its pending shapes.
// Both edges fade inside the brighter area, and each colonist's soft bodies and opaque shadow edges
// draw their triangles, bands, and fins: vector pieces carrying values, combined by salal's CSS mask
// with partial coverage (docs/masks.md). Nothing is rendered to a texture, and nothing drawn is read
// by the sim.

#include "CoverPieces.h"
#include "DrawnMovers.h"
#include "DrawnShadows.h"
#include "SeenFeather.h"
#include "WallView.h"
#include "globe/GroundPictures.h"

#include "world/camera/WorldCamera.h"
#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldPoint.h"

#include "assets/placement/DrawBound.h"
#include "assets/placement/RenderFrame.h"

#include <ecs/EntityID.h>
#include <vision/globe/SeenArea.h>

#include <core/Vec2i64.h>
#include <globe/SeenCells.h>
#include <globe/SpaceGrid.h>
#include <polygon/Polygon.h>

#include <cedar/graphics/Color.h>
#include <cedar/graphics/Rect.h>
#include <cedar/math/Types.h>
#include <cedar/primitives/InstanceData.h>
#include <cedar/vector/Types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <vector>

namespace ecs {
	class World;
	class PlayerVisibilitySystem;
} // namespace ecs

namespace worldview {

	// The colour of unseen ground.
	constexpr cedar::Color kUnseenColor{0.0F, 0.0F, 0.0F, 1.0F};

	// The most vertices one uploaded mesh holds: its indices are 16-bit.
	constexpr std::size_t kSeenMeshVertexLimit = 65535;

	// The cover's two fills, over the night shade (28, NightShade.h) and the enclosed shade (29,
	// RoomShadeRenderer.h), and under the debug overlays (the lowest, the terrain polygon overlay, is 40),
	// the drawing preview (898 and up), the selection indicator and move marker (100) and the placement
	// ghost (1000) that are drawn after it in the same flush.
	constexpr std::int32_t kCoverTintKey = 30;
	constexpr std::int32_t kCoverUnseenKey = 31;

	// How far each box of the draw bound is grown, in screen pixels: past a pixel the record's edge
	// crosses, and a thing's anti-aliased fringe.
	constexpr float kDrawBoundMarginPixels = 2.0F;

	// The record is uploaded in square blocks of this many of its cells a side, each in the frame at its middle. A block
	// holds whole every triangle that comes near it, so blocks lap and no slit opens between them.
	constexpr std::int32_t kSeenBlockCells = 8;

	// Triangles in order as meshes, each within kSeenMeshVertexLimit, in metres. A corner two triangles share is the same
	// float in every mesh, so the record has no cracks.
	std::vector<cedar::TessellatedMesh> seenMeshes(std::span<const geometry::globe::FlatTriangle> triangles);

	// What this frame can show, in the render frame, for drawing to cull against: with the cover drawn, the seen
	// boxes in view (PlayerVisibilitySystem::appendSeenBoxes), each grown by kDrawBoundMarginPixels, since
	// everything else is under the opaque fill; with reveal on, or no player visibility, everywhere.
	assets::DrawBound coverDrawBound(ecs::World& world, const assets::RenderFrame& frame);

	// How much farther off than a thing can show from seen ground its chunk is made, so that it is drawn by the time a colonist
	// has walked up to it.
	constexpr double kSeenLeadMeters = 60.0;

	// What the camera makes and draws ground by (player-visibility.md 3.9): whether seen ground lies within kSeenLeadMeters of
	// where anything in a box can show, its crowns included. Empty, for all ground, with reveal on or no player visibility.
	// Good for the frame.
	[[nodiscard]] globe::CanShow groundThatCanShow(ecs::World& world, float pixelsPerMeter);

	// The same before there is a world, for a landing that will be seen for so many metres round.
	[[nodiscard]] globe::CanShow groundThatCanShow(world::WorldPoint landing, float seenMeters, float pixelsPerMeter);

	// Whether the window the cover draws into holds what its partial masks need: 8 alpha and 24 depth
	// bits (salal docs/masks.md, "Targets a mask draws into"). Without them every masked fill draws
	// nothing, so the game says so at start rather than showing everything revealed. Needs a GL context.
	[[nodiscard]] bool coverTargetHoldsPartialMasks();

	// The most soft-body pieces built in one frame over every colonist in view, in whole rings, the
	// most turned first (7.3): a ring is let in while its last count fits what is left, and the first always is.
	constexpr std::size_t kDrawnShadowPiecesPerFrame = 8000;
	// What a frame of waiting counts for against a due ring's turn: ten frames rank as a whole cadence.
	constexpr double kDueTurnAFrame = 0.01;

	class VisibilityCoverRenderer {
	  public:
		// What the last frame drew: whether the cover was drawn, and how many bright and pending shapes.
		struct Layers {
			bool		drawn		   = false;
			std::size_t brightShapes   = 0;
			std::size_t pendingShapes  = 0;
		};

		// One colonist in view this frame: his bright shape, its rim sides, and his feather, in millimetres of `frame`,
		// his drawn shadows, and how far his eased rim moved since the last frame.
		struct ColonistCover {
			ecs::EntityID						 colonist = ecs::kInvalidEntity;
			world::Frame						 frame;
			const geometry::Ring*				 bright = nullptr;
			std::span<const cedar::Vec2>		 brightOnScreen; // as the frame drew it
			const std::vector<geometry::Ring>*	 bodies = nullptr; // the solid things he sees, lit whole (DrawnShape::bodies)
			const std::vector<bool>*			 rim = nullptr;	 // one a side of `bright`
			std::size_t							 rimSides = 0;
			const std::vector<ValueTriangle>*	 feather = nullptr;
			const DrawnShadows*					 shadows = nullptr;
			// The feather and bands in `frame`, and the soft triangles, a mesh set a ring, each in a frame of its own, as uploaded.
			const std::vector<cedar::InstancedMeshHandle>*										 followMeshes = nullptr;
			const std::array<std::vector<cedar::InstancedMeshHandle>, DrawnShadows::kSoftRings>* softMeshes = nullptr;
			const std::array<world::Frame, DrawnShadows::kSoftRings>*							 softFrames = nullptr;
			std::int64_t																		 rimMovedMm = 0; // the most any side of the eased rim moved since the last frame
		};

		// What the frame did, for the cover's state view (sight-softening.md 12).
		struct Counts {
			std::size_t colonists		= 0;
			std::size_t featherPieces	= 0; // pieces drawn this frame, by kind
			std::size_t softBodies		= 0;
			std::size_t shadowEdges		= 0;
			std::size_t softPieces		= 0;
			std::size_t bandPieces		= 0;
			std::size_t featherRebuilds = 0; // colonists whose feather or bands were built this frame
			std::size_t bandRebuilds	= 0;
			std::size_t wallReadings	= 0; // places beside walls whose darkness was worked out this frame, over every colonist
			std::size_t wallPieces		= 0; // built this frame
			std::size_t wallRuns		= 0; // graphs of walls taken apart anew this frame (standingRun)
			std::size_t softRingsBuilt	= 0; // colonists' rings of soft bodies built this frame
			std::size_t softRingsDue	= 0; // rings due, built or carried over
			std::size_t softBodiesBuilt = 0; // soft bodies those rings built
			std::uint64_t softOldestDueFrames = 0; // how many frames the longest due ring has waited
			double		  softMostTurnDegrees = 0.0; // how far past its cadence the most turned ring left due has turned, in degrees
			std::size_t softPiecesBuilt = 0; // of which soft bodies' pieces, against kDrawnShadowPiecesPerFrame
			std::size_t piecesBuilt		= 0; // pieces built this frame
			std::size_t meshUploads		= 0; // meshes uploaded this frame
			std::size_t tintElements	= 0; // elements of the tint's mask
			std::size_t unseenElements	= 0;
			double		buildMicroseconds	= 0.0; // building every colonist's feather and drawn shadows, and uploading them
			double		uploadMicroseconds	= 0.0; // of which uploading
			double		brightMicroseconds	= 0.0; // of which asking for each bright shape (PlayerVisibilitySystem::drawnVisible)
			double		seenMicroseconds	= 0.0; // the seen feather's cells and pending cuts
			double		composeMicroseconds = 0.0; // the masks, from the pieces to the two draws
		};

		// How the last frame's tint was composed (7.5): one group a colonist in view, each darkened in, and
		// every piece in it lightened in and clipped to its colonist's bright shape; and over them all what is drawn of the
		// walls the colonists see, in place of what is under it.
		struct TintShape {
			std::size_t groups						   = 0;
			std::size_t bodies						   = 0; // the solid things lit whole
			std::size_t walls						   = 0;
			bool		everyGroupDarkens			   = true;
			bool		everyPieceInsideItsBrightShape = true;
		};

		// Brings the uploaded record up to date in view where it has changed, builds the frame's pieces and
		// draws the two fills. Nothing is drawn or uploaded while the player visibility system is revealed.
		// Each colonist's sight is drawn round where `movers` has him drawn; what he has seen is the simulation's.
		// `frameSeconds` is the time since the last frame, and `wallLook` how the walls are drawn.
		void render(
			ecs::World&				  world,
			const DrawnMovers&		  movers,
			const world::WorldCamera& camera,
			int						  viewportWidth,
			int						  viewportHeight,
			float					  pixelsPerMeter,
			float					  frameSeconds,
			WallLook				  wallLook
		);

		// The last frame's layers, colonists, and counts.
		[[nodiscard]] const Layers&						layers() const { return frameLayers; }
		[[nodiscard]] const std::vector<ColonistCover>& colonists() const { return frameColonists; }
		[[nodiscard]] const Counts&						counts() const { return frameCounts; }
		[[nodiscard]] const TintShape&					tintShape() const { return frameTint; }
		[[nodiscard]] const SeenFeather&				seenFeather() const { return feather; }
		// How many of the record's blocks have been uploaded so far.
		[[nodiscard]] std::uint64_t uploads() const { return uploadCount; }

	  private:
		// What the cover keeps of a colonist while he lives, in view or not: his drawn shadows, his
		// bright shape and feather (on a leg, once the ease has ended, they move with him unchanged), and
		// their meshes, each uploaded again only when its pieces change.
		struct ColonistState {
			DrawnShadows			  shadows;
			world::WorldPoint		  lastStanding;
			std::uint64_t			  lastDrawnFrame = 0;
			bool					  hasOffsets = false;
			std::vector<std::int64_t> lastOffsets;
			geometry::Ring			  bright;
			std::vector<geometry::Ring> bodies;
			geometry::Ring			  brightAtBuild; // in the frame his shadows are worked in
			std::vector<bool>		  rim;
			bool					  featherBuilt = false;
			std::int64_t			  featherWidthMm = 0;
			std::vector<ValueTriangle> featherPieces;
			std::vector<construction::SegmentId> walls; // DrawnShape::walls
			std::uint64_t				  wallsRevision = 0;
			std::vector<double>			  wallDarkness; // at each reading, 1 at those of walls he sees nothing of
			std::uint64_t				  wallDarknessOf = 0; // seenWallsMade when they were read
			std::vector<cedar::InstancedMeshHandle>										  followMeshes; // his feather and bands
			std::array<std::vector<cedar::InstancedMeshHandle>, DrawnShadows::kSoftRings> softMeshes;
			std::array<world::Frame, DrawnShadows::kSoftRings>							  softFrames;
		};
		// One colonist in view, between the frame's passes.
		struct InView {
			ecs::EntityID	  entity = ecs::kInvalidEntity;
			ColonistState*	  state = nullptr;
			world::WorldPoint standing;
			bool			  featherChanged = false;
			bool			  hasBodies = false;
			bool			  wallsChanged = false;
			bool			  moved = false;
		};
		// A structure's built walls as drawn, a run a graph.
		struct StandingStructure {
			construction::StructureId id = construction::kInvalidStructure;
			world::Frame			  frame;
			std::vector<StandingRun>  runs;
		};
		// What is drawn of the walls any colonist in view sees, each wall once, over every colonist's part of the tint.
		struct SeenWalls {
			std::vector<construction::SegmentId>	walls;	   // ascending
			std::uint64_t							version = 0; // of the construction world
			std::vector<StandingStructure>			structures; // of `version` and `look`, each made once a wall of it is seen
			std::vector<SeenRun>					runs;	   // of the structures, with their covers so far
			std::vector<ecs::EntityID>				colonists; // by whose sight `darkness` is
			std::vector<double>						darkness;  // at each reading, as last drawn
			world::WorldPoint						place;	   // on the first of them
			world::Frame							frame;	   // at it
			StandingWalls							standing;
			std::vector<construction::OpeningId>	openDoors; // of `standing`'s doors, those that show open, as last drawn
			std::uint64_t							doorsRevision = 0; // PlayerVisibilitySystem::doorsSeenRevision when they were read
			WallLook								look = WallLook::ShortWalls;
			glm::dvec2								lift{0.0}; // as last drawn
			std::vector<cedar::InstancedMeshHandle> meshes;
		};
		struct DueBody {
			DrawnShadows::Due due;
			std::size_t		  colonist = 0; // into the frame's colonists in view
		};

		struct RecordBlock {
			world::Frame							frame;
			geometry::globe::SpaceBox				box{}; // what its triangles were taken from
			std::vector<cedar::InstancedMeshHandle> meshes;
			bool									built = false;
			std::uint64_t							frameNumber = 0;
		};

		void updateWalls(
			ecs::World& world, const ecs::PlayerVisibilitySystem& visibility, const world::GroundTurn& ground, double featherMm, WallLook wallLook
		);
		void updateBlocks(const vision::globe::SeenArea& seen);
		void retire(std::vector<cedar::InstancedMeshHandle>& uploaded);
		void uploadPieces(std::span<const ValueTriangle> pieces, std::vector<cedar::InstancedMeshHandle>& into);
		void gather(
			ecs::World&						   world,
			const DrawnMovers&				   movers,
			ecs::PlayerVisibilitySystem&	   visibility,
			const world::WorldCamera&		   camera,
			int								   viewportWidth,
			int								   viewportHeight,
			float							   pixelsPerMeter,
			float							   frameSeconds,
			WallLook						   wallLook
		);

		std::map<geometry::globe::SeenCell, RecordBlock>   blocks; // by a cell's name, in blocks
		std::uint64_t									   uploadCount = 0;
		std::uint64_t									   frameNumber = 0;
		Layers											   frameLayers;
		std::vector<ColonistCover>						   frameColonists;
		Counts											   frameCounts;
		TintShape										   frameTint;
		std::map<ecs::EntityID, ColonistState>			   states;
		SeenFeather										   feather;
		SeenWalls										   seenWalls;
		std::uint64_t									   seenWallsMade = 0; // how many times
		std::vector<geometry::globe::FlatTriangle>		   triangles;
		std::vector<geometry::globe::SpaceBox>			   changed;
		// Replaced meshes, by the frame they were replaced, until the GPU is surely done with them.
		std::deque<std::pair<std::uint64_t, std::vector<cedar::InstancedMeshHandle>>> retired;
		// Reused each frame.
		std::vector<InView>					inView;
		std::vector<construction::SegmentId> wallScratch;
		std::vector<construction::OpeningId> doorScratch;
		std::vector<double>					darknessScratch;
		std::vector<DrawnShadows::Due>		dueOfOne;
		std::vector<DueBody>				due;
		std::vector<ValueTriangle>			pieceScratch;
		std::vector<DirectedEdge>			edgeScratch;
		std::vector<cedar::Vec2>		screenPoints;
	};

} // namespace worldview
