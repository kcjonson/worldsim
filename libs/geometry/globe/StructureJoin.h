#pragma once

#include "../polygon/Polygon.h"
#include "Frame.h"
#include "Place.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Joins two structures that were begun apart, so each keeps its own frame and is turned a hair from the other
// (docs/technical/world-coordinates.md section 5). Where a wall of one comes up to a wall of the other, a small solid
// piece bridges the gap between them and overlaps both. What is left of the gap is a slit that leads nowhere.
//
// Neither structure's numbers change. A piece is worked out from the two whenever it is wanted and never stored. Nav and
// sight each ask for their own and take them as more solid, beside the walls.

namespace geometry::globe {

	// How far a structure's walls may be from its frame's origin. Out there on the smallest planet its own millimetres are
	// 1 mm longer in 100 m than the ground, as much as rounding a corner can be, and it grows with the square of the
	// distance. A building that goes farther goes on as a second structure, joined like any other.
	inline constexpr double kStructureReachMeters = 2'000.0;

	// How far apart two structures' walls may be and still be joined, across whichever way they miss each other: the 9 mm two
	// walls can be apart across a foundation seam (SeamClosure.cpp), 13 for a corner of the widest wall's end turned 5
	// degrees about its middle, and 3 for rounding, with some to spare. Two structures within their reach, 50 km from a pole
	// where building starts, are turned 4.6 degrees at most.
	inline constexpr std::int64_t kJoinGapMillimeters = 28;

	// The least width of a piece, and of what it overlaps of the wall on each side. Rounding a corner to whole millimetres
	// and then to a place, and cutting, moves an edge up to 3.2 mm, so the two edges of a piece can't meet. In a sharp
	// point it can overlap by a little less, and of a run of wall thinner than this by what there is. A sliver under about
	// 5 mm can still vanish, but the wall beside it has its own piece.
	inline constexpr std::int64_t kJoinOverlapMillimeters = 12;

	// The solid parts of a structure's walls as nav or sight reads them, in its own whole millimetres: the bands less their
	// openings, and the junctions, each simple and counter-clockwise. A window is solid to nav and an opening to sight, so
	// nav's pieces can run across one.
	struct StructureSolids {
		const Frame&		  frame;
		std::span<const Ring> rings;
	};

	struct JoinPiece {
		std::size_t firstRing = 0; // which ring of each structure it joins
		std::size_t secondRing = 0;

		// Convex, and counter-clockwise by the flat tests in a Frame. Each corner is a whole millimetre of one structure or
		// the other, made into a place by that structure's frame, as the corners of its walls are.
		std::vector<Place> corners;
	};

	// A piece for each two rings that come within kJoinGapMillimeters of each other, or overlap by too little to outlast
	// rounding. A ring with a notch counts as the convex parts that cover it, and can have a piece for each, but none
	// twice or inside another. Rings farther apart, by a millimetre or two for rounding, are a real gap and stay open. Which
	// structure is first changes no piece.
	//
	// The caller has to:
	// - ask once with nav's solids and once with sight's, and give each only its own pieces;
	// - mark the pieces opaque for sight, which sees through a body under 600 mm across;
	// - for sight, join a structure's own wall graphs to each other too: two that touch without a shared corner can part by a
	//   millimetre in the eye's frame;
	// - snap or refuse a gap of kJoinGapMillimeters or more that is too narrow to walk through, because it stays open here.
	std::vector<JoinPiece> joinPieces(const Planet& planet, const StructureSolids& first, const StructureSolids& second);

} // namespace geometry::globe
