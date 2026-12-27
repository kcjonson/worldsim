#pragma once

#include "ForestDepth.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace geometry::testing {

	// Each side's range as sight takes it: `radiusMm` less the side's limited depth.
	inline SightSideValues forestRanges(
		const Vec2i64&				eye,
		std::int64_t				sightMm,
		std::int64_t				radiusMm,
		std::span<const ForestBody> bodies,
		const ForestTunables&		tunables
	) {
		SightSideValues ranges = forestLimitedDepth(forestRawDepth(eye, sightMm, bodies, tunables), sightMm, tunables);
		for (std::int64_t& side : ranges) {
			side = radiusMm - side;
		}
		return ranges;
	}

} // namespace geometry::testing
