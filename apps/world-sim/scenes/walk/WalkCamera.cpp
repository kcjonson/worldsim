#include "WalkCamera.h"

#include <world/camera/WorldCamera.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace world_sim::walk {

	namespace {

		constexpr double kPanSpeed = 200.0; // the game scene's
		constexpr double kEasing = 10.0;
		constexpr double kSettledMeters = 1e-3;

		// Between the rock and the edge of the view at the stop: this share of the view's height, or as far as shows it whole.
		constexpr double kStopShare = 0.05;
		constexpr double kStopMeters = 1.5;

		struct Angles {
			double latitude;
			double longitude;
		};
		Angles anglesOf(const glm::dvec3& direction) {
			return {std::atan2(direction.z, std::hypot(direction.x, direction.y)), std::atan2(direction.y, direction.x)};
		}
		glm::dvec3 directionAt(const Angles& angles) {
			const double ring = std::cos(angles.latitude);
			return {ring * std::cos(angles.longitude), ring * std::sin(angles.longitude), std::sin(angles.latitude)};
		}

		glm::dvec3 movedBy(const glm::dvec3& direction, const glm::dvec2& radians) {
			constexpr double kNearestPole = std::numbers::pi / 2.0 - 1e-9;
			const Angles	 at = anglesOf(direction);
			return directionAt(
				{.latitude = std::clamp(at.latitude - radians.y, -kNearestPole, kNearestPole),
				 .longitude = at.longitude + radians.x / std::cos(at.latitude)}
			);
		}

	} // namespace

	void WalkCamera::lookAt(const glm::dvec3& direction) {
		middle = glm::normalize(direction);
		target = middle;
	}

	glm::dvec2 WalkCamera::speedFor(const glm::dvec2& way) const {
		return way * (kPanSpeed / level);
	}

	void WalkCamera::move(const glm::dvec2& meters, double radiusMeters) {
		target = movedBy(target, meters / radiusMeters);
	}

	void WalkCamera::shift(const glm::dvec2& meters, double radiusMeters) {
		middle = movedBy(middle, meters / radiusMeters);
		target = movedBy(target, meters / radiusMeters);
	}

	void WalkCamera::keepOffPoles(double radiusMeters, double viewportHeight) {
		const double height = viewportHeight / (kPixelsPerMeter * level);
		const double stop = height / 2.0 - std::max(kStopMeters, height * kStopShare);
		const double furthest = std::numbers::pi / 2.0 - std::max(stop, 0.0) / radiusMeters;
		for (glm::dvec3* direction : {&middle, &target}) {
			const Angles at = anglesOf(*direction);
			if (std::abs(at.latitude) > furthest) {
				*direction = directionAt({.latitude = std::copysign(furthest, at.latitude), .longitude = at.longitude});
			}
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
