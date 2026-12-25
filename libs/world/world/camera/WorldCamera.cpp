#include "WorldCamera.h"

#include "world/coordinates/WorldGrid.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>


namespace world {

	namespace {

		// The world's size on the screen, in metres.
		glm::dvec2 viewMeters(int viewportWidth, int viewportHeight, float pixelsPerMeter, float zoom) {
			const double metersPerPixel = 1.0 / (static_cast<double>(pixelsPerMeter) * static_cast<double>(zoom));
			return {static_cast<double>(viewportWidth) * metersPerPixel, static_cast<double>(viewportHeight) * metersPerPixel};
		}

		double planetRadius() { return static_cast<double>(WorldGrid::active().planet().radiusMillimeters()) * 1e-3; }

		struct Angles {
			double latitude;
			double longitude;
		};
		Angles anglesOf(WorldPoint point) {
			const glm::dvec3 toward(directionOf(point.place()));
			return {.latitude = std::atan2(toward.z, std::hypot(toward.x, toward.y)), .longitude = std::atan2(toward.y, toward.x)};
		}
		WorldPoint pointAt(const Angles& angles) {
			const double ring = std::cos(angles.latitude);
			return WorldPoint(placeToward(
				WorldGrid::active().planet(),
				glm::dvec3{ring * std::cos(angles.longitude), ring * std::sin(angles.longitude), std::sin(angles.latitude)}
			));
		}

	} // namespace

	GroundBox VisibleGround::boxFrom(WorldPoint place) const {
		const Frame frame = Frame::at(place);
		glm::dvec2	low = frame.metersExact(corners.front());
		glm::dvec2	high = low;
		for (const WorldPoint& corner : corners) {
			const glm::dvec2 at = frame.metersExact(corner);
			low = glm::min(low, at);
			high = glm::max(high, at);
		}
		return {.low = low, .size = high - low};
	}

	glm::dvec2 WorldCamera::speedFor(float dx, float dy) const {
		// The slower the closer, so that the ground crosses the screen at one speed.
		return glm::dvec2(dx, dy) * static_cast<double>(m_panSpeed / m_zoom);
	}

	void WorldCamera::move(float dx, float dy, float dt) {
		const glm::dvec2 turned = speedFor(dx, dy) * static_cast<double>(dt) / planetRadius();
		if (turned == glm::dvec2(0.0)) {
			return;
		}
		constexpr double kNearestPole = std::numbers::pi / 2.0 - 1e-9;
		const Angles	 at = anglesOf(m_targetCenter);
		m_targetCenter = pointAt(
			{.latitude = std::clamp(at.latitude - turned.y, -kNearestPole, kNearestPole),
			 .longitude = at.longitude + turned.x / std::cos(at.latitude)}
		);
		fromTarget = offsetExact(m_targetCenter, m_center);
	}

	void WorldCamera::keepOffPoles(int viewportHeight, float pixelsPerMeter) {
		// Between the rock and the edge of the view: this share of the view's height, or as far as shows it whole. Either is
		// past the bars along the top and the bottom.
		constexpr double kShare = 0.12;
		constexpr double kMeters = 1.8;
		const double	 height = viewMeters(1, viewportHeight, pixelsPerMeter, m_zoom).y;
		const double	 stop = height / 2.0 - std::max(kMeters, height * kShare);
		const double	 furthest = std::numbers::pi / 2.0 - std::max(stop, 0.0) / planetRadius();
		for (WorldPoint* const place : {&m_center, &m_targetCenter}) {
			if (const Angles at = anglesOf(*place); std::abs(at.latitude) > furthest) {
				*place = pointAt({.latitude = std::copysign(furthest, at.latitude), .longitude = at.longitude});
				fromTarget = offsetExact(m_targetCenter, m_center);
			}
		}
		groundTurn.setMiddle(m_center);
	}

	void WorldCamera::update(float dt) {
		constexpr float kSmoothFactor = 10.0F;
		const float		t = std::min(1.0F, kSmoothFactor * dt);
		fromTarget *= static_cast<double>(1.0F - t);
		// The easing alone never arrives, so what is keyed on the point under a still pointer would keep changing.
		// A sixth of a pixel at the closest zoom level.
		constexpr double kSettledMeters = 1e-3;
		if (glm::length(fromTarget) < kSettledMeters) {
			fromTarget = glm::dvec2(0.0);
		}
		m_center = m_targetCenter + fromTarget;
		groundTurn.setMiddle(m_center);
	}

	WorldPoint WorldCamera::screenToWorld(float screenX, float screenY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::dvec2 size = viewMeters(viewportWidth, viewportHeight, pixelsPerMeter, m_zoom);
		const double	 across = static_cast<double>(screenX) / static_cast<double>(viewportWidth) - 0.5;
		const double	 down = static_cast<double>(screenY) / static_cast<double>(viewportHeight) - 0.5;
		return groundTurn.placeFromMiddle({across * size.x, down * size.y});
	}

	cedar::Vec2 WorldCamera::worldToScreen(WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::vec2 fromCenter = glm::vec2(groundTurn.fromMiddle(point));
		const float		scale = pixelsPerMeter * m_zoom;
		return cedar::Vec2{
			fromCenter.x * scale + static_cast<float>(viewportWidth) * 0.5F,
			fromCenter.y * scale + static_cast<float>(viewportHeight) * 0.5F,
		};
	}

	cedar::Vec2 WorldCamera::worldToScreen(const Footing& footing, WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::vec2 fromCenter(footing.meters(point));
		return fromCenter * (pixelsPerMeter * m_zoom) + glm::vec2(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight)) * 0.5F;
	}

	VisibleGround WorldCamera::visibleGround(int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::dvec2 half = viewMeters(viewportWidth, viewportHeight, pixelsPerMeter, m_zoom) * 0.5;
		return {.corners = {
					groundTurn.placeFromMiddle({-half.x, -half.y}),
					groundTurn.placeFromMiddle({half.x, -half.y}),
					groundTurn.placeFromMiddle({half.x, half.y}),
					groundTurn.placeFromMiddle({-half.x, half.y}),
				}};
	}

} // namespace world
