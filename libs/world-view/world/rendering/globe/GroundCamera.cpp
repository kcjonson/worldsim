#include "GroundCamera.h"

#include <glm/geometric.hpp>

#include <cmath>

namespace worldview::globe {

	GroundCamera::GroundCamera(const Args& args)
		: upAxis(glm::normalize(args.above)),
		  radius(args.radiusMeters),
		  scale(args.pixelsPerMeter),
		  size(args.viewport) {
		const double fromAxis = std::sqrt(upAxis.x * upAxis.x + upAxis.y * upAxis.y);
		eastAxis = fromAxis > 0.0 ? glm::dvec3{-upAxis.y / fromAxis, upAxis.x / fromAxis, 0.0} : glm::dvec3{0.0, 1.0, 0.0};
		southAxis = glm::cross(eastAxis, upAxis);
	}

	glm::dvec2 GroundCamera::metersTo(const glm::dvec3& direction) const {
		return glm::dvec2{glm::dot(direction, eastAxis), glm::dot(direction, southAxis)} * (radius / glm::dot(direction, upAxis));
	}

	glm::dvec3 GroundCamera::directionAt(const glm::dvec2& meters) const {
		return glm::normalize(upAxis * radius + eastAxis * meters.x + southAxis * meters.y);
	}

	double GroundCamera::reachMeters() const {
		return 0.5 * glm::length(size) / scale;
	}

} // namespace worldview::globe
