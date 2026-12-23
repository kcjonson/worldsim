#pragma once

#include "../boolean/RingBoolean.h"
#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Wall-band offsetting and junction trimming (building-construction D8: "Wall
// bands and junctions"). A wall centerline segment becomes a rectangular band
// offset by its half-thickness; where segments meet at a shared vertex the
// bands are trimmed back and the gap is filled by a junction polygon so the
// union tiles the wall area with no overlap and no gap. Overlap matters because
// translucent blueprint rendering double-draws any overlapping region (D8), so
// trimmed tiling is the plan of record, not naive band overlap.
//
// All geometry is integer millimeters (Vec2i64). The only inexactness is the
// rounding of perpendicular offsets and miter apexes to the nearest mm; the
// tiling guarantee is exact because the junction polygon reuses the exact
// rounded band corner points rather than recomputing them.

namespace geometry {

	// A span of a wall's centerline left open (a door or window), in mm from the
	// segment's `a` end. The same span on the segment listed b to a, length L, is
	// {round(L - toMm), round(L - fromMm)}, and resolves identically.
	struct WallGap {
		std::int64_t fromMm = 0;
		std::int64_t toMm	= 0;
	};

	// A wall centerline segment with its per-segment half-thickness. Thickness is
	// per segment (presets like 0.2 m / 0.4 m -> 100/200 mm half), so two segments
	// at one junction may differ. `a` and `b` are the centerline endpoints.
	struct WallSegment {
		Vec2i64		 a;
		Vec2i64		 b;
		std::int64_t halfThicknessMm = 0;
	};

	// One edge of the joined wall shape's boundary, with the wall on its left.
	// `index` is the segment the edge belongs to, so a renderer can stroke it in
	// that segment's style.
	struct OutlineEdge {
		Vec2i64		from;
		Vec2i64		to;
		std::size_t index = 0;
	};

	// Outcome of a band/junction build: Ok, or the first thing in the way of
	// mitering every corner. The validator refuses a new wall that makes one
	// (building-construction D4); walls already standing are drawn all the same,
	// plainly where the corner is (resolveWallBands).
	enum class OffsetStatus {
		Ok,
		ZeroLengthSegment,
		DegenerateRing,	  // a produced ring had zero area or fewer than 3 vertices
		NonSimpleRing,	  // a produced ring self-intersected
		TrimOverrunsSegment,  // cutbacks from both ends exceed the segment length
		CornerReachesOpening, // the corners have room, but one would be cut back into an opening
	};

	// The unextended rectangular band of a centerline a->b offset by half
	// thickness on each side. CCW, 4 vertices, flat caps at a and b. The
	// perpendicular offset h * leftNormal(dir) / |dir| is rounded to the nearest
	// millimeter; for offsets that are not integer (most angles) this is the one
	// place exactness is given up (documented on the function).
	Ring band(const Vec2i64& a, const Vec2i64& b, std::int64_t halfThicknessMm);

	// The band of a->b with each end cut back along the centerline: trimAtA mm
	// removed from the `a` end, trimAtB mm from the `b` end. Cutback corners are
	// rounded to the nearest mm. Returns false if the two cutbacks together meet
	// or exceed the segment length (the band would vanish or invert).
	bool trimmedBand(const Vec2i64& a, const Vec2i64& b, std::int64_t halfThicknessMm, std::int64_t trimAtA,
					 std::int64_t trimAtB, Ring& out);

	// One segment incident to a junction, expressed from the junction vertex'
	// point of view: `direction` is the other endpoint (the centerline runs from
	// the junction vertex toward `direction`), `halfThicknessMm` its half
	// thickness. `index` is the caller's identifier carried through to the result
	// so callers can map trim distances back to their own segment list.
	struct IncidentSegment {
		Vec2i64		 direction;
		std::int64_t halfThicknessMm = 0;
		std::size_t	 index			 = 0;
	};

	// Per-incident-segment cutback distance, paired with the caller index.
	struct JunctionTrim {
		std::size_t	 index		= 0;
		std::int64_t trimMm = 0;
	};

