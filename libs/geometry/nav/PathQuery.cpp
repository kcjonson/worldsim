#include "PathQuery.h"

#include <algorithm>

namespace geometry::nav {

	SearchBelief copyBelief(const BeliefFilter& belief) {
		SearchBelief out;
		out.truth = belief.knownSegments == nullptr;
		out.closedOpenings = belief.closedOpenings;
		if (!out.truth) {
			out.knownSegments.assign(belief.knownSegments->begin(), belief.knownSegments->end());
			std::sort(out.knownSegments.begin(), out.knownSegments.end());
			if (belief.knownOpenings != nullptr) {
				out.knownOpenings.assign(belief.knownOpenings->begin(), belief.knownOpenings->end());
				std::sort(out.knownOpenings.begin(), out.knownOpenings.end());
			}
		}
		return out;
	}

} // namespace geometry::nav
