#pragma once

#include "../ecs/EntityID.h"

#include <boolean/RingBoolean.h>
#include <core/Vec2i64.h>
#include <polygon/Region.h>

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Topology store for construction foundations and walls: the source of truth
// for structure geometry, independent of ECS and rendering (building-
// construction D4). Every piece belongs to a structure, which keeps one frame for its whole life, and committed
// geometry is whole millimetres in that frame (D1, world-coordinates.md section 5). Its corners are handed out as
// places too, each made from its millimetres once, when they are set. The editor's
// float-meter previews quantize on commit. Foundations are Epic C; the wall
// topology (vertices/segments/openings of D4) is Epic D phase 1, built here. The
// rooms table (D6) stays derived elsewhere.
//
// Invariant boundary. ConstructionWorld enforces only the STRUCTURAL/TOPOLOGY
// invariants downstream consumers (face extraction, nav rasterization, band
// generation, rendering) depend on:
//   Foundations: each ring is simple and has non-degenerate area, the outer counter-clockwise and the holes
//     clockwise, every hole clear inside the outer ring and of the others, and no two foundations overlap in
//     their interiors. One can stand in another's hole.
//   Walls: no zero-length segment, no X-crossing (two segment interiors
//     properly crossing), valid vertex references, and a T-junction (an
//     endpoint landing on another segment's interior) is pre-split into two
//     incident segments so the graph stays planar with shared vertices only.
// The editor-facing constraint primitives (min corner angle, vertex spacing,
// edge clearance, min/max area for foundations; min segment length, min junction
// angle, wall clearance, host-foundation containment for walls) are
// draw-time UX checks the ConstructionValidator owns (D11); they are
// deliberately NOT run here, so a programmatic or out-of-editor caller can still
// commit any topologically valid geometry. Per D4 this store rejects invalid
// input and never repairs it.

namespace construction {

	using FoundationId = std::uint64_t;
	using StructureId = std::uint64_t;

	constexpr FoundationId kInvalidFoundation = 0;
	constexpr StructureId  kInvalidStructure = 0;

	// How far off another foundation's outline a vertex still touches it: a snapped
	// edge on a diagonal lands up to about 1 mm off the exact line after quantising,
	// and a floor moved into another structure's frame is rounded again. One number
	// for the placement validator, the merge, and the floor groups (walls-with-height 17.4).
	constexpr std::int64_t kFoundationTouchToleranceMm = 4;

	// How far a corner strays for the rounding of a merge, or of a move into another frame.
	constexpr std::int64_t kRoundingMm = 2;

	// The widest gap or overlap between a floor drawn and the one beside it that is closed for the player
	// (ConstructionWorld::fitted): 10 m along a floor turned 0.3 degrees from it, more than two begun a
	// structure's reach apart are turned by until near the poles.
	constexpr std::int64_t kFloorGapClosedMm = 50;

	// Lifecycle state kept minimal on purpose. The intermediate gameplay states
	// from the design spec (clearing footprint, delivering materials, under
	// construction) are progress on the ECS mirror entity, not topology, so they
	// do not belong here; topology only distinguishes a not-yet-built blueprint
	// from a finished structure (D4: graph answers "what is connected", ECS
	// answers "what state is this in").
	enum class FoundationState {
		Blueprint,
		Built,
	};

	// POD record, serialization-friendly (D4). `ringMillimeters` is its outline in its structure's frame, CCW and
	// kept simple/non-degenerate by ConstructionWorld's invariants, and `holesMillimeters` the open ground it closes
	// round, CW; `ring` and `holes` are the same corners as places. `entity` is
	// the ECS mirror handle, set by the caller via setEntity once the gameplay
	// entity is spawned; kInvalidEntity until then. `mergeTarget` marks a pending
	// extension (an Add drawn onto a Built foundation): the built foundation it
	// merges into once it is itself Built. kInvalidFoundation for an ordinary one.
	// `floorDirection` is the way its boards run (walls-with-height 17.3), in
	// millimetres, folded so that x > 0, or x == 0 and y > 0. Stored because a merge
	// and a cut leave no trace of the outline it was taken from: commitFoundation
	// takes it from the ring, reshapeFoundation retakes it on a Blueprint that is
	// not a pending extension, commitExtension copies the target's, and removeFoundation
	// retakes it for an extension left without its target. floorGroups copies it for the
	// drawing; nothing else reads it.
	struct Foundation {
		FoundationId	  id = kInvalidFoundation;
		StructureId		  structure = kInvalidStructure;
		geometry::Ring	  ringMillimeters;
		world::PointRing  ring;
		std::vector<geometry::Ring>	  holesMillimeters;
		std::vector<world::PointRing> holes;
		std::string		  material;
		FoundationState	  state = FoundationState::Blueprint;
		ecs::EntityID	  entity = ecs::kInvalidEntity;
		FoundationId	  mergeTarget = kInvalidFoundation;
		geometry::Vec2i64 floorDirection{1, 0};
		// version() when it was committed, so newer placements rank first for common
		// lengths (D12). Edits in place and a merge keep it; an extension gets its own.
		std::uint64_t placementOrder = 0;

		[[nodiscard]] geometry::RegionRings region() const { return {ringMillimeters, holesMillimeters}; }
	};

	// Outcome of a commit or edit. Mirrors geometry's reject-don't-repair model:
	// structural rejections map to the Structural* values, boolean-op rejections
	// pass geometry::BooleanStatus through verbatim so callers get the precise
	// reason (pinch, disjoint).
	enum class CommitStatus {
		Ok,
		TooFewVertices,	   // ring has fewer than 3 vertices
		NotSimple,		   // ring self-intersects (geometry::isSimple failed)
		DegenerateArea,	   // zero signed area
		HoleMisplaced,	   // a hole outside the outer ring, or one that meets it or another hole
		OverlapsExisting,  // interior overlaps an already-committed foundation
		UnknownFoundation, // edit referenced an id not in the store
		TargetNotBuilt,	   // extension or removal: the target is still a blueprint (edit it in place instead)
		ExtensionPending,  // extension or removal: the target already has an unmerged extension
		RemovalPending,	   // extension or removal: the target already has a part waiting to be removed
		UnknownRemoval,	   // the removal id is not in the store
		// Union failures, forwarded from geometry::BooleanStatus:
		BooleanInvalidInput,
		BooleanDisjoint,
		BooleanPinchVertex,
		NoOneOutline,	   // with the floors of its material it touches, it would meet itself at a corner
		StructureTooLarge, // past a structure's reach (StructureFrame.h), of the one it is part of or one of its own, or with what it touches
	};