	// Resolution of a single junction: the fill polygon over the junction area
	// and the cutback distance each incident segment's band needs so the bands
	// and this polygon tile with no overlap and no gap.
	struct JunctionResolution {
		OffsetStatus			  status = OffsetStatus::Ok;
		Ring					  polygon; // CCW; empty for degree 1 (free end) and degree 2 straight runs
		std::vector<JunctionTrim> trims;
	};

	// Resolve a junction. `vertex` is the shared point; `incidents` are its
	// segments with directions pointing away from `vertex`. Degree handling:
	//   1: free end, no polygon, no trim (flat cap is the band end itself).
	//   2 straight (~180 deg): no polygon, no trim; the two bands abut cleanly.
	//   2 corner: miter wedge within `miterLimit` x half-thickness, else a squared
	//             bevel (Clipper2 concept, D2). Trims clear the wedge.
	//   3+: bevel/fan polygon over the incident bands' trimmed corner points.
	// `miterLimit` is the max miter length as a multiple of the larger half
	// thickness; beyond it the join squares off. The 30 deg minimum corner angle
	// (design spec) bounds the natural miter at ~3.9x, so the limit only bites for
	// pathological-but-permitted inputs, with one exception: two bands of
	// different thickness a few degrees off straight, whose faces meet farther
	// off the closer to straight they get (and an equal pair a hair off straight,
	// whose rounded faces can meet anywhere). Such a wedge is a step instead: no
	// apex, the thinner band cut back just clear of the thicker one's cap, and a
	// short edge across from one to the other (from the thin face's point at the
	// vertex where that is clear of the cap, and through the thick face's point
	// at the vertex where another wedge has cut the thicker band back). Where
	// every two neighbouring bands are at least 30 degrees apart, every polygon
	// vertex stays within `miterLimit` x the larger half thickness of the vertex
	// (plus rounding). A sharper corner, legal where a wall joins an existing
	// vertex, still trims each band as far as the inner faces overlap, about
	// h / sin(corner / 2) for equal halves h (576 mm for 100 at 20 degrees), so
	// its corners can lie past that bound.
	JunctionResolution resolveJunction(const Vec2i64& vertex, const std::vector<IncidentSegment>& incidents,
									   double miterLimit);

	// Full result of resolving a small wall-graph fragment.
	struct WallBands {
		// Not Ok where some junction had to be drawn plainly.
		OffsetStatus	  status = OffsetStatus::Ok;
		// One trimmed band per input segment, same order. Empty for a wall shorter
		// than its corners, which is drawn in the junction at its end.
		std::vector<Ring> bands;
		std::vector<Ring> junctions; // one polygon per junction that produced one
		// Caller indices of the segments incident to each emitted junction, aligned
		// with `junctions`. Lets a renderer style a junction from its own segments
		// (e.g. built vs blueprint, material) instead of a graph-wide flag.
		std::vector<std::vector<std::size_t>> junctionSegments;
		// The vertices each emitted junction covers, ascending, aligned with
		// `junctions`: one, or every one that walls with no band between them join.
		std::vector<std::vector<Vec2i64>> junctionVertices;
		// Per segment, how far its band is cut back from `a` and from `b`; together
		// its length or a little over where it has no band.
		std::vector<std::int64_t> trimAtA;
		std::vector<std::int64_t> trimAtB;
		// Where the status is not Ok, the segments that mitered corners and
		// junctions leave no band of, ascending, whatever was drawn in their place.
		std::vector<std::size_t> segmentsWithoutBand;
		// And the vertices whose mitered junction polygon did not hold, ascending.
		std::vector<Vec2i64> brokenJunctions;
	};

