#pragma once

#include "WaterIndex.h"

#include <globe/Frame.h>
#include <globe/ShoreThinning.h>

#include <span>
#include <vector>

namespace world::globe {

	inline constexpr double kShorePointSpacingMeters = 1.0;
	inline constexpr double kShorePointOffsetMeters = 0.3; // onto the land

	// Where one stands to drink: spots evenly spaced along a chunk's shores, `shores` as WaterOutline has them. A stretch of
	// shore from border to border, or right round, is cut into equal parts of about kShorePointSpacingMeters with a spot off
	// the middle of each, so where the next chunk's begins there is no gap and no spot twice. A spot belongs to the chunk that
	// has its shore, and may be just past the border. Where the land is too narrow to stand on there is none.
	std::vector<geometry::globe::Place>
	shorePoints(const geometry::globe::Frame& frame, std::span<const geometry::globe::ShoreLink> shores, const WaterIndex& water);

} // namespace world::globe
