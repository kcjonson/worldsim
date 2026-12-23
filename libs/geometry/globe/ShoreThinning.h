#pragma once

#include "Place.h"

#include <cstddef>
#include <span>
#include <vector>

// Drops the corners a shore can do without. What goes in are links of one cut (Cutting.h), and like them, what comes
// back meets only at shared places.
//
// A corner b between a and c can go when no other corner lies in the triangle a b c, sides included. Nothing then
// crosses the new line from a to c: links don't cross, so one that did would have to end in the triangle, or leave it
// through a b or b c. Dropping a corner empties triangles and never fills one, so many can go at once, as long as no
// two are neighbours. No crossing is ever made, so none is looked for.
//
// Corners go in rounds. Each corner has a number worked out from its place alone, and in a round goes if it can and its
// number is below those of the neighbours that can too. That reads nothing further than two lines of
// kLongestThinnedLineMeters away, so after every round two chunks agree up to that much less far out.
//
// Border corners are in the triangles too, and any corner on a border stays. So a shore never gets across a border, and
// what a chunk gets inside its own border depends on nothing outside it: ground outside can only be in a triangle whose
// two old sides are inside if a corner of the border is as well.

namespace geometry::globe {

	// No dropped corner is further than this from the shore that is left.
	inline constexpr double kShoreToleranceMeters = 0.01;

	// Thinning makes no line longer than this.
	inline constexpr double kLongestThinnedLineMeters = 2.0;

	// By then hardly a corner is left that could go. A larger tolerance needs more.
	inline constexpr int kThinningRounds = 5;

	// For the thinned shore within some distance of a spot, the shore as cut has to be right this much further out.
	inline constexpr double kThinningLookMeters = 2.0 * kLongestThinnedLineMeters * kThinningRounds;

	struct ShoreLink {
		Place from;
		Place to;

		auto operator<=>(const ShoreLink&) const = default;
	};

	struct ThinnedLink {
		ShoreLink	link;
		std::size_t first = 0; // the shore link it starts with, by its number in `shores`
	};

	// `shores` run with the water always on the same side, and each is there once. `borders` holds every link of a border
	// near them, run either way, those that shores run along included. The answer is in the order of `shores`.
	std::vector<ThinnedLink> thinShores(std::span<const ShoreLink> shores, std::span<const ShoreLink> borders);

} // namespace geometry::globe
