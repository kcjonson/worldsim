#include "Frame.h"

#include "world/coordinates/WorldGrid.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <iterator>

namespace world {

	Frame::Frame(ChunkCoordinate chunk)
		: flat(WorldGrid::active().chunkFrame(chunk)) {}

	Frame Frame::at(const WorldPoint& place) {
		return Frame(geometry::globe::Frame(WorldGrid::active().planet(), place.place()));
	}

	bool Frame::reaches(const WorldPoint& point) const {
		return flat && point.isSomewhere() &&
			   glm::length(flat->toMeters(point.place())) <= static_cast<double>(WorldGrid::active().planet().radiusMillimeters()) * 1e-3;
	}

	geometry::Vec2i64 Frame::millimeters(const WorldPoint& point) const {
		assert(reaches(point) && "a point too far off to measure in a frame");
		return globe().toMillimeters(point.place());
	}

	geometry::Ring Frame::millimeters(const PointRing& ring) const {
		geometry::Ring result;
		result.reserve(ring.size());
		std::ranges::transform(ring, std::back_inserter(result), [this](const WorldPoint& vertex) { return millimeters(vertex); });
		return result;
	}

	PointRing Frame::ring(const geometry::Ring& frameMillimeters) const {
		PointRing result;
		result.reserve(frameMillimeters.size());
		std::ranges::transform(frameMillimeters, std::back_inserter(result), [this](const geometry::Vec2i64& vertex) {
			return point(vertex);
		});
		return result;
	}

	double Frame::turnTo(const Frame& other) const {
		const glm::dvec3& east = globe().east();
		return std::atan2(glm::dot(east, other.globe().south()), glm::dot(east, other.globe().east()));
	}

	bool Frame::operator==(const Frame& other) const {
		return flat.has_value() == other.flat.has_value() && (!flat || flat->origin() == other.flat->origin());
	}

	geometry::Vec2i64 rounded(const geometry::Vec2i64& vertex, geometry::Vec2d offsetMillimeters) {
		return geometry::offsetRounded(vertex, offsetMillimeters.x, offsetMillimeters.y);
	}

	geometry::Vec2d differenceMillimeters(const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
		const geometry::Vec2i64 difference = to - from;
		return {static_cast<double>(difference.x), static_cast<double>(difference.y)};
	}

} // namespace world
