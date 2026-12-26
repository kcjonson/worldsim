#pragma once

// ConstructionValidator
//
// Draw-time UX validation for the foundation and wall tools (building-
// construction D11). Pure logic, engine-lib so it is unit-testable without the
// app: given the in-progress geometry (float world meters) and a candidate, it
// quantizes to integer mm and runs the geometry constraint primitives.
// Reject-don't-repair (D4): a violation reports a reason and the offending
// vertex/edge; nothing is fixed.
//
// Foundation entry points, mirroring the two moments the tool checks:
//   - validatePoint: the candidate ring (existing points + candidate) used for
//     the live rubber-band colorizing and per-vertex hard rejects.
//   - validateRing:  the would-be-closed polygon, used to gate the commit.
//
// Wall entry points (Epic D phase 2). Walls are a chain (open, or closed on its
// first point), hosted by one foundation, with full-thickness footprints that must stay inside the host and
// clear of other walls. ConstructionWorld owns only the hard topology invariants
// (no zero-length, no X-crossing, T-junction pre-split); the SOFT wall
// constraints (min segment length, min junction angle, host containment, overlap
// and clearance) are this validator's job, per the world's "invariant
// boundary" comment. Two entry points mirror the foundation pair:
//   - validateWallPoint: the in-progress chain with `candidate` appended, for the
//     live rubber-band colorizing as each point is dragged.
//   - validateWallSpan: a single a->b segment, for the per-segment commit gate
//     and for the X-crossing / overlap / clearance feedback the tool colorizes;
//     a chain then meets the seam rule whole (checkSeamClosures), and a segment
//     placed alone meets both through validateWallSegment.
// Thickness is resolved from a supplied ThicknessPreset (half-thickness mm) so
// the validator measures the real footprint, not just the centerline.
//
// The validator does NOT own constraint values; it reads them from a supplied
// assets::ConstraintConfig so tuning lives in config (D10).

#include "ConstructionWorld.h"
#include "SeamClosure.h"
#include "WallJoin.h"

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <core/Vec2i64.h>
#include <cedar/math/Types.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace assets {
	struct ConstraintConfig;
	struct ThicknessPreset;
} // namespace assets

namespace ecs {
	struct StructureBlueprint;
	class PlacedItemIndex;
} // namespace ecs

namespace construction {