	struct CommitResult {
		CommitStatus status = CommitStatus::TooFewVertices;
		FoundationId id = kInvalidFoundation; // valid only when status == Ok

		bool ok() const { return status == CommitStatus::Ok; }
	};

	// --- Wall topology (D4) -------------------------------------------------
	//
	// The wall graph: vertices (junctions and endpoints), segments (the unit of
	// selection and demolition), and openings (doors/windows, modeled now so
	// T-junction splits re-attach them; the opening creation tool is Epic F).
	// Separate id spaces, 0 == invalid in each, allocated from counters parallel
	// to FoundationId. FoundationState is reused for the Blueprint/Built mirror:
	// a wall, like a foundation, only distinguishes a not-yet-built blueprint
	// from a finished structure; richer gameplay states live on the ECS entity.

	using VertexId = std::uint64_t;
	using SegmentId = std::uint64_t;
	using OpeningId = std::uint64_t;

	constexpr VertexId	kInvalidVertex = 0;
	constexpr SegmentId kInvalidSegment = 0;
	constexpr OpeningId kInvalidOpening = 0;

	// --- Floor removal (a cut on a built foundation) -------------------------
	//
	// A pending order to take a part of a built foundation's floor off. The foundation keeps its
	// whole outline, and hosts its walls, until the order's work is done; then its outline becomes
	// `outline`. Its own id space, so it is never a second foundation over the target's ground.

	using RemovalId = std::uint64_t;

	constexpr RemovalId kInvalidRemoval = 0;

	struct FloorRemoval {
		RemovalId	   id = kInvalidRemoval;
		FoundationId   target = kInvalidFoundation;
		StructureId	   structure = kInvalidStructure;
		geometry::Ring pieceMillimeters;   // the part taken off, CCW, in its structure's frame
		geometry::Ring outlineMillimeters; // the target's outline once it is gone, CCW, the same
		std::vector<geometry::Ring> pieceHolesMillimeters; // the holes of both, CW
		std::vector<geometry::Ring> outlineHolesMillimeters;
		world::PointRing piece; // all of them as places
		world::PointRing outline;
		std::vector<world::PointRing> pieceHoles;
		std::vector<world::PointRing> outlineHoles;
		ecs::EntityID  entity = ecs::kInvalidEntity;
		// The built walls and openings this order put a demolition order on, and only those: cancelling it
		// withdraws their orders where no work has started, and leaves one the player gave alone.
		std::vector<SegmentId> wallsOrderedDown;
		std::vector<OpeningId> openingsOrderedDown;

		[[nodiscard]] geometry::RegionRings pieceRegion() const { return {pieceMillimeters, pieceHolesMillimeters}; }
		[[nodiscard]] geometry::RegionRings outlineRegion() const { return {outlineMillimeters, outlineHolesMillimeters}; }
	};

	struct RemovalCommitResult {
		CommitStatus status = CommitStatus::UnknownFoundation;
		RemovalId	 id = kInvalidRemoval; // valid only when status == Ok

		bool ok() const { return status == CommitStatus::Ok; }
	};

	// A graph node. `segments` is the adjacency list (every segment incident to
	// this vertex); its size is the vertex degree. A structure's vertices are merged by exact
	// position, so two of its segments meeting at a point share one Vertex.
	struct Vertex {
		VertexId			   id = kInvalidVertex;
		StructureId			   structure = kInvalidStructure;
		geometry::Vec2i64	   millimeters; // in its structure's frame
		world::WorldPoint	   point;		// the same as a place
		std::vector<SegmentId> segments; // incident segment ids, insertion order
		// A merge of two floors joined walls here (mergeTouching): two that run straight on from one another are one wall as
		// soon as both are built.
		bool madeByMerge = false;
		// The corner of its foundation that walls here stood flush at before a merge changed it: a pinch closed there stays so.
		std::optional<world::WorldPoint> formerCorner;
	};

	// A wall span between two vertices. `material` and `thicknessPreset` are
	// config NAMES resolved against the construction config elsewhere (band
	// thickness, work factor, fill pattern); the topology stores the strings and
	// stays config-agnostic. `hostFoundation` is the single foundation that
	// contains the segment's full-thickness footprint (D4/design: no co-owned
	// walls); the editor picks it, the store records it. `entity` is the ECS
	// mirror handle, kInvalidEntity until the caller spawns the gameplay entity.
	struct WallSegment {
		SegmentId		id = kInvalidSegment;
		StructureId		structure = kInvalidStructure;
		VertexId		v0 = kInvalidVertex;
		VertexId		v1 = kInvalidVertex;
		std::string		material;
		std::string		thicknessPreset;
		FoundationId	hostFoundation = kInvalidFoundation;
		FoundationState state = FoundationState::Blueprint;
		ecs::EntityID	entity = ecs::kInvalidEntity;
		// The placement order its commitSegment caller passed: version() read once before
		// a drawn chain's first segment, so segments sharing a value are one chain for
		// common lengths (D12). The halves of a T-junction split keep the split segment's.
		std::uint64_t placementOrder = 0;
		// The ECS mirror of the segment this one was split from, so the caller can give the pieces their
		// shares of its progress; cleared when the caller sets this segment's own entity. Pieces of a piece
		// split again in the same commit name the first segment's.
		ecs::EntityID splitFrom = ecs::kInvalidEntity;
		// The ends of the straight wall this segment was drawn as, in its structure's frame, copied to every piece a
		// split cuts it into.
		// A split point rests within the join tolerance of this line (WallJoin.h), so every vertex along a wall
		// stays that close to the wall as drawn, however many walls join it.
		geometry::Vec2i64 lineStart;
		geometry::Vec2i64 lineEnd;
		// Put in by a merge to join two walls, so it is built as soon as both stand (mergeTouching).
		bool madeByMerge = false;
	};

