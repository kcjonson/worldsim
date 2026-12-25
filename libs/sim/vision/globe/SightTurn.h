#pragma once

#include "../SeenRules.h"

#include <globe/Frame.h>
#include <polygon/Polygon.h>

// What a look has for each of its 64 sides is told by the way the side faces in the frame at the eye. North turns from one eye
// to the next, by next to nothing over a walk but near a pole, where a step can turn it half round. So what one look has for
// a side is another's only once it is turned.

namespace vision::globe {

	// How the axes of one frame lie in another once it is carried there the shortest way.
	struct SightTurn {
		SightTurn(const geometry::globe::Frame& from, const geometry::globe::Frame& to);

		// A convex ring round zero in the first frame, as it is in the second.
		geometry::Ring ring(const geometry::Ring& outline) const;

		// Whether what a look has by side can be read in the second frame as it stands: at a sight's length a side is
		// then a few millimetres along from where it was, and hardly nearer or farther.
		bool keepsSides() const;

		// Ranges for the second frame's sides whose shape lies inside the first's. Each is the lesser of the two it falls between,
		// less what the corner between those reaches past them.
		SightRanges sides(const SightRanges& ranges) const;

		double cosine = 1.0;
		double sine = 0.0;
	};

} // namespace vision::globe
