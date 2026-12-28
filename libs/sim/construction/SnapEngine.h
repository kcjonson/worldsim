#pragma once

// SnapEngine
//
// Cursor snapping for the foundation drawing tool (building-construction D11).
// Pure logic, engine-lib so the snap math is unit-testable without the app.
// Given the raw cursor, the in-progress polygon, and the closed shapes standing (SnapShapes.h),
// it returns a snapped point plus a kind tag the tool uses for visual feedback. The wall and opening
// snaps read the walls of a ConstructionWorld besides.
//
// Every point it takes and returns is metres in one world::Frame, the tool's frame at the
// pointer (world-coordinates section 4), and every millimetre is that frame's: the stored
// geometry is read into it, and what the frame does not reach is skipped, being nowhere
// near the pointer. A point it builds from stored geometry (a wall or edge foot, an inset
// corner, a crossing of the inset ring, a guide crossing, a guide squared onto an edge, a
// length or angle step from a placed point, and every move after) carries that construction
// in its result: the stored point it is built from, read in the frame, and the millimetres from it. It commits
// as that point plus the rounded difference (committedPoint), so it is the same millimetre
// point whatever frame builds it, and every later step reads it in double precision
// (constructedPoint), not as the float the preview draws. A placed point the engine is
// given is a millimetre point, so it reads it as that (placedMeters).
//
// Snap priority (most specific first, matching the design's "endpoints >
// vertices > points-on-segments > edges" stack, narrowed to the targets the
// foundation tool needs): origin-close > existing vertex > existing edge (squared
// by a shape guide) > guides > angle snap relative to the previous segment > raw.
//
// Guides (D12) are lines from three sources, the shape being drawn, nearby buildings,
// and north and south, captured near the cursor, merged, crossed, and ranked; the steps
// are in SnapGuidesDetail.h. A guide result within the close radius of the first point
// closes onto it. Guides and the angle step follow the player's DrawingAids and are
// suppressed when `freeform` is set (the tool maps this to holding Alt, per the design).
// Vertex and edge snapping to existing geometry are always on; they are the zero-gap
// adjacency the clearance rule depends on, not a stylistic nicety.
//
// The length step (SnapLengthsDetail.h) runs last, and only where the point can still
// slide along a line: a single guide, the angle step's ray, or the raw direction from the
// previous point. There a common length that catches sets the segment's length, else the
// length rounds to the increment, each behind its DrawingAids switch. It never moves a
// point something else fixed: a close onto the first point, a vertex, edge, wall endpoint,
// or wall segment hit, or a crossing (unless commonLengthBeatsCrossing holds and a common
// length catches on one of its two lines), and nothing under freeform. It follows the
// guide, angle, and raw stages because they choose the line; a length only slides the
// point along it, so it can never change which line won.
//
// Snap radii and the angle increment come from assets::SnappingConfig
// (D10); the engine does not hardcode them.
//
// Walls (Epic D phase 2). Walls draw as a polyline chain, not a closed polygon,
// so they get their own entry point snapWall() rather than a mode flag on snap():
// the two tools differ in more than snapping (inset foundation hits, an extra pair
// of snap targets, a hit-target id the WallTool reads), so keeping them separate
// keeps the foundation path provably unchanged. The wall snap priority is the
// design's full stack, led by the same origin-close as snap() once the chain has
// kMinClosingWallChainPoints points:
//   origin-close > wall endpoint (existing wall vertex) > foundation vertex >
//   point along an existing wall segment (T-junction anywhere) >
//   foundation edge > guides > angle snap off the previous chain point > raw.
// The segment and edge hits are squared by a chain guide, as the foundation edge is.
// A wall endpoint and a foundation vertex are both "vertex" targets but the wall
// endpoint wins so a chain continues/joins an existing wall in preference to
// merely landing on a foundation corner. The snapped point of an endpoint or
// segment hit is a millimetre point, so it round-trips exactly back through
// nearestMillimeter when the WallTool commits it (determinism: the committed vertex
// is exact, and segmentAt's tie-break is the highest id).

#include "ConstructionWorld.h"
#include "DrawingAids.h"
#include "SnapShapes.h"

#include <assets/ConstructionRegistry.h>

#include <core/Vec2i64.h>
#include <cedar/math/Types.h>