	// A finished wall, the only kind nav cuts doors in and an opening is built on.
	[[nodiscard]] inline bool isBuilt(const WallSegment& wall) {
		return wall.state == FoundationState::Built;
	}

	// What the player has a door do (doors.md 2). A window keeps Ordinary, which says nothing of it.
	enum class DoorSetting : std::uint8_t {
		Ordinary,	  // opens for whoever goes through it
		AlwaysOpen,
		LockedClosed,
	};

	// A door or window attached to a segment at parameter `t` in [0,1] measured
	// from the segment's v0 toward v1. Attachment is by id + parameter, not
	// position, so it survives a T-junction split (the split re-maps t into the
	// half it falls in). Full opening creation/validation is Epic F; this record
	// plus the split re-attach are all that is built now. `thicknessPreset` is the
	// opening's own thickness, a config NAME resolved against the registry's opening
	// thickness presets as a segment's is against its material's.
	struct Opening {
		OpeningId		id = kInvalidOpening;
		SegmentId		segment = kInvalidSegment;
		float			t = 0.0F;
		std::string		type;
		std::string		material;
		std::string		thicknessPreset;
		FoundationState state = FoundationState::Blueprint;
		ecs::EntityID	entity = ecs::kInvalidEntity;
		DoorSetting		setting = DoorSetting::Ordinary;
	};

	// Why a segment commit was rejected. Ok carries the new id. The two topology
	// rejections mirror the foundation reject-don't-repair model.
	enum class SegmentStatus {
		Ok,
		ZeroLength,	 // a == b after quantization
		Duplicate,	 // an existing segment already joins these two vertices
		XCrossing,	 // interior would properly cross an existing segment interior
		UnknownHost, // hostFoundation id is not in the store
		StructureTooLarge, // past a structure's reach (StructureFrame.h), of the one it is part of or one of its own
	};

	struct SegmentCommitResult {
		SegmentStatus status = SegmentStatus::ZeroLength;
		SegmentId	  id = kInvalidSegment; // first created chain segment; valid only when status == Ok

		// Every segment id created by this commit: the new chain segment(s) AND the
		// two halves of any existing segment a T-junction split (the old segment's
		// id is gone, its ECS entity orphaned). The caller must spawn/reconcile a
		// blueprint entity for EACH of these, sized to that segment's own length --
		// a single commit can create several segments (a span drawn through an
		// existing vertex, a T-junction onto a segment interior). `id` is
		// createdSegments.front() (or kInvalidSegment when none / on rejection).
		std::vector<SegmentId> createdSegments;

		bool ok() const { return status == SegmentStatus::Ok; }
	};

	// Built floors that touch, made one (ConstructionWorld::mergeTouching).
	struct FloorMerge {
		FoundationId  into = kInvalidFoundation;		// the older, or the target of an extension
		FoundationId  from = kInvalidFoundation;		// gone from the store
		ecs::EntityID intoEntity = ecs::kInvalidEntity;
		ecs::EntityID fromEntity = ecs::kInvalidEntity; // the caller's to add to `intoEntity` and despawn
		bool		  extension = false;
	};

	// What one wall's ECS mirror hands to another's, its wall gone from the store.
	struct WallHandover {
		enum class Reason : std::uint8_t {
			RunsOn,		// the two are one wall now
			SideBySide, // it stood against the other's side along the line where two floors met
		};
		Reason			  reason = Reason::RunsOn;
		ecs::EntityID	  from = ecs::kInvalidEntity;
		ecs::EntityID	  into = ecs::kInvalidEntity;
		double			  share = 1.0; // of what `from` holds when its turn in the list comes
		bool			  fromBuilt = false;
		bool			  intoBuilt = false;
		world::WorldPoint middle; // of the wall gone
	};

	// What mergeTouching changed, for the caller's entities and selection. A wall left with no entity is a piece of a split
	// one, as after commitSegment, or one of `links`, short pieces the merge put in, which nobody drew or paid for.
	struct Merged {
		std::vector<FloorMerge>						 floors;		// in order
		std::vector<WallHandover>					 handovers;		// in order
		std::vector<SegmentId>						 links;
		std::vector<SegmentId>						 finished;		// short planned pieces that stand now, between two walls that do
		std::vector<std::pair<SegmentId, SegmentId>> replacedWalls; // each gone, with the one standing at its middle now
		// Floors that touch and stay two, since something on them would be lost (MergeCheck.h) or they have no one outline
		// without a floor not built yet. Of all built, the tools place none such.
		std::vector<std::pair<FoundationId, FoundationId>> keptApart;

		[[nodiscard]] bool empty() const { return floors.empty() && replacedWalls.empty() && finished.empty(); }
	};

	// What the store doesn't know of its pieces' sites: which have a demolition order, and how far a wall not built yet has
	// come, from 0 to 1.
	struct SiteStates {
		std::function<bool(const Foundation&)>	  floorOrderedDown = [](const Foundation&) { return false; };
		std::function<bool(const WallSegment&)>	  wallOrderedDown = [](const WallSegment&) { return false; };
		std::function<double(const WallSegment&)> wallProgress = [](const WallSegment&) { return 0.0; };
	};

	// What a floor would be with every floor it touches of its own material, once all of them are built.
	struct JoinedOutline {
		geometry::RegionPolygon	  region;
		bool					  withOthers = false;
		bool					  noOneOutline = false; // it would meet itself at a corner, whatever else is built
		std::vector<FoundationId> others;				// the floors it takes in
	};

	// One structure and its pieces. An extension or a removal is in its target's, a wall in its foundation's, and any other
	// piece in the nearest within kStructureJoinMillimeters whose reach takes it, or in one begun for it (StructureFrame.h).
	// Two never touch: a floor drawn against both makes them the older one, the other's pieces moved into its frame, each
	// corner rounded once, and one that would take them past its reach is refused. Work over a structure reads in its
	// frame, which reaches every piece of it.
	struct StructureGroup {
		StructureId				  id = kInvalidStructure;
		world::Frame			  frame;
		std::vector<FoundationId> foundations; // ascending id
		std::vector<SegmentId>	  walls;	   // ascending id
		std::vector<RemovalId>	  removals;	   // ascending id