	// Which constraint a candidate violated. Ordered roughly by the sequence the
	// validator tests them; the first failure is the one reported. Ok last so a
	// truthiness check (`code != Ok`) reads naturally.
	enum class ValidationCode {
		Ok,
		TooFewPoints,		   // fewer than 3 points (commit gate only)
		TooManyPoints,		   // candidate would exceed maxPoints
		VerticesTooClose,	   // adjacent vertices closer than minVertexSpacing
		AngleTooSharp,		   // an interior corner below minCornerAngle
		SelfIntersects,		   // ring is not simple
		EdgeClearanceTooSmall, // non-adjacent edges closer than segmentClearance
		AreaTooSmall,		   // closed area below minArea
		AreaTooLarge,		   // closed area above maxArea
		HoleTooSmall,		   // open ground inside the outline below minArea
		OverlapsExisting,	   // interior overlaps a committed foundation
		// Wall codes (Epic D phase 2). AngleTooSharp (junction angle) and
		// SelfIntersects (open chain crosses itself) are reused for walls where
		// they already fit; these are the wall-only reasons.
		SegmentTooShort,			  // wall segment shorter than minSegmentLength
		NotContainedInHostFoundation, // full-thickness footprint pokes outside the host ring
		WallsOverlap,				  // footprint overlaps another wall's footprint (not a junction)
		WallClearanceTooSmall,		  // leaves open ground narrower than the clearance between it and a wall it doesn't join
		XCrossing,					  // centerline would properly cross an existing wall centerline
		WallEndsOnOpening,			  // the wall would leave an opening on a wall it touches without its clearance from the junction
		MeetsPlacedItem,			  // the band meets a placed item's body or clearance, installed or pending (ItemClearance.h)
		// Within the clearance of a wall on a foundation it meets at a seam, with no seam closure between them
		// (SeamClosure.h): only a closable meeting may come that near across a seam.
		MissesNeighboursWall,
		// Where the wall joins, a wall there is no longer than its corners and junctions cut from it, so none of the
		// walls joined to it could be drawn. One code for each thing that can run out (JoinRoom): a whole wall as it was
		// drawn, a piece of a longer wall between two joins, or a piece between the join and a wall's free end.
		WallTooShortToJoin,
		WallJoinsTooClose,
		WallEndTooClose,
		// Opening codes (Epic F). An opening is placed on a wall segment, blueprint or built, at a
		// centerline parameter t; these are the opening-only reasons.
		OpeningSegmentInvalid,	 // target segment is missing
		OpeningTypeInvalid,		 // opening type name is not a known opening type
		OpeningMaterialInvalid,	 // opening material name is not a known material
		OpeningThicknessInvalid, // opening thickness preset name is not a known opening thickness
		OpeningThickerThanWall,	 // the opening's thickness preset is thicker than the wall's
		OpeningParamOutOfRange,	 // t outside [0,1]
		OpeningMarginTooSmall,	 // opening edge closer than openingMargin to an end of the segment's trimmed band
		OpeningWallTooShort,	 // trimmed band too short to host width + 2*openingMargin
		OpeningOverlap,			 // overlaps another opening already on the same segment
		OpeningOntoWall,		 // within the margin of where a seam closure meets its wall: a neighbour's wall end, or one back to back
		// Foundation clearance: another foundation is closer than pathing clearance
		// without touching it (snapped edge-to-edge is the only legal small gap).
		TooCloseToFoundation,
		// Foundation Modify codes. Shape, area, overlap, and clearance failures of
		// the resulting outline reuse the codes above.
		FoundationNotFound,		  // the target is not in the world
		ModifyMaterialsDelivered, // addition: the blueprint already has material delivered or work done
		ExtensionPending,		  // built target already has an unmerged extension
		RemovalPending,			  // built target already has a part waiting to be removed
		ItemInstalledThere,		  // a cut on a built foundation over an installed item or a pending install target
		ExtensionNotEditable,	  // the target is itself a pending extension
		ModifyStartOffEdge,		  // the chain's first point is off the target's outline
		ModifyAttachAtTwoPoints,  // the chain touches the outline but at its two ends, attaches at one point, or wraps round it
		ModifyCrossesEdge,		  // a segment of the chain crosses the outline to its other side
		ModifyNothingToAdd,		  // an addition whose chain runs along the outline, enclosing nothing
		ModifyNothingToRemove,	  // a cut whose chain runs along the outline, enclosing nothing
		ModifyEndsOnAnotherEdge,  // a chain from the outer edge to a hole's, from a hole's to the outer, or from one hole to another
		ModifyLeavesTwoParts,	  // a cut that would leave the target in more than one piece
		ModifyTakesTwoParts,	  // a cut whose part is in more than one piece
		ModifyAttachNearCorner,	  // an end lands on an edge closer than the vertex spacing to a corner
		ModifyAddFromInside,	  // an addition drawn inside the target
		ModifyCutFromOutside,	  // a cut drawn outside the target
		BeingDemolished,		  // the target is marked for demolition
		// A wall, or a new foundation's edge, on a part of a foundation a pending removal is taking off.
		BeingRemoved,
		// What touches becomes one foundation once it is built, so the outline all of it will have is held to the rules
		// too, and what could never be one outline is refused as it is drawn.
		MeetsItselfAtOnePoint, // two edges of the one foundation would touch at a point
		TooFarFromStart,	   // past the reach of the structure it would be part of (StructureFrame.h)
		JoinedAngleTooSharp,   // the rest are the shape codes above, of the one outline
		JoinedEdgesTooClose,
		JoinedAreaTooLarge,
		TooCloseToPole, // where nothing is built (BuildableGround.h)
	};

