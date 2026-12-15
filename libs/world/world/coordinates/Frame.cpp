#include "Frame.h"

#include "world/coordinates/Nanometers.h"
#include "world/coordinates/WorldGrid.h"

#include <cassert>
#include <cstdlib>

namespace world {

	using namespace nanometers;

	Frame::Frame(ChunkCoordinate anchorChunk)
		: anchor(anchorChunk, glm::dvec2(0.0)),
		  reachNanometers(WorldGrid::active().frameReachNanometers()) {
		assert(WorldGrid::active().contains(anchor.chunk()) && "a frame is anchored at a chunk of the sheet");
	}

	Frame Frame::at(WorldPoint subject) {
		return Frame(subject.chunk());
	}

	WorldPoint::Nanometers Frame::fromAnchor(WorldPoint point) const {
		assert(reaches(point) && "a point outside the frame's reach");
		return WorldPoint::difference(anchor, point);
	}

	bool Frame::reaches(WorldPoint point) const {
		if (point.sheet() != anchor.sheet()) {
			return false;
		}
		const WorldPoint::Nanometers gap = WorldPoint::difference(anchor, point);
		return std::abs(gap.x) <= reachNanometers && std::abs(gap.y) <= reachNanometers;
	}

	glm::vec2 Frame::meters(WorldPoint point) const {
		const glm::dvec2 exact = metersExact(point);
		return {static_cast<float>(exact.x), static_cast<float>(exact.y)};
	}

	glm::dvec2 Frame::metersExact(WorldPoint point) const {
		const WorldPoint::Nanometers gap = fromAnchor(point);
		return {toMeters(gap.x), toMeters(gap.y)};
	}

	geometry::Vec2i64 Frame::millimeters(WorldPoint point) const {
		const WorldPoint::Nanometers gap = fromAnchor(point);
		return {toMillimeters(gap.x), toMillimeters(gap.y)};
	}

	WorldPoint Frame::point(glm::vec2 meters) const {
		return anchor + meters;
	}

	WorldPoint Frame::point(glm::dvec2 meters) const {
		return anchor + meters;
	}

	WorldPoint Frame::point(geometry::Vec2i64 frameMillimeters) const {
		const std::int64_t reachMillimeters = reachNanometers / kPerMillimeter;
		assert(std::abs(frameMillimeters.x) <= reachMillimeters && std::abs(frameMillimeters.y) <= reachMillimeters);
		return anchor.shifted({.x = frameMillimeters.x * kPerMillimeter, .y = frameMillimeters.y * kPerMillimeter});
	}

	geometry::Ring Frame::millimeters(const PointRing& ring) const {
		geometry::Ring result;
		result.reserve(ring.size());
		for (const WorldPoint& vertex : ring) {
			result.push_back(millimeters(vertex));
		}
		return result;
	}

	PointRing Frame::ring(const geometry::Ring& frameMillimeters) const {
		PointRing result;
		result.reserve(frameMillimeters.size());
		for (const geometry::Vec2i64& vertex : frameMillimeters) {
			result.push_back(point(vertex));
		}
		return result;
	}

	geometry::Vec2i64 rounded(const geometry::Vec2i64& vertex, geometry::Vec2d offsetMillimeters) {
		const auto millimeters = [](double offset) {
			return nanometers::toMillimeters(nanometers::roundHalfUp(offset * static_cast<double>(nanometers::kPerMillimeter)));
		};
		return vertex + geometry::Vec2i64{millimeters(offsetMillimeters.x), millimeters(offsetMillimeters.y)};
	}

	geometry::Vec2d differenceMillimeters(const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
		const geometry::Vec2i64 difference = to - from;
		return {static_cast<double>(difference.x), static_cast<double>(difference.y)};
	}

} // namespace world