		[[nodiscard]] bool holdsFoundation(FoundationId id) const;
		[[nodiscard]] bool holdsWall(SegmentId id) const;
		[[nodiscard]] bool holdsRemoval(RemovalId id) const;
	};

	class ConstructionWorld {
	  public:
		// --- Construction ---------------------------------------------------

		// Every commit takes whole millimetres in a frame and stores them in its structure's. A tool that works in
		// frameAt() hands over the numbers that are stored; from any other frame each corner is rounded once, through its
		// place. The forms that take places read them in the frame at the first of them.

		// Commit a new foundation from a ring.
		// Validates structural invariants, normalizes winding to CCW, rejects on
		// any violation (including interior overlap with an existing foundation),
		// and on success allocates a stable id and stores the record.
		CommitResult commitFoundation(const world::Frame& frame, const geometry::Ring& ring, std::string material);
		CommitResult commitFoundation(const world::PointRing& ring, std::string material);

		// --- Editing (Modify / whole demolish) -----------------------------

		// Replace the foundation's outline and holes with `region`, re-validating the
		// structural invariants and overlap against every other foundation. They
		// are left unchanged when the replacement is rejected. The form that takes places leaves no hole.
		CommitStatus reshapeFoundation(FoundationId id, const world::Frame& frame, const geometry::RegionRings& region);
		CommitStatus reshapeFoundation(FoundationId id, const world::PointRing& ring);

		// An addition to a BUILT foundation: the added region becomes its own
		// blueprint foundation (an extension) that merges into `target` once built.
		// `ring` is the added region alone, sharing its stretch of outline exactly
		// with the target's ring, and takes the target's material.
		// Rejects an unknown or unbuilt target, a target that already has a pending
		// extension (one at a time, so merges never depend on order) or a pending
		// removal (its outline is frozen until the removal completes), a ring that
		// fails the structural invariants or overlaps another foundation, and a ring
		// whose union with the target has no one outline, so the later merge cannot
		// fail. The two can close round open ground, which is a hole once they are one. The extension is exempt from the overlap check
		// against its own target: they share edges, and the booleans round to 1 mm.
		CommitResult commitExtension(FoundationId target, const world::Frame& frame, const geometry::Ring& ring);
		CommitResult commitExtension(FoundationId target, const world::PointRing& ring);

		// Makes every two built floors that share a stretch of outline one: an extension and its target, and any two of one
		// material, whichever was drawn or built first. The older keeps its id, its boards, and its entity, and its ring
		// becomes the union. Walls that meet across the old line then share corners, two that run on in one line are one
		// wall, and of two side by side along it one is left. Doors and windows stay where they are on the ground. A floor
		// with a change pending on it (an extension, a removal, a demolition order) waits until that is over. Call it when
		// the version has moved; the version moves again only when something changed.
		Merged mergeTouching(const SiteStates& sites);

		// Whether the floors `about`, and those that touch them, become one with all their walls once every one of them is
		// built: what a drawing is held to before it is placed.
		[[nodiscard]] bool joinsWhole(const std::vector<FoundationId>& about) const;

		// `about` and the floors that touch any of them. The host of a wall with no floor is none.
		[[nodiscard]] std::set<FoundationId> partnersTouching(const std::vector<FoundationId>& about) const;

		// A store of `floors` alone with what stands on them, under the same ids.
		[[nodiscard]] ConstructionWorld excerpt(const std::set<FoundationId>& floors) const;

		// The excerpt a wall chain on `host` is judged in, so that its cost doesn't grow with the colony: `host` and the
		// floors near the chain, those that meet them, and those that meet these, whose walls may close what is open there.
		[[nodiscard]] ConstructionWorld partNear(const world::Frame& frame, const geometry::Ring& chain, FoundationId host) const;

		// `ring` with a gap or an overlap of at most kFloorGapClosedMm between it and a floor beside it closed, its corners
		// moved onto that floor's outline, in `frame`'s millimetres. Two floors can be turned from each other by a hair, and
		// the wedge between them is nothing a player drew. `of` is the floor it changes, if any. The tools fit an outline
		// once, to show it, and the overloads that take a frame commit that very outline; those that take points fit it.
		[[nodiscard]] geometry::Ring fitted(const world::Frame& frame, geometry::Ring ring, FoundationId of = kInvalidFoundation) const;

		// A drawn rectangle beside its neighbours, still a rectangle: turned whole to face as the floor it is drawn along,
		// then each side that is at most kFloorGapClosedMm off a neighbour slid onto it. The tool draws square to its own
		// frame, and a floor begun elsewhere or drawn freely can face a few degrees another way; without `turns` only a turn
		// that closes such a gap is taken.
		[[nodiscard]] geometry::Ring fittedRectangle(const world::Frame& frame, geometry::Ring ring, bool turns) const;

		// What a floor of `region` and `material` would be once all is built and removed that is ordered. Both are in `frame`'s
		// millimetres, and floors it doesn't reach are left out. `of` is the floor whose outline `region` replaces, if any.
		[[nodiscard]] JoinedOutline joinedOutline(
			const world::Frame& frame, const geometry::RegionRings& region, const std::string& material, FoundationId of = kInvalidFoundation
		) const;
		// Whether one structure's reach takes `region` with everything it would touch.
		[[nodiscard]] bool withinReach(const world::Frame& frame, const geometry::RegionRings& region, FoundationId of = kInvalidFoundation) const {
			return berthOf(frame, region, of).has_value();
		}

		// The unmerged extension attached to `target`, or kInvalidFoundation.
		FoundationId pendingExtensionOf(FoundationId target) const;

		// Whole-foundation demolish. Returns false if the id is unknown. An extension
		// still attached to the removed foundation keeps its record as an ordinary
		// foundation (mergeTarget cleared, its board direction its own ring's) so no id
		// dangles; gameplay never gets here, since the demolish cascade tears a pending
		// extension down before its target.
		// A removal pending on it is dropped with it.
		bool removeFoundation(FoundationId id);

