#pragma once

// Construction tests write their shapes in millimetres east and south of the landing, in the frame there: readable
// literals. They hand construction the world points they name.

#include "construction/ConstructionWorld.h"

#include <ecs/LandingPoints.test.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace construction::test {

	// The frame at the landing, whose millimetres are the tests' literals.
	[[nodiscard]] inline world::Frame landingFrame() {
		return world::Frame::at(ecs::test::kLanding);
	}

	[[nodiscard]] inline world::WorldPoint at(const geometry::Vec2i64& millimeters) {
		return landingFrame().point(millimeters);
	}

	[[nodiscard]] inline world::WorldPoint at(std::int64_t x, std::int64_t y) {
		return at(geometry::Vec2i64{x, y});
	}

	[[nodiscard]] inline world::PointRing points(const geometry::Ring& millimeters) {
		world::PointRing ring;
		ring.reserve(millimeters.size());
		for (const geometry::Vec2i64& point : millimeters) {
			ring.push_back(at(point));
		}
		return ring;
	}

	// Metres from the landing, each to its nearest millimetre, as the tools place them.
	[[nodiscard]] inline world::PointRing pointsAtMeters(const std::vector<glm::vec2>& meters) {
		world::PointRing ring;
		ring.reserve(meters.size());
		for (const glm::vec2 point : meters) {
			ring.push_back(at(geometry::quantize(point)));
		}
		return ring;
	}

	[[nodiscard]] inline geometry::Vec2i64 millimeters(const world::WorldPoint& point) {
		return landingFrame().millimeters(point);
	}

	[[nodiscard]] inline geometry::Ring millimeters(const world::PointRing& ring) {
		geometry::Ring out;
		out.reserve(ring.size());
		for (const world::WorldPoint& point : ring) {
			out.push_back(millimeters(point));
		}
		return out;
	}

	// The ends of the line a wall was drawn as.
	[[nodiscard]] inline std::array<geometry::Vec2i64, 2> drawnLine(const ConstructionWorld& store, const WallSegment& wall) {
		const world::Frame& frame = store.structureFrame(wall.structure);
		return {millimeters(frame.point(wall.lineStart)), millimeters(frame.point(wall.lineEnd))};
	}

} // namespace construction::test
