#pragma once

// Construction tests write their shapes in millimetres from the landing, world::WorldPoint{}, the zero of the
// landing-laid sheet the sim tests run on: readable literals, as the sheet's millimetres (WorldPoint::fromMillimeters),
// exact at any distance. They hand construction the world points they name.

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
		return world::WorldPoint::fromMillimeters(world::WorldPoint{}.sheet(), millimeters);
	}

	[[nodiscard]] inline world::WorldPoint at(std::int64_t x, std::int64_t y) {
		return at(geometry::Vec2i64{x, y});
	}

	// The frame at the landing, a chunk corner, whose millimetres are the tests' literals within its reach.
	[[nodiscard]] inline world::Frame landingFrame() {
		return world::Frame::at(world::WorldPoint{});
	}

	// landingFrame() under its old name, for the tests outside construction and nav still calling it.
	[[nodiscard]] inline world::Frame playFrame() {
		return landingFrame();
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

	// The point's millimetres from the landing, nearest, ties up.
	[[nodiscard]] inline geometry::Vec2i64 millimeters(const world::WorldPoint& point) {
		return point.millimeters();
	}

	[[nodiscard]] inline geometry::Ring millimeters(const world::PointRing& ring) {
		geometry::Ring out;
		out.reserve(ring.size());
		for (const world::WorldPoint& point : ring) {
			out.push_back(point.millimeters());
		}
		return out;
	}

} // namespace construction::test
