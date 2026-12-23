#pragma once

// A wall drawn as a prism (docs/technical/rendering/walls-with-height.md, section 5): its cap is its drawn
// outline moved inward by a per-edge inset with mitre joins, and a face joins each outline edge to the cap
// edge it maps to. Integer millimetres; the cap points are rounded from double intersections.

#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"
#include "WallOffset.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace geometry {

	/// One loop of a drawn outline moved inward. Edge k runs from base[k] to base[k + 1] (the last back to base[0]),
	/// and its cap edge from capFrom[k] to capTo[k]. A dropped edge's cap edge is the one point its neighbours'
	/// moved lines meet at, so capFrom equals capTo.
	struct InsetLoop {
		std::vector<Vec2i64>	  base;
		std::vector<Vec2i64>	  capFrom;
		std::vector<Vec2i64>	  capTo;
		std::vector<std::uint8_t> dropped;
		/// It inset away to fewer than three edges, a defect. The loops inset each on its own, so no other loop's
		/// insets matter to it.
		bool collapsed = false;
	};

	/// A point of a face that stands straight: where it is on the ground, and how far up it is as a fraction of the
	/// cap's height.
	struct RaisedPoint {
		Vec2i64 point;
		double	raise = 0.0;

		bool operator==(const RaisedPoint&) const = default;
	};

	struct InsetOutline {
		std::vector<InsetLoop> loops;
		/// The cap on the ground, filled by the nonzero rule.
		std::vector<Ring> cap;
		/// Per loop, per edge, its face on the ground, each filled by the nonzero rule: one ring, none where the
		/// face has no area, or, where the outline was clipped, its pieces that no piece before it took (none for an
		/// edge with no inset).
		std::vector<std::vector<std::vector<Ring>>> faces;
		/// Per loop, per edge with no inset, its face: it stands straight on the edge's line, so it has no ground of
		/// its own and is given as rings of raised points, from the ground up to whatever tops the wall beside the
		/// line. That is base[k], base[k + 1], capTo[k], capFrom[k] with the cap points fully raised (one ring; past a
		/// reflex end the cap point lies beyond the base edge, and the ring's side there runs up the neighbouring
		/// face's slope). Where the outline was clipped it is a ring for each stretch of the line a cap ring or
		/// another edge's face piece borders from the wall's side: within the edge, from the ground up to that piece;
		/// past an end, a cap ring's stretch from the neighbouring edge's face up to the cap. Empty for an edge with
		/// an inset.
		std::vector<std::vector<std::vector<std::vector<RaisedPoint>>>> upright;
		/// Where a part of the footprint narrower than the insets either side of it closes (the wedge between a
		/// sharp join's squared tip and its inner corner), the moved lines' meeting points lie outside the
		/// footprint and the cap rings cross themselves, turned inside out past them. Each face of an edge with an
		/// inset is then the part of its ring's positive fill inside the footprint that the cap rings' positive fill
		/// and the faces before it left, and the cap is the rest of the footprint, so the pieces still tile it, but for
		/// any piece of that rest under a millimetre thick, which is the cut points' rounding and is dropped.
		bool clipped = false;
		/// False when a loop collapsed: the outline is a defect the caller reports.
		bool simple = true;
		/// Ring points handed to polygon booleans while clipping, 0 for an outline not clipped: the points given, a
		/// measure of the booleans' input and not of the crossings they find. A face nothing else reaches is placed
		/// without one, so where few faces are reached this grows with the outline's edges and not their square; a
		/// face that is reached is cut against the whole footprint and cap, and an outline of such faces grows with
		/// the square. A test holds both, where a clock would follow the machine.
		std::uint64_t booleanPoints = 0;
	};

	/// Moves each loop's edges inward (to their left, toward the wall) by their inset, `insetsMm[loop][edge]`. Every
	/// vertex takes the meeting point of its two moved lines, with no limit; two parallel neighbours keep a point
	/// each, moved along the shared normal by its own inset. An edge whose moved segment runs against its own
	/// direction drops, its neighbours' moved lines meet in one point, and the check repeats.
	[[nodiscard]] InsetOutline insetOutline(const std::vector<std::vector<Vec2i64>>& loops, const std::vector<std::vector<std::int64_t>>& insetsMm);

	/// The cap of an inset loop as a ring: its distinct cap points in order.
	[[nodiscard]] Ring capRing(const InsetLoop& loop);

	/// Edge `edge`'s face on the ground, unclipped: base[edge], base[edge + 1], capTo, capFrom, a triangle where the
	/// edge dropped, and empty where the inset is 0 at both ends. Counter-clockwise.
	[[nodiscard]] Ring faceFootprint(const InsetLoop& loop, std::size_t edge);

	/// An opening's notch in a drawn outline (section 5.2): the wall steps in from its face to the opening's own
	/// thickness over the opening's clear width, on both faces.
	struct OutlineNotch {
		std::size_t	 segment = 0; ///< as RegionEdge::index
		Vec2i64		 from;		  ///< the clear width's ends on the segment's centreline
		Vec2i64		 to;
		std::int64_t wallHalfMm = 0;
		std::int64_t openingHalfMm = 0;
		/// The outline came cut through over the clear width (wallRegionOutlines' gaps): the two edges across the
		/// wall there are named its jambs and nothing is inserted.
		bool through = false;
	};

	/// How far from its wall's half thickness a point of the centreline may measure to a face edge's line and the
	/// edge still be that wall's face there (section 5.2). The edge's ends are band corners: the wall's own, each
	/// rounded twice from the centreline, or at a junction a neighbouring band's, set from a trim rounded to the
	/// millimetre, which the offsetter holds within 3 mm of the face. A notch's points on the edge are rounded once
	/// more, and so is the point of the centreline. An edge of the wall that passes both ends of an opening's width
	/// this near lies within a degree of the face's direction, and nothing of a wall but its face does.
	inline constexpr double kFaceWithinMm = 5.0;

	struct NotchedOutline {
		std::vector<std::vector<RegionEdge>> loops;
		/// Per notch, whether the outline holds it.
		std::vector<std::uint8_t> placed;
	};

	/// The loops with each notch cut into the Wall edges on both faces of its segment: the edge `A -> B` on a
	/// face's line becomes `A -> s0`, `s0 -> i0` (Jamb), `i0 -> i1` (Leaf), `i1 -> s1` (Jamb), `s1 -> B`,
	/// the span's ends interpolated along the edge and the inner points `wallHalfMm - openingHalfMm` in from them,
	/// all rounded. Each Jamb and Leaf edge names its notch by its place in `notches`. A notch 0 deep, one whose
	/// span no single Wall edge of a face holds, and one that would leave a loop not simple are left out, and the
	/// loops stay as they were without it. A face is found on the line of the edge as `loops` gave it, whatever
	/// notches it holds by then, so a wall's last opening is placed as its first is.
	[[nodiscard]] NotchedOutline notchOutline(const std::vector<std::vector<RegionEdge>>& loops, std::span<const OutlineNotch> notches);

	/// The points of a loop of region edges: edge k's start.
	[[nodiscard]] std::vector<Vec2i64> loopPoints(const std::vector<RegionEdge>& loop);

	/// Each edge's taper (section 5.3): 0 for a seam and a leaf; its segment's for a jamb; for a wall edge, the taper of the band whose face it lies
	/// along (on the line of the band ring's face edge within 2 mm), its own segment's first, else of the band whose
	/// end it lies on, else (a junction's squared tip) the largest of the bands meeting at the junction. A band's end
	/// at a vertex no other segment reaches, a wall's free end, is 0: a wall tapers across its thickness only.
	/// `taperMm` is per segment.
	[[nodiscard]] std::vector<std::vector<std::int64_t>> edgeTapersMm(
		const std::vector<WallSegment>& segments, const WallBands& bands, const std::vector<std::vector<RegionEdge>>& loops,
		std::span<const std::int64_t> taperMm
	);

	/// A loop with each run of neighbouring edges that lie on one line (within 2 mm) and share a kind and a value of
	/// `perEdge` joined into one edge, which keeps its first edge's segment. `perEdge` is cut the same way.
	void joinCollinearEdges(std::vector<RegionEdge>& loop, std::vector<std::int64_t>& perEdge);

	/// A ring with each run of neighbouring edges that lie on one line (within 2 mm) joined into one edge: the same
	/// join, on a loop of one kind. A floor's straight runs and its step's faces read it (walls-with-height 17).
	[[nodiscard]] Ring joinCollinearEdges(const Ring& ring);

} // namespace geometry