		// A pending order to take `piece` off BUILT foundation `target`, leaving
		// `outline` (the pair geometry::spliceChain gives for a cut).
		// The target's ring is not changed now. Rejects an unknown or unbuilt target,
		// one with a pending extension or removal, and a piece or outline that fails
		// the structural invariants (the outline judged against every other
		// foundation). While the order is pending the target's ring is frozen (no
		// extension, no second removal), so completing it cannot fail. The form that takes places takes no holes.
		RemovalCommitResult
		commitRemoval(FoundationId target, const world::Frame& frame, const geometry::RegionRings& piece, const geometry::RegionRings& outline);
		RemovalCommitResult commitRemoval(FoundationId target, const world::PointRing& piece, const world::PointRing& outline);

		// The order's work is done: the target's ring becomes the stored outline and
		// the record is erased. The caller despawns the order's entity.
		CommitStatus completeRemoval(RemovalId id);

		// Drop the order with the target left whole. False for an unknown id.
		bool removeRemoval(RemovalId id);

		// The removal pending on `target`, or kInvalidRemoval.
		RemovalId pendingRemovalOf(FoundationId target) const;

		const FloorRemoval*				 getRemoval(RemovalId id) const;
		const std::vector<FloorRemoval>& removals() const { return removals_; }
		bool							 setRemovalEntity(RemovalId id, ecs::EntityID entity);

		// Record the walls and openings removal `id` put a demolition order on. False for an unknown id.
		bool recordRemovalOrders(RemovalId id, std::vector<SegmentId> walls, std::vector<OpeningId> openings);

		// The player ordered wall `segment`, or opening `opening`, down himself: no removal's cancel withdraws that order.
		void releaseWallFromRemovalOrders(SegmentId segment);
		void releaseOpeningFromRemovalOrders(OpeningId opening);

		// The removal whose piece holds `point` strictly inside, or kInvalidRemoval.
		RemovalId removalAt(const world::WorldPoint& point) const;

		// The first removal whose piece shares area with `ring` (sharing an edge or
		// a point does not count), or kInvalidRemoval.
		RemovalId removalMeeting(const world::PointRing& ring) const;

		// --- Queries --------------------------------------------------------

		// Topmost foundation containing `point`, or kInvalidFoundation if none.
		// A point strictly inside exactly one foundation returns that one; on the
		// shared edge between two snapped-adjacent foundations a point is on a
		// boundary of both, so the tie-break is the highest id (the most recently
		// committed foundation), which is deterministic and matches "topmost".
		// Main thread only: the first query after a change rebuilds the index it reads.
		FoundationId foundationAt(const world::WorldPoint& point) const;

		// The walking speed modifier of the built floor under `point`, its material's speedModifier: the
		// topmost Built foundation there by foundationAt's tie-break, nothing where none is, so a floor of
		// modifier 1 still reads as a floor. A blueprint is not floor. Modifiers are read from the construction
		// registry when the world's version moves, not per call.
		// Main thread only: the first query after a change rebuilds the index it reads.
		std::optional<float> floorSpeedModifierAt(const world::WorldPoint& point) const;

		// Whether `point` is on foundation `id`, its outline included. Where foundations meet, a point on the
		// shared edge is on both.
		bool isOnFoundation(FoundationId id, const world::WorldPoint& point) const;

		// The lowest-id foundation `point` is on, its outline included, or kInvalidFoundation. Where foundations
		// meet the wall tool takes this one, the same tie as construction::pointedFoundation.
		// Main thread only: the first query after a change rebuilds the index it reads.
		FoundationId lowestFoundationAt(const world::WorldPoint& point) const;

		// Every foundation `point` is on, its outline included, in ascending id.
		std::vector<FoundationId> foundationsAt(const world::WorldPoint& point) const;

		// A foundation or a wall: the other is null.
		using PieceVisitor = std::function<bool(const Foundation* foundation, const WallSegment* wall)>;
		// Calls `visit`, until it returns true, with every foundation that has a point within `meters` of `point`, and
		// every wall that has one and that its foundation does not cover, in no set order. A covered wall has both ends
		// inside its foundation's hull, so in any frame that foundation's box holds its. A piece a little farther off may
		// be among them.
		// Main thread only: the first query after a change rebuilds the index it reads.
		void visitPiecesNear(const world::WorldPoint& point, double meters, const PieceVisitor& visit) const;

		// The structures that have, or may have, one of those pieces, each once.
		// Main thread only: the first query after a change rebuilds the index it reads.
		[[nodiscard]] std::vector<StructureId> structuresAbout(const world::WorldPoint& point, double meters) const;

		// Whether a wall hosted on `foundation` ends at `vertex`.
		bool vertexOnFoundation(const Vertex& vertex, FoundationId foundation) const;

		const Foundation* get(FoundationId id) const;

		const std::vector<Foundation>& foundations() const { return foundations_; }

		// Foundation area in square meters, its holes left out. Zero for an unknown id.
		float areaSquareMeters(FoundationId id) const;
		// The area of the part a removal takes off, in square meters. Zero for an unknown id.
		float removalAreaSquareMeters(RemovalId id) const;

		// --- Walls: commit ---------------------------------------------------

