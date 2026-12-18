#pragma once

// Construction tests write their shapes in the play frame's millimetres, readable literals on the landing-laid sheet
// the sim tests run on, and hand construction the world points they name.

#include <ecs/EntityPosition.h>

#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <vector>

namespace construction::test {

	[[nodiscard]] inline world::WorldPoint at(const geometry::Vec2i64& millimeters) {
		return ecs::playFramePoint(millimeters);
	}

	[[nodiscard]] inline world::WorldPoint at(std::int64_t x, std::int64_t y) {
		return ecs::playFramePoint(geometry::Vec2i64{x, y});
	}

	// The frame whose millimetres are the play frame's: the one at the landing-laid sheet's zero, a chunk corner.
	[[nodiscard]] inline world::Frame playFrame() {
		return world::Frame::at(at(0, 0));
	}

	[[nodiscard]] inline world::PointRing points(const geometry::Ring& millimeters) {
		world::PointRing ring;
		ring.reserve(millimeters.size());
		for (const geometry::Vec2i64& point : millimeters) {
			ring.push_back(at(point));
		}
		return ring;
	}

	// Play-frame metres, each to its nearest millimetre, as the tools place them.
	[[nodiscard]] inline world::PointRing pointsAtMeters(const std::vector<glm::vec2>& meters) {
		world::PointRing ring;
		ring.reserve(meters.size());
		for (const glm::vec2 point : meters) {
			ring.push_back(ecs::playFramePoint(geometry::quantize(point)));
		}
		return ring;
	}

	[[nodiscard]] inline geometry::Vec2i64 millimeters(const world::WorldPoint& point) {
		return ecs::playFrameMillimeters(point);
	}

	[[nodiscard]] inline geometry::Ring millimeters(const world::PointRing& ring) {
		return ecs::playFrameMillimeters(ring);
	}

} // namespace construction::test
