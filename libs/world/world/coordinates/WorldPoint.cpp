#include "WorldPoint.h"

#include "world/coordinates/WorldGrid.h"

#include <globe/Frame.h>

#include <cmath>

namespace world {

	namespace {

		geometry::globe::Frame frameAt(const WorldPoint& point) {
			return {WorldGrid::active().planet(), point.place()};
		}

	} // namespace

	WorldPoint WorldPoint::fromMiddle(ChunkCoordinate chunk, glm::dvec2 meters) {
		return WorldGrid::active().chunkFrame(chunk).toPlace(meters);
	}

	ChunkCoordinate WorldPoint::chunk() const {
		return WorldGrid::active().chunkAt(*this);
	}

	glm::dvec2 WorldPoint::metersFromMiddle() const {
		return WorldGrid::active().metersFromMiddle(chunk(), *this);
	}

	glm::dvec2 offsetExact(const WorldPoint& from, const WorldPoint& to) {
		return frameAt(from).toMeters(to.place());
	}

	glm::vec2 offset(const WorldPoint& from, const WorldPoint& to) {
		return glm::vec2(offsetExact(from, to));
	}

	double distanceMeters(const WorldPoint& a, const WorldPoint& b) {
		return geometry::globe::groundDistanceMeters(WorldGrid::active().planet(), a.place(), b.place());
	}

	glm::dvec2 directionTo(const WorldPoint& from, const WorldPoint& to) {
		return geometry::globe::groundDirection(frameAt(from), to.place());
	}

	WorldPoint operator+(const WorldPoint& point, glm::vec2 offsetMeters) {
		return point + glm::dvec2(offsetMeters);
	}

	WorldPoint operator+(const WorldPoint& point, glm::dvec2 offsetMeters) {
		if (!std::isfinite(offsetMeters.x) || !std::isfinite(offsetMeters.y)) {
			assert(false && "a non-finite offset added to a world point");
			return point;
		}
		return offsetMeters == glm::dvec2(0.0) ? point : WorldPoint(frameAt(point).toPlace(offsetMeters));
	}

	WorldPoint lerp(const WorldPoint& a, const WorldPoint& b, double t) {
		if (t == 0.0) {
			return a;
		}
		if (t == 1.0) {
			return b;
		}
		const geometry::globe::Frame frame = frameAt(a);
		return frame.toPlace(frame.toMeters(b.place()) * t);
	}

} // namespace world
