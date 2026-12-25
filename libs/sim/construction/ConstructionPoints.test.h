#pragma once

// Construction tests write their shapes in millimetres from the landing, world::test::origin(), the zero of the
// Earth-sized main sheet the tests run on: readable literals, as the sheet's millimetres
// (WorldPoint::fromMillimeters), exact at any distance, a literal west of the zero across the sheet's seam. They
// hand construction the world points they name.

#include "ConstructionWorld.h"

#include <world/coordinates/Frame.h>
#include <world/coordinates/Nanometers.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <core/Period.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace construction::test {

	[[nodiscard]] inline world::WorldPoint at(const geometry::Vec2i64& millimeters) {
		return world::WorldPoint::fromMillimeters(world::Sheet::Main, millimeters);
	}

	[[nodiscard]] inline world::WorldPoint at(std::int64_t x, std::int64_t y) {
		return at(geometry::Vec2i64{x, y});
	}

	// The frame at the landing, a chunk corner, whose millimetres are the tests' literals within its reach.
	[[nodiscard]] inline world::Frame landingFrame() {
		return world::Frame::at(world::test::origin());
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

	// The point's millimetres from the sheet's zero, nearest, ties up, east or west of it the short way round.
	[[nodiscard]] inline geometry::Vec2i64 millimeters(const world::WorldPoint& point) {
		const std::int64_t		period = world::WorldGrid::active().extent(point.sheet()).highX / world::nanometers::kPerMillimeter;
		const geometry::Vec2i64	 sheet = point.millimeters();
		return {geometry::wrapDelta(sheet.x, period), sheet.y};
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