	// Tolerance on an opening's margin shortfall, past what every least distance allows (LeastDistance.h), when it is revalidated after a trial split: the split rescales t in
	// float and openingRange recomputes minT in double, so a door sitting on its margin can land a float ulp (a few
	// micrometres) short. A tenth of a millimetre covers it and is far below anything a player can place.
	constexpr double kMarginToleranceMeters = 1e-4;

	// Result of a check. `code` drives both the red colorizing and the reason
	// text. `vertexIndex`/`otherIndex` index into the meters polygon passed in
	// (the candidate point is the last index) so the tool can highlight the
	// offending vertex or edge. `measuredValue` is the measured quantity in the
	// constraint's natural units (degrees or meters), for richer messages.
	struct ValidationResult {
		ValidationCode code = ValidationCode::Ok;
		std::size_t	   vertexIndex = 0;
		std::size_t	   otherIndex = 0;
		double		   measuredValue = 0.0;

		[[nodiscard]] bool ok() const { return code == ValidationCode::Ok; }
	};

	// Outcome of validateModify, in the validator's frame millimetres and empty when it is
	// refused (geometry::spliceChain). `outline` is the target's outline after the
	// edit, the shape the validation judged. `piece` is the region added (an
	// addition: on a built target the extension blueprint, and for either target the
	// only new ground to check) or the region removed (a cut). A cut takes the walls
	// wallsOutsideOutline names for `outline`, with every opening on those walls; ids
	// in the world's order.
	struct FoundationModifyResult {
		ValidationResult	   validation;
		bool				   subtract = false;
		geometry::RegionPolygon outline;
		geometry::RegionPolygon piece;
		std::vector<SegmentId> takenWalls;
		std::vector<OpeningId> takenOpenings;

		[[nodiscard]] bool ok() const { return validation.ok(); }
	};

	// Human-readable, short reason for a code (e.g. "corner too tight"). Empty
	// for Ok. Matches the terse phrasing the design spec shows near the cursor.
	[[nodiscard]] std::string validationReason(ValidationCode code);

	// Whether an opening revalidated after its wall was split holds: valid, or short of its margin by round-off alone.
	[[nodiscard]] bool holdsAfterSplit(const ValidationResult& result, double marginMeters);

	// Whether the full-thickness band of the centre line from `start` to `end` (integer mm) lies wholly inside
	// `region` and off its holes, the rule that keeps a wall on its host foundation. A zero half thickness judges the centre line alone.
	[[nodiscard]] bool bandContainedInRing(
		const geometry::Vec2i64&	 start,
		const geometry::Vec2i64&	 end,
		std::int64_t				 halfThicknessMillimeters,
		const geometry::RegionRings& region
	);

	// Every wall hosted on `host` whose full-thickness band does not lie wholly inside `outline`, in the
	// world's order: what a cut leaving `outline` takes, and what a pending removal waits on. Read in the frame at
	// the outline's first point.
	[[nodiscard]] std::vector<SegmentId>
	wallsOutsideOutline(const ConstructionWorld& world, FoundationId host, const world::PointRing& outline);
	[[nodiscard]] std::vector<SegmentId> wallsOutsideOutline(
		const ConstructionWorld& world, FoundationId host, const world::PointRing& outline, const std::vector<world::PointRing>& holes
	);

	// A wall the seam rule judges as added: its centre line in integer mm, half thickness, and host. As a chain's open
	// end, `end` is the end still being drawn.
	struct AddedWall {
		geometry::Vec2i64 start;
		geometry::Vec2i64 end;
		std::int64_t	  halfThicknessMm = 0;
		FoundationId	  host = kInvalidFoundation;
	};

	// The seam rule's answer, and when it refuses, the walls it names.
	struct SeamVerdict {
		ValidationResult	   result;
		std::vector<SegmentId> walls;

		[[nodiscard]] bool ok() const { return result.ok(); }
	};

