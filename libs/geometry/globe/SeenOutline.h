#pragma once

#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"

#include <cstdint>
#include <span>
#include <vector>

// Keeps the edge of the seen ground straight along a wall (docs/technical/world-coordinates.md section 6). Two looks work
// out their hits along one wall in two frames, and rounded to places the hits lie up to a few millimetres aside of any one
// line, so that each would stay a corner for good. On flat ground a wall along an axis has no such corners.
//
// Every shape here goes once round zero, and `corners` are the seen ground's own, in the same frame.

namespace geometry::globe {

	// How far straightened can move a shape's side, before rounding: what it leaves out of line, and what it pushes out. A sharp
	// corner goes to where its two pushed sides meet, which is farther: up to 20 mm on random spikes, 5 on looks, whose tips the
	// skirt has made blunt.
	// Always from the shape as it was seen and never from what an earlier one was moved to, so it doesn't add up look after
	// look.
	inline constexpr std::int64_t kStraightenMillimeters = 2;
	inline constexpr std::int64_t kPushMillimeters = 3;

	// The shape without the corners that are nearly in line, and with each side pushed out over the corners of the seen
	// ground just outside it. What it then covers is no corner any more.
	Ring straightened(const Ring& outline, std::span<const Vec2i64> corners);

	// Pieces that sightShapeFrontier cut from `outline`, each run on to the end of the side it stops on where the edge of the
	// seen ground goes along that side, and made one where two of them stop on the same side. A piece cut off in the middle of
	// a wall leaves a corner there. Every piece is still a simple ring inside the outline.
	void runOnAlongSides(std::vector<Ring>& pieces, const Ring& outline, std::span<const Vec2i64> corners);

} // namespace geometry::globe
