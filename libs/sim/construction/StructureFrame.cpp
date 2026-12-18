#include "StructureFrame.h"

#include <ecs/EntityPosition.h>
#include <world/coordinates/Nanometers.h>
#include <world/coordinates/WorldGrid.h>

#include <cassert>
#include <cstdlib>

namespace construction {

	std::int64_t structureSpanMillimeters() {
		using namespace world::nanometers;
		return (world::WorldGrid::active().frameReachNanometers() - kPerChunk) / 3 / kPerMillimeter;
	}

	bool withinStructureSpan(const world::PointRing& ring) {
		if (ring.empty()) {
			return true;
		}
		const std::int64_t span = structureSpanMillimeters();
		const world::Frame frame = ringFrame(ring);
		const geometry::Vec2i64 first = frame.millimeters(ring.front());
		for (const world::WorldPoint& vertex : ring) {
			if (!frame.reaches(vertex)) {
				return false;
			}
			const geometry::Vec2i64 gap = frame.millimeters(vertex) - first;
			if (std::abs(gap.x) > span || std::abs(gap.y) > span) {
				return false;
			}
		}
		return true;
	}

	world::Frame ringFrame(const world::PointRing& ring) {
		assert(!ring.empty() && "a stored ring has a first vertex");
		return world::Frame::at(ring.front());
	}

	std::optional<geometry::Vec2i64> inFrame(const world::Frame& frame, const world::WorldPoint& point) {
		if (!frame.reaches(point)) {
			return std::nullopt;
		}
		return frame.millimeters(point);
	}

	std::optional<geometry::Ring> inFrame(const world::Frame& frame, const world::PointRing& ring) {
		geometry::Ring result;
		result.reserve(ring.size());
		for (const world::WorldPoint& vertex : ring) {
			if (!frame.reaches(vertex)) {
				return std::nullopt;
			}
			result.push_back(frame.millimeters(vertex));
		}
		return result;
	}

} // namespace construction

namespace construction {

	std::optional<WallInFrame> inFrame(const world::Frame& frame, const ConstructionWorld& world, const WallSegment& wall) {
		const Vertex* from = world.getVertex(wall.v0);
		const Vertex* to = world.getVertex(wall.v1);
		if (from == nullptr || to == nullptr || !frame.reaches(from->point) || !frame.reaches(to->point) ||
			!frame.reaches(wall.lineStart) || !frame.reaches(wall.lineEnd)) {
			return std::nullopt;
		}
		return WallInFrame{
			.start = frame.millimeters(from->point),
			.end = frame.millimeters(to->point),
			.lineStart = frame.millimeters(wall.lineStart),
			.lineEnd = frame.millimeters(wall.lineEnd),
		};
	}

	std::optional<geometry::Vec2i64> vertexInFrame(const world::Frame& frame, const ConstructionWorld& world, VertexId id) {
		const Vertex* vertex = world.getVertex(id);
		if (vertex == nullptr) {
			return std::nullopt;
		}
		return inFrame(frame, vertex->point);
	}

	geometry::Vec2i64 millimetersBetween(const world::WorldPoint& from, const world::WorldPoint& to) {
		const world::Frame frame = world::Frame::at(from);
		return frame.millimeters(to) - frame.millimeters(from);
	}

	geometry::Vec2i64 playFrameOffsetMillimeters(const world::Frame& frame) {
		return ecs::playFrameMillimeters(frame.point(geometry::Vec2i64{0, 0}));
	}

} // namespace construction