	// The clearance rule's answer: each pair of walls with open ground narrower than the clearance between them.
	struct ClearanceVerdict {
		std::vector<std::pair<SegmentId, SegmentId>> gaps;

		[[nodiscard]] bool ok() const { return gaps.empty(); }
	};

	// Fewer points than this clicked back on the start is a back-track, not a loop.
	inline constexpr std::size_t kMinClosingWallChainPoints = 3;

	// Whether `candidate` closes the wall chain `points`: it lands on the chain's
	// first point and the chain has at least kMinClosingWallChainPoints points. The
	// wall tool ends the chain there.
	//
	// The validator takes the millimetres of one world::Frame, the one it is made with: the tool's frame at
	// the pointer, or the construction world's own where there is no pointer. It reads the stored world points
	// into that frame and passes over what the frame does not reach, which is nowhere near what it judges.
	[[nodiscard]] bool closesWallChain(const geometry::Ring& points, geometry::Vec2i64 candidate);

	class ConstructionValidator {
	  public:
		// Every millimetre it takes is in `frame`'s millimetres. `items` is the placed item index (installed items
		// and pending install targets) a cut on a built foundation is judged against; without it no cut is refused
		// for an item.
		ConstructionValidator(
			const assets::ConstraintConfig& constraints,
			const ConstructionWorld&		world,
			const world::Frame&				frame,
			const ecs::PlacedItemIndex*		items = nullptr
		)
			: constraints_(&constraints),
			  world_(&world),
			  frame_(frame),
			  items_(items) {}

		// Validate the open polygon formed by `points` with `candidate` appended.
		// Used live as the cursor moves: checks the things that must hold for the
		// NEXT vertex (spacing to the previous point, the new corner's angle, no
		// self-intersection of the open chain, edge clearance, point cap). Area is
		// not checked here (the shape isn't closed yet). `points` may be empty (the
		// first click is allowed anywhere but too close to a pole) or hold the already-committed vertices.
		[[nodiscard]] ValidationResult validatePoint(const geometry::Ring& points, geometry::Vec2i64 candidate) const;

		// Validate the closed polygon `ring` (>= 3 points, closing edge implicit)
		// against every constraint including area and overlap, and what it will be one
		// foundation with, all those of `material` it touches. Used to gate commit.
		[[nodiscard]] ValidationResult validateRing(const geometry::Ring& ring, const std::string& material) const;

		// --- Foundation Modify -----------------------------------------------

		// Whether foundation `target` takes an addition (or with `subtract`, a cut) at
		// all, from its state alone. `targetBlueprint` is its ECS mirror (null when it
		// has none): topology alone can't see deliveries, work, or a demolish order.
		//   - A pending extension is not itself modified.
		//   - Marked for demolition (either state): refused. An extension made now
		//     would hold the teardown open without being part of it.
		//   - Built: either is refused while an extension or a removal is pending
		//     (one change at a time, and the outline is frozen until it lands).
		//   - Blueprint: an addition is refused once materials are delivered or work
		//     is done; a cut is not.
		[[nodiscard]] ValidationResult
		validateModifyTarget(FoundationId target, bool subtract, const ecs::StructureBlueprint* targetBlueprint) const;

		// Live check of the chain's next point while drawing on `target`, in integer
		// millimetres: the ends as the tool landed them (geometry::attachPoint), so an
		// end on an edge is exactly the point the outline will hold. The first
		// point must land on the target's outline, on any ring of it. Every later point keeps within the
		// point cap and vertex spacing. One that lands on that ring again finishes the
		// chain, and validateModify judges the rest; any other must keep the chain a
		// simple open chain, off the ring it started on but at its start (geometry::followChain). One that lands on
		// another ring runs on, so a cut may open a courtyard. Corner angles, edge
		// clearance, area, and other foundations are judged on the outline the
		// finished chain makes.
		[[nodiscard]] ValidationResult
		validateModifyPoint(FoundationId target, const geometry::Ring& pointsMm, geometry::Vec2i64 candidateMm) const;