#include <world/coordinates/Frame.h>

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace construction {

	namespace snap_guides {
		struct GuideContext;
		struct GuideStudy;
	} // namespace snap_guides

	namespace snap_lengths {
		struct LengthStep;
	} // namespace snap_lengths

	enum class SnapKind {
		None,		   // raw cursor, no snap applied
		Angle,		   // snapped onto an angle increment off the previous segment
		Vertex,		   // snapped onto an existing shape's vertex
		Edge,		   // snapped onto the nearest point of an existing shape's edge
		Origin,		   // within originClose radius of the first point: closes the shape
		WallEndpoint,  // snapped onto an existing wall vertex (endpoint/junction)
		WallSegment,   // snapped onto the nearest point along an existing wall segment (a T-junction)
		GuideLine,	   // locked onto one guide line
		GuideCrossing, // snapped to the crossing of two guide lines; point is the crossing
	};

	/// Where a guide's direction comes from.
	enum class GuideSource {
		DrawnShape,		 // the shape being drawn
		NearbyStructure, // an existing building or wall near the cursor
		NorthAndSouth,	 // north and south, and east and west, by the frame
	};

	/// How a guide runs relative to its source direction. AngleStep is the angle
	/// snap's ray from the previous point, at a step off its reference: a ray to the
	/// snapped point, not a line through a node.
	enum class GuideRelation {
		Parallel,
		Perpendicular,
		AngleStep,
	};

	/// One guide the preview draws, from its node to the snapped point.
	struct SnapGuide {
		::cedar::Vec2 from{0.0F, 0.0F}; // the guide's node; a right-angle marker sits here
		::cedar::Vec2 to{0.0F, 0.0F};	 // the snapped point
		GuideSource		   source = GuideSource::DrawnShape;
		GuideRelation	   relation = GuideRelation::Parallel;
		bool			   rightAngle = false;
		::cedar::Vec2 rightAngleEdgeDirection{0.0F, 0.0F}; // unit, from `from` along the perpendicular edge
		// Measured from the guide's own node; it is the segment's length only when throughPreviousPoint.
		// It is |to - from|, except after an angle step with a length snap, where it is the snapped length itself
		// (the snapped point is stored as a float, so far from the frame's origin the measured distance can
		// differ from the snapped length by the point's float rounding, about a tenth of a millimeter 1 km out).
		float distanceFromNodeMeters = 0.0F;
		// True when the node is within 1 mm of the last placed point: with one point placed a guide
		// through it is true, with three or more a guide through the FIRST point is false.
		bool throughPreviousPoint = false;
	};

	inline constexpr std::size_t kMaxSnapGuides = 2;

	/// What the length step did to the point (D12, The length step).
	enum class LengthSnapKind {
		None,			   // nothing: no length rule ran, or none moved the point
		Rounded,		   // the segment's length rounded to the increment
		RoundedAlongGuide, // the distance along a guide from its node rounded to the increment
		CommonLength,	   // the segment's length set to a kept common length
	};

	/// An edge whose length a common length came from: an earlier edge of the shape, a
	/// foundation ring edge (in the wall tool between inset corners), or a wall segment.
	struct LengthEdge {
		::cedar::Vec2 start{0.0F, 0.0F};
		::cedar::Vec2 end{0.0F, 0.0F};
	};

	// The result's bounds, so a snap never allocates. Every kept length is reported: the
	// engine keeps at most this many whatever commonLengthMaxCount says, and the validator
	// refuses more. Matched edges are capped too, and normal play reaches it (eight square
	// shacks in range give one 32-edge group): past it the lowest-priority edges are left
	// out, and only the ticks miss them.
	inline constexpr std::size_t kMaxReportedCommonLengths = static_cast<std::size_t>(assets::kMaxCommonLengthCount);
	inline constexpr std::size_t kMaxMatchedLengthEdges = 32;

	// Frame millimetres as frame metres, in double and in float.
	[[nodiscard]] geometry::Vec2d			 metersOf(const geometry::Vec2i64& millimeters);
	[[nodiscard]] ::cedar::Vec2				 metersFloatOf(const geometry::Vec2i64& millimeters);
	[[nodiscard]] std::vector<::cedar::Vec2> metersFloatOf(const geometry::Ring& millimeters);

	// Frame metres as the nearest frame millimetre, ties up. Right for a point only the pointer put there; a point
	// built from stored vertices rounds its difference from one of them instead (world::rounded).
	[[nodiscard]] geometry::Vec2i64 nearestMillimeter(::cedar::Vec2 meters);
	[[nodiscard]] geometry::Vec2i64 nearestMillimeter(geometry::Vec2d meters);
	[[nodiscard]] geometry::Ring	nearestMillimeters(const std::vector<::cedar::Vec2>& meters);

	// A placed point (a millimetre point carried as a float) in double metres, exactly as it was placed.
	[[nodiscard]] geometry::Vec2d placedMeters(::cedar::Vec2 placedPoint);

	// Frame metres as frame millimetres, unrounded.
	[[nodiscard]] geometry::Vec2d unroundedMillimeters(::cedar::Vec2 meters);

	// A snapped point built from stored geometry: the stored point `from`, in the frame's millimetres, and the double
	// millimetres from it.
	struct SnapConstruction {
		geometry::Vec2i64 from;
		geometry::Vec2d	  offsetMillimeters;
	};

	struct SnapResult {
		::cedar::Vec2 point{0.0F, 0.0F};
		SnapKind		   kind = SnapKind::None;

		// How the point is built from stored geometry, for any point not simply where the pointer is. `point` is
		// it as a float, for the preview.
		std::optional<SnapConstruction> construction;

		// The guides behind the snap: one for a GuideLine, an Angle snap, or an Edge or
		// WallSegment hit squared by a guide; two for a GuideCrossing; an Origin from the
		// guide step keeps its guides; none otherwise. A guide whose cursor sits exactly on its node
		// has from == to and draws nothing.
		std::array<SnapGuide, kMaxSnapGuides> guides{};
		std::size_t							  guideCount = 0;

		// Wall hit target, read by the WallTool to commit into ConstructionWorld:
		//   kind == WallEndpoint -> hitVertex is the existing vertex the chain
		//     joins (the tool passes its exact pos to commitSegment so endpoints
		//     merge by exact integer equality, continuing/joining the wall graph).
		//   kind == WallSegment  -> hitSegment is the segment the snapped point
		//     lands on; the point is on that segment's interior, so commitSegment
		//     will split it into a T-junction. The tool detects "this point makes a
		//     T-junction" by hitSegment != kInvalidSegment.
		// Both are the invalid sentinel for every other (and every foundation) kind.
		SegmentId hitSegment = kInvalidSegment;
		VertexId  hitVertex = kInvalidVertex;

		// What the preview marks beside the snapped point, read by no rule: for an Edge or WallSegment
		// hit squared by a guide, the plain foot it moved from; for the wall tool's foundation-corner hit,
		// the raw corner the inset point sits in from.
		std::optional<::cedar::Vec2> footPoint;
		std::optional<::cedar::Vec2> rawCorner;

		// The length step's report. Nothing on screen reads these fields yet (the look slice does).
		// lengthMeters is the length it set, measured from lengthFrom:
		// the previous point, or for RoundedAlongGuide the guide's node (guides[0].from).
		LengthSnapKind	   lengthSnap = LengthSnapKind::None;
		float			   lengthMeters = 0.0F;
		::cedar::Vec2 lengthFrom{0.0F, 0.0F};
		// With CommonLength, the matched group's edges, highest priority first, for the ticks.
		std::array<LengthEdge, kMaxMatchedLengthEdges> matchedEdges{};
		std::size_t									   matchedEdgeCount = 0;
		// The kept common lengths, best first, so a label can show "=" on a match. Empty
		// when common lengths are off or freeform.
		std::array<float, kMaxReportedCommonLengths> commonLengths{};
		std::size_t									 commonLengthCount = 0;

		// True when the snap closes the polygon onto its origin (kind == Origin):
		// the tool reads this to know a click commits.
		[[nodiscard]] bool closesShape() const { return kind == SnapKind::Origin; }
	};

	// Result of an opening snap: the wall segment (blueprint or built) the cursor snapped to, the
	// centerline parameter t (clamped so an opening of the queried width honors the
	// end margins), and the snapped point in frame meters (centerline at t) for the ghost
	// preview. `valid` is false when no wall is within the snap radius or every one
	// there is too short to fit the opening; the other fields are unspecified then.
	// A valid snap may be on a wall validateOpening refuses. The OpeningTool reads
	// `segment` + `t` to commit and `point` to draw.
	struct OpeningSnap {
		SegmentId		   segment = kInvalidSegment;
		float			   t = 0.0F;
		::cedar::Vec2 point{0.0F, 0.0F};
		bool			   valid = false;
	};

	// Outer-face-flush alignment (design "Alignment": walls snapped to a foundation
	// edge align outer-face-flush, so the full thickness sits ON the foundation and
	// the foundation never lips outside the building). Returns the centerline corner
	// for `ring`'s vertex `vertexIndex`, offset INWARD to the mitered meeting point of
	// the two incident edges' inset lines. Two perimeter walls that share this corner
	// resolve to the identical point, so they join at one vertex on commit: this is the one
	// computation of that point, in the integer millimetres a wall vertex is stored in, for
	// the corner catch, the edge bands, the guides, the common lengths, and the edge fill.
	// The interior side is found exactly via point-in-polygon so the ring's winding doesn't
	// matter. A small fixed safety bias (kept inside the offset, applied to every edge)
	// absorbs the millimeter rounding that would otherwise push a diagonal edge's outer band
	// corner just outside the ring; on axis-aligned edges, which have no rounding, it just
	// seats the corner a flat ~2 mm inside. halfThicknessMm <= 0 or a degenerate ring
	// returns the corner unchanged. With an outline that has holes, the corner is of ring `ringIndex` of it (0 the
	// outer), and inward is onto the floor from a hole's edge too.
	[[nodiscard]] geometry::Vec2i64
	outerFaceFlushCorner(const geometry::Ring& ring, std::size_t vertexIndex, std::int64_t halfThicknessMm);
	[[nodiscard]] geometry::Vec2i64 outerFaceFlushCorner(
		const geometry::RegionRings& outline, std::size_t ringIndex, std::size_t vertexIndex, std::int64_t halfThicknessMm
	);

	// The frame millimetre point a click on `result` places: its construction's point plus the rounded difference,
	// the same world point in every frame, or the millimetre nearest a point only the pointer put there. The tool
	// makes it a world point with Frame::point.
	[[nodiscard]] geometry::Vec2i64 committedPoint(const SnapResult& result);

	// The result's point in frame metres, in double precision: from its construction when it has one.
	[[nodiscard]] geometry::Vec2d constructedPoint(const SnapResult& result);

	/// An existing shape's corner near the cursor: the raw ring vertex, which
	/// shape, which of its rings (0 the outer, then its holes) and which vertex of
	/// that ring, and how far it is from the cursor.
	struct ShapeCornerHit {
		::cedar::Vec2 point{0.0F, 0.0F};
		ShapeKey		   shape;
		std::size_t		   ringIndex = 0;
		std::size_t		   vertexIndex = 0;
		float			   distanceMeters = 0.0F;
		geometry::Vec2i64  corner; // the ring vertex, in frame millimetres
	};

	/// An existing shape's edge near the cursor: the foot of the cursor on edge
	/// `edgeIndex` of ring `ringIndex` (ring[edgeIndex] to the next vertex), clamped to the edge.
	struct ShapeEdgeHit {
		::cedar::Vec2 point{0.0F, 0.0F};
		ShapeKey		   shape;
		std::size_t		   ringIndex = 0;
		std::size_t		   edgeIndex = 0;
		float			   distanceMeters = 0.0F;
		SnapConstruction   foot; // the foot, built from the edge's start; `point` is it as a float
	};

	/// The nearest ring vertex of `shapes` within `radiusMeters` of `cursor`, holes' corners
	/// as the outer ones, of the shape `only` alone when given. Ties go to the later shape in the list's
	/// order, then the later ring, then the later vertex. The snap engine's corner rule uses this.
	[[nodiscard]] std::optional<ShapeCornerHit>
	nearestShapeCorner(const SnapShapes& shapes, ::cedar::Vec2 cursor, float radiusMeters, std::optional<ShapeKey> only = std::nullopt);

	/// The nearest point on a ring edge of `shapes` within `radiusMeters` of `cursor`,
	/// with the same tie rule as nearestShapeCorner. The snap engine's edge rule
	/// uses this.
	[[nodiscard]] std::optional<ShapeEdgeHit>
	nearestShapeEdge(const SnapShapes& shapes, ::cedar::Vec2 cursor, float radiusMeters, std::optional<ShapeKey> only = std::nullopt);

	/// How far from the pointer a shape can be, by its box, and still bear on where the first point of an outline snaps.
	/// Infinity where common lengths are read from every building.
	[[nodiscard]] double firstPointSnapReachMeters(const assets::SnappingConfig& snapping);

	/// The foundations a wall-tool pointer could put a point on: each one under it, or with a corner
	/// within the vertex snap radius or an edge within the edge snap radius of it, in ascending id.
	[[nodiscard]] std::vector<FoundationId>
	foundationsInReach(const ConstructionWorld& world, const world::Frame& frame, ::cedar::Vec2 pointer, const assets::SnappingConfig& snapping);

	/// The foundation a wall-tool pointer names, among `among` (all foundations when empty): the one
	/// under it, else the one whose corner is nearest within the vertex snap radius, else the one whose
	/// edge is nearest within the edge snap radius; distances in double, a tie to the lowest id. Where
	/// two foundations meet this decides only which side the pointer is on, never by float noise.
	/// Invalid when none is in reach.
	[[nodiscard]] FoundationId pointedFoundation(
		const ConstructionWorld&		  world,
		const world::Frame&				  frame,
		::cedar::Vec2					  pointer,
		const assets::SnappingConfig&	  snapping,
		const std::vector<FoundationId>& among
	);

	/// Everything a snap reads besides the placed points and the cursor.
	struct SnapInput {
		DrawingAids aids;
		bool		freeform = false; // Alt: drop the guides and the angle step
		// Overrides the configured origin-close radius when non-negative; the tools pass
		// a zoom-stable radius so the close stays reachable when zoomed out.
		float originCloseRadiusMeters = -1.0F;
		// The wall tool's half-thickness, by which foundation corner and edge hits are
		// inset for outer-face-flush alignment. Unused by snap().
		std::int64_t wallHalfThicknessMm = 0;
		// The foundation the wall chain belongs to. When set, foundation corner and edge hits come from
		// it alone, wall endpoint and segment hits from the walls hosted on it alone, and the band moves and
		// the settle onto an inset corner or wall end keep to it (a helper's point off it moves nowhere), so
		// a neighbour sharing an edge or a corner never takes the point. Unused by snap().
		FoundationId wallFoundation = kInvalidFoundation;
		// The constraints' point limit. A wall chain has no cap, so its guides use its first
		// point and its most recent maxPoints - 1. Unused by snap().
		int maxPoints = assets::ConstraintConfig{}.maxPoints;
		// The constraints' shortest wall segment: a wall point moved off a foundation edge never
		// comes nearer the previous point than this. Unused by snap().
		std::int64_t minSegmentLengthMm = assets::ConstraintConfig{}.minSegmentLengthMm;
		// The constraints' sharpest foundation corner and wall junction, the lesser of which bounds how
		// far a wall point moves out of a foundation edge's band. Unused by snap().
		float minCornerAngleDegrees = assets::ConstraintConfig{}.minCornerAngleDegrees;
		float minWallJunctionAngleDegrees = assets::ConstraintConfig{}.minWallJunctionAngleDegrees;
		// The constraints' clearance between walls that don't join: a wall end goes onto a wall's end from no
		// farther than this. Unused by snap().
		std::int64_t minParallelClearanceMm = assets::ConstraintConfig{}.minParallelClearanceMm;
	};

	class SnapEngine {
	  public:
		// Works in the shapes' frame.
		SnapEngine(const assets::SnappingConfig& snapping, const SnapShapes& shapes)
			: snapping_(&snapping),
			  shapes_(&shapes) {}
		// The engine points at both, so one built on the spot would be gone before the first snap.
		SnapEngine(const assets::SnappingConfig&& snapping, const SnapShapes& shapes) = delete;
		SnapEngine(const assets::SnappingConfig& snapping, const SnapShapes&& shapes) = delete;

		// Snap `cursor` given the points already placed (`points`).
		// Priority: origin-close (3+ points, regardless of freeform) > shape
		// vertex > shape edge (squared) > guides > angle step > raw.
		[[nodiscard]] SnapResult
		snap(const std::vector<::cedar::Vec2>& points, ::cedar::Vec2 cursor, const SnapInput& input) const;

		// Wall-chain snap. `points` is the in-progress polyline, `world` what the walls stand in, whose
		// foundations the shapes are.
		// Priority: origin-close > wall endpoint > foundation vertex >
		// point-on-wall-segment (T-junction, squared) > foundation edge (squared) > guides >
		// angle step off the previous chain point > raw. Origin-close needs
		// kMinClosingWallChainPoints points, is skipped under freeform, and returns the
		// chain's first point exactly. The result's hitVertex/hitSegment tell the
		// WallTool what to commit against. Foundation-vertex and foundation-edge hits
		// are inset by the input's half-thickness (see outerFaceFlushCorner), so a wall
		// traced along the perimeter sits ON the foundation; wall-endpoint and
		// T-junction hits snap to the existing wall graph exactly and are never inset.
		// A point an edge hit, guide, angle step, or length step leaves in a foundation edge's
		// band (nearer the edge than its inset line, or past it with the wall's band meeting a
		// wall flush along that edge; on the edge hit's own foundation, else the one the point
		// is on, else, for a point a helper carried just off it, the one under the pointer)
		// moves along its own line onto that inset line, where a wall along the edge can start
		// or end. An
		// edge the line runs along doesn't count. A crossing whose first line can't take it
		// tries its second; failing both, a point in the bands of two adjoining edges goes to
		// their inset corner, reported as a corner catch. A move is made only when the new
		// point is on the same foundation, in no band, within the reach the sharpest allowed
		// corner or junction needs, and ahead of the previous point by a whole segment;
		// otherwise the point stays and the validator judges it. Then an edge hit or a helper
		// result within the flush safety of an inset corner becomes that corner, and one of
		// these or a corner catch beside an existing wall vertex (a free end, a room corner, a
		// T's junction) on the same foundation, other than the previous point, becomes that
		// vertex, as a wall endpoint: from within both walls' half thicknesses and the edge
		// catch, but no farther than the clearance, or from within the new wall's half
		// thickness alone when the end already rests on a wall or the wall to the vertex would
		// cross one or lie along one. Never moved: wall
		// endpoints, points on walls, the close onto the first point, and a raw pointer
		// nothing snapped. With input.wallFoundation set, every foundation and wall hit is
		// that foundation's and every move keeps to it.
		[[nodiscard]] SnapResult snapWall(
			const ConstructionWorld&		  world,
			const std::vector<::cedar::Vec2>& points,
			::cedar::Vec2					  cursor,
			const SnapInput&				  input
		) const;

	  private:
		// Whether `cursor` is within the origin-close radius of the first point, once
		// `points` holds at least `minPoints`. A negative `radiusMeters` uses the config.
		[[nodiscard]] bool snapToOrigin(
			const std::vector<::cedar::Vec2>& points,
			::cedar::Vec2					   cursor,
			std::size_t							   minPoints,
			float								   radiusMeters
		) const;

		// Nearest existing WALL vertex within vertexSnapRadius, an end of a wall hosted on `foundation` when one is given. On a
		// hit, `out` is the snapped point and `outVertex` the vertex id (so the chain joins it exactly).
		[[nodiscard]] bool snapToWallVertex(
			const ConstructionWorld& world,
			::cedar::Vec2			 cursor,
			FoundationId			 foundation,
			::cedar::Vec2&			 out,
			VertexId&				 outVertex
		) const;

		// Nearest point on any existing wall segment's interior within edgeSnapRadius, of a wall hosted
		// on `foundation` when one is given. On a hit, `out` is the projected point and `outSegment` the
		// segment id (so the tool knows the commit will split it into a T-junction). Endpoints are
		// excluded: those are wall-vertex hits, which win on priority anyway.
		[[nodiscard]] bool snapToWallSegment(
			const ConstructionWorld& world,
			::cedar::Vec2			 cursor,
			FoundationId			 foundation,
			::cedar::Vec2&			 out,
			SegmentId&				 outSegment
		) const;

		// Angle-snap the segment (prev -> cursor) onto the nearest multiple of the
		// configured increment, measured relative to the previous segment when one
		// exists, else to the edge the point is on, else to the frame's +x axis. Distance along the ray is
		// kept, then the length step runs along it. None when the cursor is on the
		// previous point or the increment is not positive.
		[[nodiscard]] std::optional<SnapResult> snapAngle(
			const std::vector<::cedar::Vec2>& points,
			::cedar::Vec2					   cursor,
			const snap_guides::GuideContext&	   context,
			snap_guides::GuideStudy&			   study,
			const snap_lengths::LengthStep&		   lengths
		) const;

		// The guide step's winner, if any: a GuideLine or GuideCrossing, or Origin when it
		// lands within the close radius of the first point once `points` holds
		// `minClosePoints`. A single line then takes the length step; a crossing keeps its
		// point unless commonLengthBeatsCrossing holds and a common length catches.
		[[nodiscard]] std::optional<SnapResult> alignToGuides(
			const snap_guides::GuideContext& context,
			const snap_guides::GuideStudy&	 study,
			const snap_lengths::LengthStep&	 lengths,
			std::size_t						 minClosePoints,
			float							 originCloseRadiusMeters
		) const;

		// The rules shared by snap() and snapWall() after the geometry hits: the guides,
		// then the angle step, then the raw cursor, each as the aids and freeform allow.
		[[nodiscard]] SnapResult snapToHelpers(
			const std::vector<::cedar::Vec2>& points,
			::cedar::Vec2					   cursor,
			const SnapInput&					   input,
			const snap_guides::GuideContext&	   context,
			snap_guides::GuideStudy&			   study,
			const snap_lengths::LengthStep&		   lengths,
			std::size_t							   minClosePoints
		) const;

		// snap()'s and snapWall()'s rules, first that applies wins; the callers add the
		// kept common lengths.
		[[nodiscard]] SnapResult polygonRules(
			const std::vector<::cedar::Vec2>& points,
			::cedar::Vec2					  cursor,
			const SnapInput&				  input,
			const snap_guides::GuideContext&  context,
			const snap_lengths::LengthStep&	  lengths
		) const;
		// Last for a wall's point, whatever rule gave it: an end that comes to a wall's face joins that wall, as if it had
		// snapped to it (faceUnderEnd), and a length or a guide that brought it there gives way.
		[[nodiscard]] SnapResult ontoTheFaceItMeets(
			const ConstructionWorld&		  world,
			const SnapResult&				  result,
			const std::vector<::cedar::Vec2>& points,
			const SnapInput&				  input
		) const;
		[[nodiscard]] SnapResult wallRules(
			const ConstructionWorld&		  world,
			const std::vector<::cedar::Vec2>& points,
			::cedar::Vec2					  cursor,
			const SnapInput&				  input,
			const snap_guides::GuideContext&  context,
			const snap_lengths::LengthStep&	  lengths
		) const;

		// What a guide study reads for this call; `walls` for the wall tool, null for a polygon.
		[[nodiscard]] snap_guides::GuideContext guideContext(
			const std::vector<::cedar::Vec2>& points,
			::cedar::Vec2					  cursor,
			const SnapInput&				  input,
			const ConstructionWorld*		  walls
		) const;

		const assets::SnappingConfig* snapping_;
		const SnapShapes*			  shapes_;
	};

	// Opening snap (Epic F). Find the nearest wall segment, blueprint or built, whose centerline
	// passes within edgeSnapRadius of `cursor`, project the cursor onto it, and
	// return the placement for an opening of `openingWidthMeters`. t is clamped to
	// openingRange (OpeningGeometry.h), the range the validator accepts: the end
	// margins from openingMargin config, measured from each end of the wall's
	// band as its corners trim it. A wall too short to fit the opening is skipped,
	// and a farther wall may win. Returns valid=false if no wall in range is left.
	// Reads segments() in stable order; ties keep the lowest-id segment.
	[[nodiscard]] OpeningSnap snapOpening(
		const ConstructionWorld&	  world,
		const world::Frame&			  frame,
		const assets::SnappingConfig& snapping,
		::cedar::Vec2				  cursor,
		float						  openingWidthMeters
	);

} // namespace construction
