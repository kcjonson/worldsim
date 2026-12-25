#include "world/coordinates/CornerBox.h"

#include "world/coordinates/Frame.h"

#include <glm/common.hpp>

#include <cassert>

namespace world {

	CornerBox boxRound(const PointRing& ring) {
		assert(!ring.empty());
		constexpr double kSpareMeters = 0.001;
		// The corner's own ways turn as it moves, so it is found again from where it was found: by the third time it holds
		// within the spare, for a ring kilometres across.
		constexpr int kPasses = 3;
		CornerBox	  box{.low = ring.front()};
		for (int pass = 0; pass < kPasses; ++pass) {
			const Frame frame = Frame::at(box.low);
			glm::dvec2	lowest = frame.metersExact(ring.front());
			glm::dvec2	highest = lowest;
			for (const WorldPoint& corner : ring) {
				const glm::dvec2 meters = frame.metersExact(corner);
				lowest = glm::min(lowest, meters);
				highest = glm::max(highest, meters);
			}
			box = {.low = frame.point(lowest - kSpareMeters), .size = highest - lowest + 2.0 * kSpareMeters};
		}
		return box;
	}

} // namespace world