		// Validate the finished chain `chainMm` (integer millimetres, both ends on the
		// target's outline as the tool or the dev verb landed them) as an addition to `target`, or with `subtract` a cut from it. First
		// validateModifyTarget, then how the chain attaches (geometry::spliceChain);
		// the side it runs on must match: outside for an addition, inside for a cut.
		// The outline it leaves must pass every closed-foundation constraint (shape,
		// point cap, area, overlap and clearance against every other foundation). A cut
		// on a built foundation is refused while an installed item or a pending install
		// target meets the part it removes. First failure wins. An accepted cut lists the
		// walls and openings it takes.
		[[nodiscard]] FoundationModifyResult validateModify(
			FoundationId				   target,
			const geometry::Ring&		   chainMm,
			bool						   subtract,
			const ecs::StructureBlueprint* targetBlueprint
		) const;

		// --- Walls ----------------------------------------------------------

		// Validate the in-progress open chain `points` with `candidate` appended. Live as the cursor moves; checks the things that must
		// hold for the NEXT wall vertex: the new segment's length (>= min segment
		// length), the junction angle at the previous vertex (>= min junction
		// angle), the chain stays simple (no self-cross), and the new segment's
		// full-thickness footprint stays inside the host foundation and off a part a
		// pending removal is taking off (the first point too, BeingRemoved). A candidate
		// that closes the chain (closesWallChain) may meet the first segment at the
		// first vertex, whose corner must also clear the junction angle.
		// `points` may be empty or hold the chain so
		// far. `thickness` supplies the half-thickness mm for the footprint (the
		// WallTool resolves it from the active material+preset via
		// ConstructionRegistry::getThicknessPreset and passes it in; passing the
		// preset keeps the validator pure and testable without a loaded registry).
		// `host` is the host foundation id (kInvalidFoundation skips the containment
		// check, for the freestanding-wall future). `vertexIndex` in a failure
		// indexes into `points`+candidate (candidate is the last index).
		[[nodiscard]] ValidationResult validateWallPoint(
			const geometry::Ring&		   points,
			geometry::Vec2i64			   candidate,
			const assets::ThicknessPreset&		   thickness,
			FoundationId						   host
		) const;

		// Validate a single segment a->b standing alone: validateWallSpan, then the clearance
		// (checkWallClearance) and the seam rule (checkSeamClosures) with the segment committed. The gate for a wall
		// placed by itself.
		[[nodiscard]] ValidationResult
		validateWallSegment(geometry::Vec2i64 a, geometry::Vec2i64 b, const assets::ThicknessPreset& thickness, FoundationId host) const;

		// Every rule for a segment a->b but the two a chain takes whole, the clearance and the seam
		// rule: length, host containment, off any part being removed, X-crossing against existing wall centerlines,
		// overlap against existing wall footprints, room for the joins it makes, and the openings' clearance. Two walls
		// that join (WallJoin.h) legitimately touch and are exempt from the overlap check. The per-segment commit gate of a chain.
		[[nodiscard]] ValidationResult
		validateWallSpan(geometry::Vec2i64 a, geometry::Vec2i64 b, const assets::ThicknessPreset& thickness, FoundationId host) const;

		// The clearance rule for the walls `added` (matched to the walls of `after` they run along, so a wall a commit
		// split is the same wall), `after` being the world with them committed: every pair of walls, one of them
		// added, that don't join and stand on the same foundation or on two that don't meet at a seam, and whose
		// bands leave open ground between them narrower than the clearance. Zero is no gap (the bands touch), and so
		// is ground a wall stands in (a third wall between two partitions meeting it from either side); a corner of
		// walls joined through walls near both, at the junction angle or more and with no free end in the gap, is no
		// gap either, so long as the walls joining them stand beside where they come near. A free end is an end no other wall meets, the open end of a chain still being drawn included,
		// so the set of walls gets the same answer whatever order they were drawn in. Across a seam the seam rule
		// judges instead. The walls that matter are found by how near their centre lines come to an added wall's.
		[[nodiscard]] ClearanceVerdict checkWallClearance(const ConstructionWorld& after, const std::vector<AddedWall>& added) const;