	// Orchestrate band + junction resolution over a list of segments that share
	// endpoint vertices. Junctions are derived by grouping segments with an equal
	// endpoint (exact Vec2i64 ==, the whole point of integer quantization).
	// Every band and junction ring is validated: simple, CCW, non-zero area. Where
	// a band fails, the miters beside it that are within 20 degrees of straight
	// (near resolveJunction's step cut, whose trims can outrun a short wall) are
	// joined as steps once more; corners further off keep their miters. What still
	// fails sets the status and is drawn plainly, that junction and no other: each
	// wall there is cut square where the others stop reaching across it, the outer
	// corners are mitered or bevelled, and a wall that leaves no band is in the
	// polygon, no thicker than the thickest wall it joins; the polygon covers both
	// its ends' junctions where it joins two. So a
	// graph always has usable bands. A segment with both ends at one point is no
	// wall, and is passed over.
	// `gaps` are the walls' openings, one list per segment or none at all: a band
	// cut back into one is taken as failed, so a corner that can be drawn short of
	// an opening is. Only where the walls themselves overlap farther along than the
	// opening's near side, which no opening is placed at, is it still reached.
	// Leave them out to ask what room the corners themselves take.
	// A graph whose bands all succeed never takes those paths, so
	// resolveJunction alone agrees with it there and only there. After
	// validation each ring is simplified (collinear-vertex collapse, sub-mm
	// sliver drop) per the Clipper2 post-op concept (D2). This is all nav
	// needs; the drawn shape, cut at openings and outlined, is
	// wallPiecesAndOutline's. Apart from segment indices and where a ring's vertex
	// list starts, nothing in the result depends on segment order or on which end
	// of a segment is `a`.
	WallBands resolveWallBands(const std::vector<WallSegment>& segments, double miterLimit, const std::vector<std::vector<WallGap>>& gaps = {});

	// Whether every corner had room to be drawn as itself, and none plainly.
	[[nodiscard]] inline bool everyCornerFits(const WallBands& bands) {
		return bands.status == OffsetStatus::Ok;
	}

	// Ground between walls that share no vertex, drawn as wall: what a seam closure
	// makes solid between two foundations' walls (walls-with-height 5.7). `ring` is
	// counter-clockwise and lies outside every band and junction of its graph,
	// along stretches of their edges; `segments` are the walls it joins. The
	// outlines take it as one more ring of the graph: its corners within the seam
	// tolerance (3 mm) of a band's or a junction's are that ring's corner, and where
	// it runs along a ring's edge the two cancel as a band and its junction do.
	struct WallFill {
		Ring					 ring;
		std::vector<std::size_t> segments;
	};

	// No fill: what a ring that is no fill has for one, and a wall end no fill closes.
	inline constexpr std::size_t kNoFill = static_cast<std::size_t>(-1);

	// A piece of the ground a seam closure makes wall, as the rings WallFills take:
	// its outline where it has no hole. A piece with holes is cut on a line through
	// each of them, so no ring has one, the rings meet along the cuts, and what
	// stands in a hole (a wall, or ground that is wall already) is not covered. A
	// hole under 2 mm across both ways is less than the booleans' own
	// simplification keeps apart, and is ground. A ring has no tongue: where the
	// piece's outline runs out along an edge of `cutFrom`, the rings it was cut
	// from, and back within 3 mm (the rounding of a closure's corners against the
	// bands'), that part is left off. Ground as thin between two walls stays.
	// Ground no wider than 1 mm is left off wherever it runs, and a ring no more
	// than kMinPieceFeatureMm across both ways is no ring.
	std::vector<Ring> wallFillRings(const RegionPolygon& piece, std::span<const Ring> cutFrom);

	// The connected wall graphs among `segments`: indices into it, grouped where
	// segments share an endpoint position exactly (resolveWallBands' rule for the
	// walls meeting at a vertex), chained through every shared endpoint. Each
	// group lists its members in ascending order and the groups are ordered by
	// their smallest member, so the result does not depend on which end of a
	// segment is `a`. Every index appears in exactly one group; no segments, no
	// groups.
	std::vector<std::vector<std::size_t>> connectedWallGraphs(const std::vector<WallSegment>& segments);

	// The `gap` of a WallSpan that covers no gap.
	constexpr std::size_t kSolidSpan = static_cast<std::size_t>(-1);

