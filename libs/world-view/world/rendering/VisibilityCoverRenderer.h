#pragma once

// The player visibility cover (player-visibility.md 3.4, sight-softening.md 7): two masked fills over
// the view after the world is drawn. The tint darkens everything out of every player colonist's sight;
// the unseen fill, opaque over it, hides everything outside the seen record and its pending shapes.
// Both edges fade inside the brighter area, and each colonist's soft bodies and opaque shadow edges
// draw their triangles, bands, and fins: vector pieces carrying values, combined by salal's CSS mask
// with partial coverage (docs/masks.md). Nothing is rendered to a texture, and nothing drawn is read
// by the sim.

#include "DrawnShadows.h"
#include "SeenFeather.h"

#include "world/camera/WorldCamera.h"
#include "world/chunk/ChunkCoordinate.h"

#include "assets/placement/DrawBound.h"
#include "assets/placement/RenderFrame.h"

#include <ecs/EntityID.h>
#include <vision/SeenArea.h>

#include <core/Vec2i64.h>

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
#include <optional>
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

	// How far the camera may move from the record's anchor, on either axis, before the record is uploaded again about
	// the camera's cell: float metres hold a tenth of a millimetre this close.
	constexpr std::int64_t kSeenMeshReanchorMm = 4 * vision::kSeenBoxCellMm;

	// The committed record's triangles in order as meshes, each within kSeenMeshVertexLimit, all in metres from the one
	// `anchor` (sight's millimetres), so a corner two triangles share rounds to the same float in every mesh and the
	// record has no cracks. Each triangle is read near the anchor from its first corner.
	std::vector<cedar::TessellatedMesh> seenMeshes(const std::vector<vision::SeenArea::Triangle>& triangles, const geometry::Vec2i64& anchor);

	// The same record cut at the chunks' borders, for ground whose chunks each stand turned by their own: a piece a chunk,
	// in metres from the chunk's corner. Two pieces lap by twice kSeenPieceLapMm, so no slit opens between them.
	struct SeenPiece {
		geometry::Vec2i64					corner; // sight's millimetres, in the sheet's first copy
		std::vector<cedar::TessellatedMesh> meshes;
	};
	std::vector<SeenPiece> seenPieces(const std::vector<vision::SeenArea::Triangle>& triangles);

	// How far a chunk's part of the cover reaches past its border: over any slit rounding opens, and under a pixel at the
	// zooms where two chunks' turns part them by one.
	constexpr std::int64_t kSeenPieceLapMm = 50;

	// What this frame can show, in the render frame, for drawing to cull against: with the cover drawn, the seen
	// boxes in view (PlayerVisibilitySystem::appendSeenBoxes), each grown by kDrawBoundMarginPixels, since
	// everything else is under the opaque fill; with reveal on, or no player visibility, everywhere.
	assets::DrawBound coverDrawBound(ecs::World& world, const assets::RenderFrame& frame);

	// kDrawBoundMarginPixels in world meters at the camera's zoom.
	[[nodiscard]] float drawBoundMarginMeters(const world::WorldCamera& camera, float pixelsPerMeter);

	// Whether the camera's View hold takes the chunk at `coord` (ChunkManager::setCameraLoads, player-visibility.md 3.9),
	// so whether it is in view (ChunkManager::viewChunks): whether the draw bound
	// could ever hold anything of it, so whether seen ground lies within the chunk's square grown by the
	// reach the draw side culls with (entityCullMarginMeters of the registry's reach) and the draw
	// margin. A chunk with no seen ground of its own loads when its crowns can overhang seen ground
	// next door. Every chunk with reveal on, or no player visibility.
	[[nodiscard]] bool cameraLoadsChunk(ecs::World& world, const world::WorldCamera& camera, float pixelsPerMeter, world::ChunkCoordinate coord);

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

		// One colonist in view this frame: his bright shape and its rim sides, his feather (in world
		// millimetres less `featherAnchor`, where he stands) and drawn shadows, and how far his eased rim
		// moved since the last frame.
		struct ColonistCover {
			ecs::EntityID						 colonist = ecs::kInvalidEntity;
			const std::vector<geometry::Vec2i64>* bright  = nullptr;
			std::span<const cedar::Vec2>		 brightOnScreen;	 // as the frame drew it
			const std::vector<bool>*			 rim	  = nullptr; // one a side of `bright`
			std::size_t							 rimSides = 0;
			geometry::Vec2i64					 featherAnchor{0, 0};
			const std::vector<ValueTriangle>*	 feather = nullptr;
			const DrawnShadows*					 shadows = nullptr;
			// The feather and bands, about featherAnchor, and the soft triangles, a mesh set a ring, each about its anchor, as uploaded.
			const std::vector<cedar::InstancedMeshHandle>* followMeshes = nullptr;
			const std::array<std::vector<cedar::InstancedMeshHandle>, DrawnShadows::kSoftRings>* softMeshes  = nullptr;
			const std::array<geometry::Vec2i64, DrawnShadows::kSoftRings>*						  softAnchors = nullptr;
			std::int64_t									 rimMovedMm = 0; // the most any side of the eased rim moved since the last frame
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
		// every piece in it lightened in and clipped to its colonist's bright shape.
		struct TintShape {
			std::size_t groups						   = 0;
			bool		everyGroupDarkens			   = true;
			bool		everyPieceInsideItsBrightShape = true;
		};

		// Brings the uploaded record up to date when its epoch has moved, builds the frame's pieces and
		// draws the two fills. Nothing is drawn or uploaded while the player visibility system is revealed.
		// `frameSeconds` is the time since the last frame.
		void render(ecs::World& world, const world::WorldCamera& camera, int viewportWidth, int viewportHeight, float pixelsPerMeter, float frameSeconds);

		// The last frame's layers, colonists, and counts.
		[[nodiscard]] const Layers&						layers() const { return frameLayers; }
		[[nodiscard]] const std::vector<ColonistCover>& colonists() const { return frameColonists; }
		[[nodiscard]] const Counts&						counts() const { return frameCounts; }
		[[nodiscard]] const TintShape&					tintShape() const { return frameTint; }
		[[nodiscard]] const SeenFeather&				seenFeather() const { return feather; }
		// The record's meshes as uploaded, and how many times the record has been uploaded.
		[[nodiscard]] std::size_t	meshCount() const { return meshes.size(); }
		// Where every uploaded mesh of the record is measured from, on ground that has the view's turn everywhere.
		[[nodiscard]] const geometry::Vec2i64& meshAnchor() const { return uploadedAnchor; }
		[[nodiscard]] std::uint64_t uploads() const { return uploadCount; }

	  private:
		// What the cover keeps of a colonist while he lives, in view or not: his drawn shadows, his
		// bright shape and feather as built about where he stands (on a leg, once the ease has ended, it
		// moves with him unchanged), and their meshes, each uploaded again only when its pieces change.
		struct ColonistState {
			DrawnShadows							   shadows;
			bool									   placed = false;
			geometry::Vec2i64						   lastStanding{0, 0};
			bool									   hasOffsets = false;
			std::vector<std::int64_t>				   lastOffsets;
			std::vector<geometry::Vec2i64>			   bright;
			std::vector<geometry::Vec2i64>			   brightAtBuild; // the bright shape in his build's copy, which his shadows are worked in
			std::vector<bool>						   rim;
			bool									   featherBuilt	  = false;
			std::int64_t							   featherWidthMm = 0;
			std::vector<geometry::Vec2i64>			   featherShape; // the bright outline less where he stands
			std::vector<bool>						   featherRim;
			std::vector<ValueTriangle>				   featherPieces;
			std::vector<cedar::InstancedMeshHandle> followMeshes; // his feather and bands, about where he stands
			std::array<std::vector<cedar::InstancedMeshHandle>, DrawnShadows::kSoftRings> softMeshes;
			std::array<geometry::Vec2i64, DrawnShadows::kSoftRings>						  softAnchors{};
		};
		// One colonist in view, between the frame's passes.
		struct InView {
			ecs::EntityID								  entity = ecs::kInvalidEntity;
			ColonistState*								  state	 = nullptr;
			geometry::Vec2i64							  standing{0, 0};
			geometry::Vec2i64							  standingAtBuild{0, 0}; // where he stands, in his build's copy
			bool										  featherChanged = false;
			bool										  hasBodies		 = false;
		};
		struct DueBody {
			DrawnShadows::Due due;
			std::size_t		  colonist = 0; // into the frame's colonists in view
		};

		// An uploaded mesh of the record, and where it is measured from: the one anchor, or its own chunk's corner.
		struct RecordMesh {
			cedar::InstancedMeshHandle handle;
			geometry::Vec2i64		   anchor{0, 0};
		};

		void upload(const vision::SeenArea& seen, const geometry::Vec2i64& anchor, bool byChunk);
		void retire(std::vector<cedar::InstancedMeshHandle>& uploaded);
		void uploadPieces(std::span<const ValueTriangle> pieces, glm::dvec2 anchorMm, std::vector<cedar::InstancedMeshHandle>& into);
		void gather(
			ecs::World&						   world,
			ecs::PlayerVisibilitySystem&	   visibility,
			const world::WorldCamera&		   camera,
			int								   viewportWidth,
			int								   viewportHeight,
			float							   pixelsPerMeter,
			float							   frameSeconds
		);

		std::vector<RecordMesh>							   meshes;
		geometry::Vec2i64								   uploadedAnchor{0, 0};
		bool											   uploadedByChunk = false;
		std::optional<std::uint64_t>					   uploadedEpoch;
		std::uint64_t									   uploadCount = 0;
		std::uint64_t									   frameNumber = 0;
		Layers											   frameLayers;
		std::vector<ColonistCover>						   frameColonists;
		Counts											   frameCounts;
		TintShape										   frameTint;
		std::map<ecs::EntityID, ColonistState>			   states;
		SeenFeather										   feather;
		std::vector<vision::SeenArea::Triangle>			   triangles;
		std::vector<vision::SeenArea::Box>				   changed;
		// Replaced meshes, by the frame they were replaced, until the GPU is surely done with them.
		std::deque<std::pair<std::uint64_t, std::vector<cedar::InstancedMeshHandle>>> retired;
		// Reused each frame.
		std::vector<InView>					inView;
		std::vector<DrawnShadows::Due>		dueOfOne;
		std::vector<DueBody>				due;
		std::vector<ValueTriangle>			pieceScratch;
		std::vector<geometry::Vec2i64>		shapeScratch;
		std::vector<DirectedEdge>			edgeScratch;
		std::vector<cedar::Vec2>		screenPoints;
	};

} // namespace worldview