		// The same between walls on two foundations that meet at a seam, where two back to back leave no gap.
		[[nodiscard]] ClearanceVerdict checkClearanceAcrossSeams(const ConstructionWorld& after, const std::vector<AddedWall>& added) const;

		// Cheap lower bound for a wall point that has no direction yet (a chain's first point): refuses a
		// point landing on the interior of a wall within an opening's half width plus openingMargin of
		// the opening's centre, since no trim can be less than none. `measuredValue` is the gap in meters
		// from the opening's edge to the point.
		[[nodiscard]] ValidationResult checkPointClearOfOpenings(geometry::Vec2i64 point) const;

		// The full rule for a span a->b with `thickness`'s material and preset: an opening
		// keeps its clearance from a wall junction whichever is placed first. When the span touches a wall
		// that carries an opening (an end on its interior, an end on or a pass through one of its vertices),
		// the span is committed into a copy of the world and validateOpening runs on each such opening as it
		// would stand after the commit; one that fails after (beyond a tenth of a millimetre of float round-off
		// in the split) and was valid before refuses the span. One already wrong refuses a span that takes more of
		// the room it has left at an end the span touches (at least its margin, or what it had; a new end made by a
		// split had none and takes the margin). A span whose joins have no room (checkRoomForJoins) is refused for
		// that first. An opening far enough from every contact for any trim to miss it is not revalidated, and a span
		// touching no opening costs only a scan of the openings. The result
		// carries validateOpening's `measuredValue`. Called by both wall validators with the span's ends known, so a
		// split's real band trim at the junction is the one the opening tool uses.
		[[nodiscard]] ValidationResult
		checkSpanClearOfOpenings(geometry::Vec2i64 a, geometry::Vec2i64 b, const assets::ThicknessPreset& thickness, FoundationId host) const;

		// The seam rule for the walls `added` to this validator's world, `after` being that world with them committed,
		// every wall counted as built (SeamClosure.h): every pair of walls across a seam that come within the
		// clearance with nothing closing the gap, and were not already so, refuses them (MissesNeighboursWall), and so
		// does a closure newly meeting an opening within its margin (WallEndsOnOpening). Pairs are matched to the
		// world's by their walls' lines, so a wall a commit split is the same wall. A gap at `openEnd`, the end of a
		// chain still being drawn, is not yet refused while the chain may go on to close it: a pair with a wall ending
		// there whose other wall comes within the clearance of that end, on a foundation whose outline the end is
		// within a flush wall's reach of. The refusal names the walls of `after` it found. The foundations are then joined
		// in a copy as they will be once all is built (ConstructionWorld::joinsWhole), and one that would have to be kept
		// apart refuses the walls (MissesNeighboursWall), naming none. Walls near no wall across a seam cost only that
		// scan.
		[[nodiscard]] SeamVerdict checkSeamClosures(
			const ConstructionWorld&	  after,
			const std::vector<AddedWall>& added,
			std::optional<AddedWall>	  openEnd = std::nullopt
		) const;

		// Whether any of `walls` comes within the clearance of a wall across a seam: the walls the seam rule
		// has anything to judge for.
		[[nodiscard]] bool reachesAcrossASeam(const std::vector<AddedWall>& walls) const;

	  private:
		// Either half of the clearance rule: the pairs that meet at a seam, or the rest.
		[[nodiscard]] ClearanceVerdict clearanceOf(const ConstructionWorld& after, const std::vector<AddedWall>& added, bool acrossSeams) const;

		// checkSeamClosures once `added` is known to reach across a seam.
		[[nodiscard]] SeamVerdict
		judgeSeams(const ConstructionWorld& after, const std::vector<AddedWall>& added, std::optional<AddedWall> openEnd) const;

