#pragma once

#include "../GoalTaskRegistry.h"
#include "../LandingPoints.test.h"

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>

#include <glm/vec2.hpp>

namespace ecs {

	// The rectangle from `min` to `max` (metres from the landing) as a footprint, for a test whose site is a plain box.
	inline FootprintBounds rectangleFootprint(glm::vec2 min, glm::vec2 max) {
		const world::Frame		frame = world::Frame::at(test::kLanding);
		const geometry::Vec2i64 low = geometry::quantize({min.x, min.y});
		const geometry::Vec2i64 high = geometry::quantize({max.x, max.y});
		return FootprintBounds{world::PointRing{
			frame.point(low), frame.point(geometry::Vec2i64{high.x, low.y}), frame.point(high), frame.point(geometry::Vec2i64{low.x, high.y})
		}};
	}

} // namespace ecs
