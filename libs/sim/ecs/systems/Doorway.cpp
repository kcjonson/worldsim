#include "Doorway.h"

#include <construction/OpeningGeometry.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ecs {

namespace cons = construction;

namespace {
	// Collision leaves a body against a wall by up to a place's rounding inside it: he is beside the doorway, not in it.
	constexpr double kTouchMeters = 0.002;
} // namespace

bool Doorway::holdsPartOf(const world::WorldPoint& body, double radiusMeters) const {
	if (!frame.reaches(body)) {
		return false;
	}
	const glm::dvec2 at = frame.metersExact(body);
	const glm::dvec2 off = glm::max(glm::abs(glm::dvec2(glm::dot(at, along), glm::dot(at, across))) - halfMeters, glm::dvec2(0.0));
	return glm::length(off) < radiusMeters - kTouchMeters;
}

std::array<world::WorldPoint, 2> Doorway::placesBeside(const world::WorldPoint& body, double radiusMeters, double marginMeters) const {
	const glm::dvec2 at = frame.metersExact(body);
	const glm::dvec2 straightAcross = along * glm::dot(at, along);
	const glm::dvec2 out = across * (halfMeters.y + radiusMeters + marginMeters);
	const double	 nearer = glm::dot(at, across) < 0.0 ? -1.0 : 1.0;
	return {frame.point(straightAcross + out * nearer), frame.point(straightAcross - out * nearer)};
}

std::optional<Doorway::Span> Doorway::spanOf(const world::WorldPoint& from, const world::WorldPoint& to) const {
	if (!frame.reaches(from) || !frame.reaches(to)) {
		return std::nullopt;
	}
	const glm::dvec2 start = frame.metersExact(from);
	const glm::dvec2 run = frame.metersExact(to) - start;
	Span			 span{.enters = 0.0, .leaves = 1.0};
	for (const auto& [axis, half] : {std::pair{along, halfMeters.x}, std::pair{across, halfMeters.y}}) {
		const double at = glm::dot(start, axis);
		const double step = glm::dot(run, axis);
		if (step == 0.0) {
			if (std::abs(at) >= half) {
				return std::nullopt;
			}
			continue;
		}
		const double one = (-half - at) / step;
		const double other = (half - at) / step;
		span.enters = std::max(span.enters, std::min(one, other));
		span.leaves = std::min(span.leaves, std::max(one, other));
	}
	return span.enters < span.leaves ? std::optional(span) : std::nullopt;
}

std::optional<Doorway> Doorway::of(const cons::ConstructionWorld& constructionWorld, const cons::Opening& opening) {
	const cons::WallSegment* wall = constructionWorld.getSegment(opening.segment);
	if (wall == nullptr || opening.state != cons::FoundationState::Built || !cons::isDoor(opening)) {
		return std::nullopt;
	}
	const world::Frame&	 structure = constructionWorld.structureFrame(wall->structure);
	const geometry::Ring footprint = cons::openingFootprint(constructionWorld, structure, opening);
	if (footprint.size() != 4) {
		return std::nullopt;
	}
	Doorway doorway;
	doorway.corners = structure.ring(footprint);
	doorway.frame = world::Frame::at(world::lerp(doorway.corners[0], doorway.corners[2], 0.5));
	const glm::dvec2 corner = doorway.frame.metersExact(doorway.corners[1]);
	const glm::dvec2 along = corner - doorway.frame.metersExact(doorway.corners[0]);
	const glm::dvec2 across = doorway.frame.metersExact(doorway.corners[2]) - corner;
	doorway.halfMeters = {glm::length(along) * 0.5, glm::length(across) * 0.5};
	doorway.along = glm::normalize(along);
	doorway.across = glm::normalize(across);
	return doorway;
}

} // namespace ecs