	  public:
		// --- Openings -------------------------------------------------------

		// Validate placing an opening of `type` (material `material`) on wall
		// `segment` at centerline parameter `t` in [0,1] (measured v0->v1). The
		// per-opening placement gate for the OpeningTool (Epic F): the segment must
		// exist and be a wall, the type and material must be known, t must be in
		// range, the segment's trimmed band (openingRange) must be long enough to host
		// width + 2*margin, the opening's near edges must clear `openingMargin` from
		// each end of that band, and the opening's [t-half/L, t+half/L] interval must
		// not overlap (within the inter-opening margin) any opening already on the
		// SAME segment, nor come within the margin of where a seam closure meets the wall (OpeningOntoWall, every
		// wall counted as built). Width is resolved from the registry's OpeningTypeDef (passing
		// the type name keeps the validator reading config the same way
		// validateWallSegment does for existing-wall thickness). First failure is reported with the measured
		// value; the result's vertexIndex/otherIndex are unused for openings. `thicknessPreset` is the
		// opening's own thickness: it must name an opening thickness preset, and one no thicker than the
		// wall's (openingFitsWall), checked before where on the wall the opening sits. `ignore` names an opening
		// already in the world to leave out of the overlap check (revalidating it where it stands).
		[[nodiscard]] ValidationResult validateOpening(
			SegmentId		   segment,
			float			   t,
			const std::string& type,
			const std::string& material,
			const std::string& thicknessPreset,
			OpeningId		   ignore = kInvalidOpening
		) const;

		// What a tool or a dev verb places an opening by: validateOpening, and the foundation it is on still joins those it
		// touches whole with the opening there (ConstructionWorld::joinsWhole), else OpeningOntoWall.
		[[nodiscard]] ValidationResult validateNewOpening(
			SegmentId		   segment,
			float			   t,
			const std::string& type,
			const std::string& material,
			const std::string& thicknessPreset
		) const;

		// --- Parts being removed ---------------------------------------------
		// The tools judge these through the validators above; the dev verbs, which skip the shape rules, call them
		// directly, so nothing is committed onto a part being removed by any caller.

		// Whether the full-thickness band of centerline a->b (integer mm) shares area with a part a pending
		// removal is taking off a foundation.
		[[nodiscard]] bool
		bandMeetsRemoval(const geometry::Vec2i64& a, const geometry::Vec2i64& b, std::int64_t halfThicknessMillimeters) const;

		// BeingRemoved when foundation outline `region` (integer mm) newly touches the outer edge of a part another
		// foundation's pending removal is taking off. `changing` is the foundation `region` would replace (its touches
		// already made do not count), kInvalidFoundation for a new one.
		[[nodiscard]] ValidationResult checkClearOfRemovals(const geometry::RegionRings& region, FoundationId changing) const;

		// Whether every point is ground where things are built, away from the poles (BuildableGround.h).
		[[nodiscard]] ValidationResult checkClearOfPole(const geometry::Ring& points) const;

	  private:
		// Whether every wall joined to the span a->b, itself included, is still longer than its corners and junctions
		// cut from it once the span is committed (roomForJoins): Ok, or the code for what ran out. `contacts` are the
		// span's with the world's walls. A wall already out of room as it stands is not this span's doing.
		[[nodiscard]] ValidationCode checkRoomForJoins(
			const geometry::Vec2i64&		a,
			const geometry::Vec2i64&		b,
			const assets::ThicknessPreset&	thickness,
			const std::vector<WallContact>& contacts
		) const;

		// The openings checkSpanClearOfOpenings has to look at, and its rule for them once the joins have room.
		[[nodiscard]] std::vector<OpeningId> openingsNearSpan(
			geometry::Vec2i64				spanStart,
			geometry::Vec2i64				spanEnd,
			const assets::ThicknessPreset&	thickness,
			const std::vector<WallContact>& contacts
		) const;
		[[nodiscard]] ValidationResult checkOpeningsKeepClearance(
			geometry::Vec2i64			   spanStart,
			geometry::Vec2i64			   spanEnd,
			const assets::ThicknessPreset& thickness,
			FoundationId				   host,
			const std::vector<OpeningId>&  openings
		) const;