		// Commit a wall segment between `a` and `b`, whole millimetres of `frame`, on host
		// foundation `host`. Enforces the wall topology invariants and, on
		// success, allocates a stable SegmentId, merges endpoints into vertices
		// (exact-position dedup), and wires the adjacency. Returns the new id.
		//
		// Topology handling, in order:
		//   - ZeroLength if a == b.
		//   - UnknownHost if `host` is non-zero and not in the store (zero is the
		//     unhosted/freestanding sentinel and is accepted; walls today always
		//     pass a real host, freestanding walls are a future tool).
		//   - XCrossing if the new segment would cross an existing one by more
		//     than the join tolerance (WallJoin.h). T-junctions (an endpoint
		//     resting on a segment's interior, to within the tolerance) are NOT
		//     crossings; they split (below). A duplicate of an existing segment
		//     (same vertex pair) is rejected as Duplicate.
		//   - T-junction split: if endpoint a or b lands on the interior of an
		//     existing segment S (wallUnderEnd), S is split at that point into two
		//     new segments; if the new segment passes within the tolerance of an
		//     existing vertex, the new segment is itself split at that vertex.
		//     Both directions are handled, so the committed graph has the shared
		//     vertex. See commitSegment in the .cpp for the split mechanics and
		//     opening re-attach.
		//
		// `placementOrder` (D12) is taken by the new segments of the chain; an existing segment split
		// by the commit keeps its own order on both halves. A chain drawn as several calls passes one
		// value, the world's version() read once at the start of the commit before the chain's first
		// segment, so the chain is one owner for common lengths. It is never above the world's current
		// version, and is the same for all the new segments of one drawn chain.
		SegmentCommitResult commitSegment(
			const world::Frame&		 frame,
			const geometry::Vec2i64& a,
			const geometry::Vec2i64& b,
			std::string				 material,
			std::string				 thicknessPreset,
			FoundationId			 host,
			std::uint64_t			 placementOrder
		);

		// Remove a segment, drop it from its endpoints' adjacency, and delete any
		// vertex left with no incident segments. Openings on the segment are
		// removed with it. Returns false for an unknown id. (Per-segment demolish
		// is the design's wall removal unit; the gameplay demolish-with-refund
		// flow lives in ConstructionSystem and calls through here.)
		//
		// The removed openings' ECS entity handles are appended to
		// `removedOpeningEntities` (when non-null) so the caller can despawn those
		// mirror entities; topology only erases the records, it never destroys ECS
		// entities. Without this, demolishing a wall that hosts a door/window would
		// leak the opening blueprint entities.
		bool removeSegment(SegmentId id, std::vector<ecs::EntityID>* removedOpeningEntities = nullptr);

		// --- Walls: queries --------------------------------------------------

		// Nearest segment whose centerline passes within `pickRadiusMm` of
		// `point`, or kInvalidSegment if none, measured in each wall's own structure's frame. The radius is the pick tolerance in
		// mm; callers pass max(half-thickness, ui-pick-slop) since the topology
		// store has no thickness without config. Ties (equal distance) break to
		// the highest id (most recently committed), deterministic and matching
		// foundationAt. Distance is exact integer point-to-centerline.
		SegmentId segmentAt(const world::WorldPoint& point, std::int64_t pickRadiusMm) const;

		// Vertex at exactly `point`, or kInvalidVertex.
		VertexId vertexAt(const world::WorldPoint& point) const;

		// Binary searches: segments_ and vertices_ are in ascending id order. Ids only grow,
		// every insert appends (findOrCreateVertex, splitSegmentAt, commitSegment and FloorMerge's
		// linkStraight), excerpt and putBack keep the order, and removal erases in place.
		const WallSegment* getSegment(SegmentId id) const;
		const Vertex*	   getVertex(VertexId id) const;
		const Opening*	   getOpening(OpeningId id) const;

		const std::vector<WallSegment>& segments() const { return segments_; }
		const std::vector<Vertex>&		vertices() const { return vertices_; }
		const std::vector<Opening>&		openings() const { return openings_; }

		// Incident segment ids of a vertex (its adjacency list), empty for an
		// unknown id. Returned by value to keep a stable snapshot independent of
		// later mutations.
		std::vector<SegmentId> segmentsOfVertex(VertexId id) const;

		// Every wall segment hosted by foundation `id`, in stable segments() order.
		// The demolish-building cascade walks these to drop the walls (and their
		// openings) before the foundation. Empty for an unknown id.
		std::vector<SegmentId> segmentsOnFoundation(FoundationId id) const;

		// True if any wall segment is hosted on this foundation. Early-exit, no
		// allocation -- the demolish-foundation gate (queried every frame while a
		// foundation is selected) only needs the boolean, not the list.
		bool foundationHasWalls(FoundationId id) const;

		// --- Walls: lifecycle / ECS wiring -----------------------------------

		// Mirror mutators for the ECS-backed gameplay state, parallel to the
		// foundation ones. Both bump the version. Return false on unknown id.
		// Setting the entity clears the segment's splitFrom.
		bool setSegmentState(SegmentId id, FoundationState state);
		bool setSegmentEntity(SegmentId id, ecs::EntityID entity);

		// --- Walls: openings (Epic F creation lives elsewhere) ---------------

		// Attach an opening to a segment at parameter t in [0,1]; t is clamped.
		// Minimal creation hook so the split re-attach path is testable now; the
		// OpeningTool's placement validation (margins, overlap) is Epic F.
		// `thicknessPreset` names the opening's own thickness. Returns kInvalidOpening
		// for an unknown segment.
		OpeningId addOpening(SegmentId segment, float t, std::string type, std::string material, std::string thicknessPreset);

		// Mirror mutators for the opening's ECS-backed gameplay state, parallel to the
		// foundation/segment ones. Both bump the version. Return false on unknown id.
		bool setOpeningState(OpeningId id, FoundationState state);
		bool setOpeningEntity(OpeningId id, ecs::EntityID entity);

		// The player's setting for a door, built or not. Moves doorSettingVersion() when it is another than the door had,
		// and never version(). False, and nothing set, for an unknown id and for an opening nobody walks through.
		bool setDoorSetting(OpeningId id, DoorSetting setting);

		// Remove a single opening (per-opening demolish). Returns false for an unknown
		// id. (Whole-segment removal already drops its openings via removeSegment.)
		bool removeOpening(OpeningId id);

		// --- Foundation lifecycle / ECS wiring -------------------------------

		// Mutators for later pieces (ConstructionSystem, the ECS mirror). Both
		// bump the topology version. Return false on unknown id.
		bool setState(FoundationId id, FoundationState state);
		bool setEntity(FoundationId id, ecs::EntityID entity);

		// --- Structures ---------------------------------------------------------