	// One stretch of a segment's trimmed band: solid wall, or open over the gap
	// at index `gap` in that segment's list of gaps (in the order given).
	struct WallSpan {
		Ring		ring; // CCW
		std::size_t gap = kSolidSpan;
	};

	// Per segment of `segments` as `bands` (their resolveWallBands result)
	// resolved them, the spans that tile its trimmed band given `gaps` (one
	// list per segment, or none at all), in order from the segment's
	// lexicographically smaller endpoint, so the same whichever end is `a`. The
	// solid spans are wallPiecesAndOutline's pieces, ring for ring and in the
	// same order. A gap span takes its corners from the caps of the solid spans
	// beside it (or of the trimmed band at an end), so neighbouring spans share
	// their two corners exactly. Gaps are clamped to the trimmed band, an opening
	// of less than 6 mm of the band is ignored, and a run of wall under 6 mm
	// beside a gap (or one that makes no valid ring) belongs to the gap span
	// beside it, so the spans still cover the band. Where a run between two gaps
	// folds away, one open stretch covers both; it is split where the later gap
	// starts. A segment without gaps is one solid span, its band, and one with no
	// band has no spans. Reads only the trims of `bands`.
	//
	// The gaps of one segment must not overlap one another. If they do, the spans
	// still tile the band, but the tags follow start positions, not extents: an
	// open stretch is split where each later-starting gap begins (when that is at
	// least 1 mm past the last split and 1 mm short of the stretch's end, else it
	// gets no span), and from there it is tagged with that gap up to the next split
	// or the stretch's end, past the gap's own end. So the overlap goes to the
	// later gap, and a gap nested inside another takes the outer gap's tail.
	std::vector<std::vector<WallSpan>> wallSpans(const std::vector<WallSegment>& segments,
												 const std::vector<std::vector<WallGap>>& gaps, const WallBands& bands);

	// The drawn shape of a resolved wall graph, cut at its openings.
	struct WallPiecesAndOutline {
		// Per segment, its trimmed band less the segment's gaps, in order along it.
		// A gap is clamped to the trimmed band: the junction at a corner stays
		// whole even when a gap reaches into its trim. Just the band when there are
		// no gaps, nothing when the gaps cover it all. A gap opening less than 6 mm
		// of the trimmed band is ignored, and a run under 6 mm beside a gap is
		// dropped, not rejected.
		std::vector<std::vector<Ring>> pieces;
		// The boundary of the union of `pieces` and the junctions, built from those
		// same rings (where two rings meeting at a vertex round one corner up to
		// 3 mm apart, it uses the lower of the two points), as closed loops listed
		// one after another, each in walking order
		// (an edge's `to` is the next edge's `from`, and the last edge of a loop
		// ends where its first starts). The wall is on each edge's left, so an
		// outer boundary runs counter-clockwise and the inside of a closed room
		// clockwise. No seam where a piece meets a junction or another piece; where
		// a gap reaches a trimmed end, or a segment is all gap, the junction's edge
		// facing it is outline. Edges are cancelled only between rings meeting at
		// one vertex, so walls that cross without sharing an endpoint are outlined
		// as separate shapes.
		std::vector<OutlineEdge> outline;
	};

	// Pieces and outline for `segments` as `bands` (their resolveWallBands result)
	// resolved them, cut at `gaps`: one list per segment in the same
	// order, or no lists at all for no openings. Render only; nav does not call it.
	// Like resolveWallBands it does not depend on segment order or direction.
	// `fills` are part of the shape: the outline runs round a fill and the walls it
	// joins as one loop. An edge of a fill left on the outline belongs to the one of
	// the fill's segments whose face it runs on from, and to the nearest of them
	// where it runs on from none.
	WallPiecesAndOutline wallPiecesAndOutline(const std::vector<WallSegment>& segments,
											  const std::vector<std::vector<WallGap>>& gaps, const WallBands& bands,
											  std::span<const WallFill> fills = {});