		// Shared ring-shape checks (spacing, angle, simplicity, clearance) over a
		// quantized ring. `closed` selects whether the implicit closing edge and
		// the wrap-around corner/spacing are included.
		// `stood` are outlines already taken: what `ring` has from one of them is not measured again.
		[[nodiscard]] ValidationResult
		checkShape(const geometry::Ring& ring, bool closed, const std::vector<geometry::RegionPolygon>& stood = {}) const;
		[[nodiscard]] ValidationResult
		checkSpacing(const geometry::Ring& ring, bool closed, const std::vector<geometry::RegionPolygon>& stood = {}) const;
		[[nodiscard]] ValidationResult
		checkAngles(const geometry::Ring& ring, bool closed, const std::vector<geometry::RegionPolygon>& stood) const;
		[[nodiscard]] ValidationResult checkSimple(const geometry::Ring& ring, bool closed) const;
		[[nodiscard]] ValidationResult
		checkEdgeClearance(const geometry::Ring& ring, bool closed, const std::vector<geometry::RegionPolygon>& stood) const;

		// checkShape of every ring, a hole's corners and edges judged as the outer ones are, then the ground between two
		// rings, and the open ground in each hole. The indexes a failure names are the outer ring's.
		[[nodiscard]] ValidationResult
		checkRegionShape(const geometry::RegionRings& region, const std::vector<geometry::RegionPolygon>& stood = {}) const;

		// Every constraint a closed foundation outline of `material` must meet: shape,
		// area, overlap + clearance against every committed foundation except
		// `ignore` (the foundation being edited), and no touch on the outer edge of a
		// part another foundation's pending removal is taking off. Shared by
		// validateRing and validateModify so a drawn foundation and a modified one obey
		// one rule. The point cap is what is drawn at once, not the outline's: joined
		// foundations have as many corners as they come to.
		[[nodiscard]] ValidationResult
		checkOutline(geometry::RegionPolygon outline, const std::string& material, FoundationId ignore) const;
		// The outline `region` will have with everything of `material` it touches once all is built (joinedOutline), and whether
		// one structure reaches it all. `replaces` is the foundation whose outline `region` is, if any, and `judged` the
		// outline checkOutline took.
		[[nodiscard]] ValidationResult checkJoined(
			const geometry::RegionRings& region,
			const std::string&			 material,
			FoundationId				 replaces,
			const geometry::RegionRings& judged
		) const;
		// The outlines there would be of what stands alone: each group of the floors in `joined` that touch, and `replaces`.
		[[nodiscard]] std::vector<geometry::RegionPolygon>
		outlinesWithout(const JoinedOutline& joined, const std::string& material, FoundationId replaces) const;

		// Whether `point`, an end of a Modify chain on `ring`, is off every corner but closer than the
		// minimum vertex spacing to one: the outline it makes would refuse it as points too close.
		[[nodiscard]] bool attachNearCorner(const geometry::Ring& ring, const geometry::Vec2i64& point) const;

		// Is the full-thickness band of centerline a->b (integer mm) entirely inside
		// host foundation `host`? True when host is kInvalidFoundation (no host to
		// contain it). False if the host id is unknown.
		[[nodiscard]] bool bandContainedInFoundation(
			const geometry::Vec2i64& a,
			const geometry::Vec2i64& b,
			std::int64_t			 halfThicknessMillimeters,
			FoundationId			 host
		) const;

		const assets::ConstraintConfig*			constraints_;
		const ConstructionWorld*				world_;
		world::Frame							frame_;
		const ecs::PlacedItemIndex*				items_;
		// The world's own seams, every wall counted, worked out once for every judgement against it: the world must
		// not change while the validator lives.
		mutable std::optional<SeamState> seamsBefore_;
	};

} // namespace construction