		// The store's structures (StructureGroup), in the order they were begun, each read in its own frame, so a colony
		// builds alike wherever it is (world-coordinates.md sections 4, 5 and 10). Gathered by the first call after the
		// version moves, into a mutable cache: main thread only.
		[[nodiscard]] const std::vector<StructureGroup>& structures() const;
		// The structure holding foundation, wall, or removal `id`; null for an unknown id.
		[[nodiscard]] const StructureGroup* structureOfFoundation(FoundationId id) const;
		[[nodiscard]] const StructureGroup* structureOfWall(SegmentId id) const;
		[[nodiscard]] const StructureGroup* structureOfRemoval(RemovalId id) const;
		// The frame of structure `id`, which must be one a piece names.
		[[nodiscard]] const world::Frame& structureFrame(StructureId id) const;
		// The frame a new piece begun at `point` is stored in: the one of the foundation under it or the structure it would
		// join, else one at the point. Main thread only: the first query after a change rebuilds the index it reads.
		[[nodiscard]] world::Frame frameAt(const world::WorldPoint& point) const;

		// --- Versioning -----------------------------------------------------

		// Monotonic counter bumped on every topology change (commit, edit,
		// remove, state/entity mutation). Consumers (rendering, nav) cache against
		// it and rebuild when it moves. Pure queries never bump it.
		std::uint64_t version() const { return version_; }

		// Monotonic counter bumped when a door's setting changes, which moves no wall, mesh, or view.
		std::uint64_t doorSettingVersion() const { return doorSettingVersion_; }

	  private:
		Foundation*		  find(FoundationId id);
		const Foundation* find(FoundationId id) const;

		// The union of two floors that touch, each ring first given the other's corners on the line they share, which are
		// within reach of it (the touch tolerance and a merge's rounding), a hole that is only the gap between them there
		// closed, and every ring of the outline left with no corner where it runs straight on but
		// those it needs to touch each of `beside` still. All are in one frame's millimetres, and so is the result.
		[[nodiscard]] static geometry::BooleanResult
		unionOfTouching(const geometry::RegionRings& floor, const geometry::RegionRings& added, const std::vector<geometry::RegionPolygon>& beside = {});

		// mergeTouching's work (FloorMerge.cpp).
		class WallJoiner;
		// The pairs of built floors of one material whose boxes touch, the younger's id first.
		[[nodiscard]] std::vector<std::pair<FoundationId, FoundationId>> builtSideBySide() const;
		// A wall split or given up in a merge: where its middle was, and what stands in its place.
		struct ReplacedWall {
			geometry::Vec2i64	   middle;
			std::vector<SegmentId> by;
		};
		using ReplacedWalls = std::map<SegmentId, ReplacedWall>;
		// What stands now of a wall that was split or given up, nearest `place`; kInvalidSegment when nothing does.
		[[nodiscard]] SegmentId standsFor(SegmentId wall, const geometry::Vec2i64& place, const ReplacedWalls& replaced) const;

		[[nodiscard]] bool canMerge(const Foundation& older, const Foundation& younger, const SiteStates& sites) const;
		bool merge(FoundationId into, FoundationId from, const SiteStates& sites, Merged& merged, ReplacedWalls& replaced, std::set<SegmentId>& joining);
		// Merges those of `pairs` that can be, in a store of one structure's floors.
		void mergeAll(
			std::vector<std::pair<FoundationId, FoundationId>> pairs, const SiteStates& sites, Merged& merged, ReplacedWalls& replaced, std::set<SegmentId>& joining
		);
		// `floors` and those that meet one of them, if only at a corner, then those that meet these, `steps` times.
		[[nodiscard]] std::set<FoundationId> withFloorsMeeting(std::set<FoundationId> floors, std::size_t steps) const;
		// Puts back the excerpt `part` of `floors`, as changed, in place of what is here of them.
		void putBack(ConstructionWorld part, const std::set<FoundationId>& floors);

		// Structural invariant gate shared by commit and the edit paths, worked in the ring's structure's frame.
		// `ignoreA`/`ignoreB` exclude foundations from the overlap check (the one
		// edited in place, or an extension and its target). On success the outer
		// ring of `region` is left CCW, and its holes CW.
		CommitStatus validateStructure(
			geometry::RegionPolygon& region, const world::Frame& frame, FoundationId ignore
		) const;

		struct Structure {
			StructureId	 id = kInvalidStructure;
			world::Frame frame;
		};
		// Where a new piece goes: a structure, or kInvalidStructure for one to be begun, its frame, and the piece in it.
		struct Berth {
			StructureId	   structure = kInvalidStructure;
			world::Frame   frame;
			geometry::RegionPolygon region; // a wall's is its two ends
			// The structures it would touch, to be made part of `structure`.
			std::vector<StructureId> gathered;
		};
		// `piece`, millimetres in `frame`, in structure `structure`; nullopt past its reach.
		[[nodiscard]] std::optional<Berth> berthIn(StructureId structure, const world::Frame& frame, const geometry::RegionRings& piece) const;
		// The structure nearest `piece` within kStructureJoinMillimeters whose reach takes it, else a new one;
		// nullopt when it is too large for any.
		[[nodiscard]] std::optional<Berth> berthNear(const world::Frame& frame, const geometry::RegionRings& piece) const;
		// The floors within a metre of `ring`'s box, and perhaps some a little farther off, in ascending id.
		[[nodiscard]] std::vector<const Foundation*> floorsNear(const world::Frame& frame, const geometry::Ring& ring) const;
		// Where a floor goes: the oldest structure it touches, or that its own `of` is part of, when that one's reach takes it
		// and the pieces of the others; where it touches none, as berthNear.
		[[nodiscard]] std::optional<Berth> berthOf(const world::Frame& frame, const geometry::RegionRings& floor, FoundationId of) const;
		// The berth's structure, begun now if it is a new one, with those it gathers made part of it.
		StructureId settle(const Berth& berth);
		// Structure `from`'s points in `into`'s millimetres, in the order of the store's; nullopt when some are past its reach.
		struct MovedPieces {
			std::vector<geometry::RegionPolygon> floors;
			std::vector<geometry::RegionPolygon> removed;
			std::vector<geometry::RegionPolygon> left;
			std::vector<geometry::Ring> lines;
			std::vector<geometry::Ring> corners;
		};
		[[nodiscard]] std::optional<MovedPieces> piecesMoved(StructureId from, StructureId into) const;
		void									 moveStructure(StructureId from, StructureId into);
		// Puts the walls on `floor` that new rounding left a hair over its edge back on it, a millimetre or two in.
		void keepWallsOn(FoundationId floor);
		// Gives `foundation` the outline and holes of `region`, in `frame`'s millimetres.
		CommitStatus reshape(Foundation& foundation, const world::Frame& frame, const geometry::RegionRings& region);
		// Drops each structure with no piece left.
		void pruneStructures();

