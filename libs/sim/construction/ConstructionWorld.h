#pragma once

#include "../ecs/EntityID.h"

#include <boolean/RingBoolean.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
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
//   Foundations: each ring is simple, counter-clockwise, has non-degenerate
//     area, and no two foundations overlap in their interiors.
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
	// and that is the zero-gap case. One number for the placement validator and the
	// floor groups (walls-with-height 17.4).
	constexpr std::int64_t kFoundationTouchToleranceMm = 2;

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
	// kept simple/non-degenerate by ConstructionWorld's invariants; `ring` is the same corners as places. `entity` is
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
		std::string		  material;
		FoundationState	  state = FoundationState::Blueprint;
		ecs::EntityID	  entity = ecs::kInvalidEntity;
		FoundationId	  mergeTarget = kInvalidFoundation;
		geometry::Vec2i64 floorDirection{1, 0};
		// version() when it was committed, so newer placements rank first for common
		// lengths (D12). Edits in place and a merge keep it; an extension gets its own.
		std::uint64_t placementOrder = 0;
	};

	// Outcome of a commit or edit. Mirrors geometry's reject-don't-repair model:
	// structural rejections map to the Structural* values, boolean-op rejections
	// pass geometry::BooleanStatus through verbatim so callers get the precise
	// reason (hole, split, pinch, disjoint, consumes, no-effect).
	enum class CommitStatus {
		Ok,
		TooFewVertices,	   // ring has fewer than 3 vertices
		NotSimple,		   // ring self-intersects (geometry::isSimple failed)
		DegenerateArea,	   // zero signed area
		OverlapsExisting,  // interior overlaps an already-committed foundation
		UnknownFoundation, // edit referenced an id not in the store
		TargetNotBuilt,	   // extension or removal: the target is still a blueprint (edit it in place instead)
		ExtensionPending,  // extension or removal: the target already has an unmerged extension
		RemovalPending,	   // extension or removal: the target already has a part waiting to be removed
		UnknownRemoval,	   // the removal id is not in the store
		NotAnExtension,	   // merge: the id is not a pending extension
		ExtensionNotBuilt, // merge: the extension is still a blueprint
		// Union failures, forwarded from geometry::BooleanStatus:
		BooleanInvalidInput,
		BooleanDisjoint,
		BooleanPinchVertex,
		BooleanResultHasHole,
		StructureTooLarge, // past a structure's reach (StructureFrame.h), of the one it is part of or one of its own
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
		world::PointRing piece;			   // both as places
		world::PointRing outline;
		ecs::EntityID  entity = ecs::kInvalidEntity;
		// The built walls and openings this order put a demolition order on, and only those: cancelling it
		// withdraws their orders where no work has started, and leaves one the player gave alone.
		std::vector<SegmentId> wallsOrderedDown;
		std::vector<OpeningId> openingsOrderedDown;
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
	};

	// A finished wall, the only kind nav cuts doors in and an opening is built on.
	[[nodiscard]] inline bool isBuilt(const WallSegment& wall) {
		return wall.state == FoundationState::Built;
	}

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

	// One structure and its pieces. A piece stays in the structure it was committed to: an extension or a removal in its
	// target's, a wall in its foundation's, and any other piece in the nearest within kStructureJoinMillimeters whose
	// reach takes it, or in one begun for it (StructureFrame.h). Two begun apart that grow into each other stay two,
	// joined by pieces worked out when wanted (StructureJoins.h). Work over a structure reads in its frame, which
	// reaches every piece of it.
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

		// Replace the foundation's ring with `ring`, re-validating the
		// structural invariants and overlap against every other foundation. The
		// ring is left unchanged when the replacement is rejected.
		CommitStatus reshapeFoundation(FoundationId id, const world::Frame& frame, const geometry::Ring& ring);
		CommitStatus reshapeFoundation(FoundationId id, const world::PointRing& ring);

		// An addition to a BUILT foundation: the added region becomes its own
		// blueprint foundation (an extension) that merges into `target` once built.
		// `ring` is the added region alone, sharing its stretch of outline exactly
		// with the target's ring, and takes the target's material.
		// Rejects an unknown or unbuilt target, a target that already has a pending
		// extension (one at a time, so merges never depend on order) or a pending
		// removal (its outline is frozen until the removal completes), a ring that
		// fails the structural invariants or overlaps another foundation, and a ring
		// whose union with the target is not one simple hole-free outline, so the
		// later merge cannot fail. The extension is exempt from the overlap check
		// against its own target: they share edges, and the booleans round to 1 mm.
		CommitResult commitExtension(FoundationId target, const world::Frame& frame, const geometry::Ring& ring);
		CommitResult commitExtension(FoundationId target, const world::PointRing& ring);

		// Merge a Built extension into its Built target: the target's ring becomes
		// their union, walls hosted on the extension re-host onto the target, and the
		// extension record is removed. Walls on the old shared edge stay where they
		// are (they become interior). The caller despawns the extension's entity.
		CommitStatus mergeExtension(FoundationId extension);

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
		// extension, no second removal), so completing it cannot fail.
		RemovalCommitResult
		commitRemoval(FoundationId target, const world::Frame& frame, const geometry::Ring& piece, const geometry::Ring& outline);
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

		// Foundation area in square meters (geometry::signedAreaDoubled / 2,
		// scaled out of mm^2). Zero for an unknown id.
		float areaSquareMeters(FoundationId id) const;
		// The area of the part a removal takes off, in square meters. Zero for an unknown id.
		float removalAreaSquareMeters(RemovalId id) const;

		// --- Walls: commit ---------------------------------------------------

		// Commit a wall segment between points `a` and `b` on host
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
		SegmentCommitResult commitSegment(
			const world::WorldPoint& a,
			const world::WorldPoint& b,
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
		// every insert appends (findOrCreateVertex, splitSegmentAt and commitSegment, each
		// asserting the order), and removal erases in place.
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

	  private:
		Foundation*		  find(FoundationId id);
		const Foundation* find(FoundationId id) const;

		// The union of a target and its extension, each ring first given the other's points that lie on
		// its edges. An extension's ends sit on the target's edges (a slanted edge's within a millimetre of
		// its line), and the target itself is never changed for them, so the merge finds the
		// stretch the two share corner for corner.
		// Both rings are in one frame's millimetres, and so is the result.
		[[nodiscard]] static geometry::BooleanResult unionSharingStretch(const geometry::Ring& target, const geometry::Ring& extension);

		// Structural invariant gate shared by commit and the edit paths, worked in the ring's structure's frame.
		// `ignoreA`/`ignoreB` exclude foundations from the overlap check (the one
		// edited in place, or an extension and its target). On success `ring` is
		// left CCW-normalized.
		CommitStatus validateStructure(
			geometry::Ring& ring, StructureId structure, const world::Frame& frame, FoundationId ignoreA, FoundationId ignoreB = kInvalidFoundation
		) const;

		struct Structure {
			StructureId	 id = kInvalidStructure;
			world::Frame frame;
		};
		// Where a new piece goes: a structure, or kInvalidStructure for one to be begun, its frame, and the piece in it.
		struct Berth {
			StructureId	   structure = kInvalidStructure;
			world::Frame   frame;
			geometry::Ring points;
		};
		// `points`, millimetres in `frame`, in structure `structure`; nullopt past its reach.
		[[nodiscard]] std::optional<Berth> berthIn(StructureId structure, const world::Frame& frame, const geometry::Ring& points) const;
		// The structure nearest `points` within kStructureJoinMillimeters whose reach takes them, else a new one;
		// nullopt when they are too far apart for any.
		[[nodiscard]] std::optional<Berth> berthNear(const world::Frame& frame, const geometry::Ring& points) const;
		// The berth's structure, begun now if it is a new one.
		StructureId settle(const Berth& berth);
		// Drops each structure with no piece left.
		void pruneStructures();

		static void setRing(Foundation& foundation, const world::Frame& frame, geometry::Ring ring);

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
