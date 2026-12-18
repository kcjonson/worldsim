#pragma once

#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

namespace ecs {

	// The rectangle from `min` to `max` (play-frame metres) as a footprint, for a test whose site is a plain box.
	inline FootprintBounds rectangleFootprint(glm::vec2 min, glm::vec2 max) {
		const geometry::Vec2i64 low = geometry::quantize({min.x, min.y});
		const geometry::Vec2i64 high = geometry::quantize({max.x, max.y});
		return FootprintBounds{world::PointRing{
			playFramePoint(low), playFramePoint(geometry::Vec2i64{high.x, low.y}), playFramePoint(high), playFramePoint(geometry::Vec2i64{low.x, high.y})
		}};
	}

} // namespace ecs