		static void setRegion(Foundation& foundation, const world::Frame& frame, geometry::RegionPolygon region);
		static void setRemoval(FloorRemoval& removal, const world::Frame& frame, geometry::RegionPolygon piece, geometry::RegionPolygon outline);

		// Wall topology helpers.
		WallSegment* findSegment(SegmentId id);
		Vertex*		 findVertex(VertexId id);
		Opening*	 findOpening(OpeningId id);

		// The vertex of `structure` at exactly `at`, in its frame, or kInvalidVertex.
		[[nodiscard]] VertexId vertexIn(StructureId structure, const geometry::Vec2i64& at) const;
		// The same, creating one if none exists.
		VertexId findOrCreateVertex(StructureId structure, const geometry::Vec2i64& at);

		// Append/remove a segment id in a vertex's adjacency list.
		void addAdjacency(VertexId vertex, SegmentId segment);
		void removeAdjacency(VertexId vertex, SegmentId segment);

		// Delete a vertex if its adjacency list is empty (no remaining incident
		// segments). No-op otherwise. Bumps nothing; the caller owns versioning.
		void pruneVertexIfOrphan(VertexId vertex);

		// Split existing segment `host` at `at`, in its structure's frame (which must lie
		// on host's interior). Replaces `host` with two new segments carrying its
		// material/thickness/host/state, re-attaches host's openings by parameter
		// range, and clears host's ECS entity (the caller/ConstructionSystem
		// despawns or re-maps it; see the .cpp). The new vertex at `at` is
		// returned. The two replacement segment ids are appended to `createdOut`
		// (so the enclosing commit can report them to the ECS-spawning caller).
		// Does NOT bump the version; the enclosing commit owns that.
		VertexId splitSegmentAt(SegmentId host, const geometry::Vec2i64& at, std::vector<SegmentId>& createdOut);

		// Each foundation's bounding box in its structure's frame, for a cheap reject before the outline is tested, and
		// its floor's speed modifier, rebuilt by the first query after the version moves.
		struct FoundationBox {
			world::Frame	  frame;
			geometry::Vec2i64 lowCorner;
			geometry::Vec2i64 highCorner;
			std::size_t		  index = 0; // into foundations_
			bool			  built = false;
			float			  speedModifier = 1.0F;
		};
		// The topmost foundation at `point`, the highest id where several hold it, among the built ones only
		// when `builtOnly`; null where none does.
		const FoundationBox* topmostFoundationAt(const world::WorldPoint& point, bool builtOnly) const;

		// A round of ground, by its middle as a place, so that a search works anywhere on the planet: one piece's, or one
		// holding the rounds of the pieces after it, up to `next`.
		struct PieceRound {
			static constexpr std::size_t kSeveral = static_cast<std::size_t>(-1);

			world::WorldPoint middle;
			double			  radiusMeters = 0.0;
			std::size_t		  piece = kSeveral; // into foundations_, or past its end into segments_
			StructureId		  structure = kInvalidStructure; // of all it holds; kInvalidStructure when they differ
			std::size_t		  next = 0;			// the first round past this one and those it holds
		};
		// Counts a change to where a foundation or a wall is, or to which there are.
		void piecesChanged();
		void refreshFoundationBoxes() const;
		void refreshPieceRounds() const;
		// A round for each foundation and each wall its foundation does not cover.
		[[nodiscard]] std::vector<PieceRound> roundsOfPieces() const;
		// Appends `pieces`, which it reorders, to pieceRounds_ under rounds that hold them. They must not be empty.
		void holdRounds(std::span<PieceRound> pieces) const;
		// What a visitor of rounds wants next: the rounds this one holds, the rounds past them, or none.
		enum class Onward { Into, Past, Stop };
		// Calls `visit` with each round that comes within `meters` of `point`.
		template <typename Visit> void visitRoundsNear(const world::WorldPoint& point, double meters, const Visit& visit) const;

		std::vector<Structure> structures_; // ascending id: the order they were begun
		StructureId			   nextStructureId_ = 1;

		mutable std::vector<StructureGroup> groups_;
		mutable std::uint64_t				groupsVersion_ = 0;
		mutable bool						groupsRead_ = false;
		std::vector<Foundation> foundations_; // insertion order, so ascending id
		FoundationId			nextFoundationId_ = 1;
		std::uint64_t			version_ = 0;
		std::uint64_t			doorSettingVersion_ = 0;

		mutable std::vector<FoundationBox> foundationBoxes_; // one for each of foundations_, in its order
		mutable std::uint64_t			   foundationBoxesVersion_ = 0;
		mutable bool					   foundationBoxesRead_ = false;

		std::uint64_t				    piecesVersion_ = 0; // moves with version_, but not for a state, an entity, or an opening
		mutable std::vector<PieceRound> pieceRounds_;
		mutable std::uint64_t		    pieceRoundsVersion_ = 0;

		std::vector<FloorRemoval> removals_; // stable insertion order
		RemovalId				  nextRemovalId_ = 1;

		std::vector<Vertex>		 vertices_; // ascending id order (see getVertex)
		std::vector<WallSegment> segments_; // ascending id order (see getSegment)
		std::vector<Opening>	 openings_;
		VertexId				 nextVertexId_ = 1; // 0 reserved as invalid
		SegmentId				 nextSegmentId_ = 1;
		OpeningId				 nextOpeningId_ = 1;
	};

} // namespace construction
