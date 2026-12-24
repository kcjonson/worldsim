#include "WalkCamera.h"

#include <world/camera/WorldCamera.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace world_sim::walk {

	namespace {

		constexpr double kPanSpeed = 200.0; // the game scene's
		constexpr double kEasing = 10.0;
		constexpr double kSettledMeters = 1e-3;
		constexpr double kPoleMeters = 2.0;

	} // namespace

	void WalkCamera::lookAt(const glm::dvec3& direction) {
		middle = glm::normalize(direction);
		target = middle;
	}

	void WalkCamera::move(const glm::dvec2& way, double seconds, double radiusMeters) {
		const worldview::globe::GroundCamera flat({.above = target, .radiusMeters = radiusMeters});
		const glm::dvec3					 next = flat.directionAt(way * (kPanSpeed / level * seconds));
		if (std::sqrt(next.x * next.x + next.y * next.y) * radiusMeters > kPoleMeters) {
			target = next;
		}
	}

	void WalkCamera::update(double seconds, double radiusMeters) {
		middle = glm::normalize(glm::mix(middle, target, std::min(1.0, kEasing * seconds)));
		if (glm::length(middle - target) * radiusMeters < kSettledMeters) {
			middle = target;
		}
	}

	void WalkCamera::zoomIn() {
		const auto next = std::ranges::upper_bound(world::kZoomLevels, level);
		level = next != world::kZoomLevels.end() ? *next : level;
	}

	void WalkCamera::zoomOut() {
		const auto here = std::ranges::lower_bound(world::kZoomLevels, level);
		level = here != world::kZoomLevels.begin() ? *std::prev(here) : level;
	}

	void WalkCamera::setZoom(float wanted) {
		level = std::clamp(wanted, 0.1F, 25.0F);
	}

	worldview::globe::GroundCamera WalkCamera::ground(double radiusMeters, const glm::dvec2& viewport) const {
		return worldview::globe::GroundCamera(
			{.above = middle, .radiusMeters = radiusMeters, .pixelsPerMeter = kPixelsPerMeter * level, .viewport = viewport}
		);
	}

} // namespace world_sim::walk