	// What an edge of a region's outline lies on: the graph's footprint, or the
	// boundary with another region (walls-with-height 5.1).
	// Wall and Seam are what wallRegionOutlines gives. Jamb and Leaf are an opening's
	// notch (notchOutline, WallPrism.h): a jamb at each end of it, the leaf or glass at
	// its back.
	enum class RegionEdgeKind : std::uint8_t { Wall, Seam, Jamb, Leaf };

	// RegionEdge::notch on an edge of no notch.
	inline constexpr std::size_t kNoNotch = static_cast<std::size_t>(-1);

	// RegionEdge::across on an edge that is no seam.
	inline constexpr std::size_t kNoWallAcross = static_cast<std::size_t>(-1);

	struct RegionEdge {
		Vec2i64		   from;
		Vec2i64		   to;
		// The segment, as OutlineEdge's. A Seam's is the wall on its own side, as `across` is the one on the other:
		// the segment whose ring the edge is of, a junction's ring its owner.
		std::size_t	   index = 0;
		RegionEdgeKind kind	 = RegionEdgeKind::Wall;
		std::size_t	   notch = kNoNotch; // a Jamb's or Leaf's notch, as notchOutline was given it
		// A Seam's wall on its other side: the segment whose ring lies across it, a junction's ring its owner.
		std::size_t across = kNoWallAcross;
	};

	// A graph's rings split into regions, each outlined on its own.
	struct WallRegionOutlines {
		// As wallPiecesAndOutline's.
		std::vector<std::vector<Ring>> pieces;
		// Per junction of the bands, the segment whose region it is drawn with.
		std::vector<std::size_t> junctionOwner;
		// Per region, its closed loops, each in walking order with the wall on each
		// edge's left. A region no segment names has none.
		std::vector<std::vector<std::vector<RegionEdge>>> regions;
	};

	// The outlines of the regions `regionOf` (one region index per segment) cuts a
	// graph into, from the rings wallPiecesAndOutline walks: an edge cancels only
	// between two rings of one region, so each region's outline is closed and the
	// edges between regions remain, as Seam edges, on both sides, each naming the
	// wall across it. It takes wallPiecesAndOutline's corner rule, so regions meet
	// with no sliver. A junction goes to the region of `junctionOwner`'s segment
	// for it (one per junction of the bands, each incident to its junction). With
	// every segment in one region the loops are the outline wallPiecesAndOutline
	// gives, edge for edge, with no seams. A fill goes to the region of
	// `fillOwner`'s segment for it (one per fill, each one of its fill's segments).
	WallRegionOutlines wallRegionOutlines(
		const std::vector<WallSegment>&			 segments,
		const std::vector<std::vector<WallGap>>& gaps,
		const WallBands&						 bands,
		std::span<const std::size_t>			 regionOf,
		std::span<const std::size_t>			 junctionOwner,
		std::span<const WallFill>				 fills = {},
		std::span<const std::size_t>			 fillOwner = {}
	);

	// Simplification pass (Clipper2 concept, D2): drop collinear vertices and
	// vertices within `epsilonMm` of the kept outline (sub-mm slivers from
	// rounding at small epsilon, bank-detail thinning at terrain scale). Every
	// removed vertex lies within epsilonMm of the kept ring, so the error does not
	// accumulate along a gentle curve (Douglas-Peucker, never below a triangle).
	// In place.
	void simplifyRing(Ring& ring, std::int64_t epsilonMm);

	// The same pass with pinned vertices (terrain-polygons D6, border pins): a
	// vertex whose mask entry is nonzero is never removed, and the mask shrinks in
	// step with the ring. Each run between consecutive pins is simplified on its
	// own, so its result depends only on the run, not on the ring's start vertex.
	// With no pins it is exactly the unpinned pass.
	void simplifyRing(Ring& ring, std::int64_t epsilonMm, std::vector<std::uint8_t>& pinned);

	constexpr double	   kDefaultMiterLimit	 = 4.0;
	constexpr std::int64_t kDefaultSimplifyEpsMm = 1;

} // namespace geometry
