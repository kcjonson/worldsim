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

	} // namespace

	WorldCamera::Angles WorldCamera::anglesOf(WorldPoint point) {
		const glm::dvec3 toward(directionOf(point.place()));
		return {.latitude = std::atan2(toward.z, std::hypot(toward.x, toward.y)), .longitude = std::atan2(toward.y, toward.x)};
	}

	WorldPoint WorldCamera::pointAt(const Angles& angles) {
		const double ring = std::cos(angles.latitude);
		return WorldPoint(placeToward(
			WorldGrid::active().planet(),
			glm::dvec3{ring * std::cos(angles.longitude), ring * std::sin(angles.longitude), std::sin(angles.latitude)}
		));
	}

	void WorldCamera::setCenter(WorldPoint center) {
		m_center = center;
		target = anglesOf(center);
		fromTarget = {};
		groundTurn.setMiddle(m_center);
	}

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
		const glm::dvec2 speed = glm::dvec2(dx, dy) * static_cast<double>(m_panSpeed / m_zoom);
		constexpr double kFastestTurn = std::numbers::pi / 4.0;
		const double	 fastestRound = kFastestTurn * planetRadius() * std::cos(target.latitude);
		return {std::clamp(speed.x, -fastestRound, fastestRound), speed.y};
	}

	void WorldCamera::move(float dx, float dy, float dt) {
		const glm::dvec2 turned = speedFor(dx, dy) * static_cast<double>(dt) / planetRadius();
		if (turned == glm::dvec2(0.0)) {
			return;
		}
		constexpr double kNearestPole = std::numbers::pi / 2.0 - 1e-9;
		const double	 latitude = std::clamp(target.latitude - turned.y, -kNearestPole, kNearestPole);
		const double	 round = turned.x / std::cos(target.latitude);
		fromTarget.latitude += target.latitude - latitude;
		fromTarget.longitude -= round;
		target = {.latitude = latitude, .longitude = std::remainder(target.longitude + round, 2.0 * std::numbers::pi)};
	}

	void WorldCamera::keepOffPoles(int viewportHeight, float pixelsPerMeter, CoveredEdges covered) {
		// Between the pole and the edge of the view: this share of the view's height, or what is covered there and the rock,
		// a metre and a little to spare.
		constexpr double kShare = 0.12;
		constexpr double kRockMeters = 1.2;
		const double	 height = viewMeters(1, viewportHeight, pixelsPerMeter, m_zoom).y;
		const auto		 furthest = [&](float coveredPixels) {
			  const double coveredMeters = static_cast<double>(coveredPixels) / static_cast<double>(pixelsPerMeter * m_zoom);
			  const double stop = height / 2.0 - std::max(coveredMeters + kRockMeters, height * kShare);
			  return std::numbers::pi / 2.0 - std::max(stop, 0.0) / planetRadius();
		};
		const double north = furthest(covered.top);
		const double south = -furthest(covered.bottom);
		const double middle = target.latitude + fromTarget.latitude;
		const double held = std::clamp(middle, south, north);
		target.latitude = std::clamp(target.latitude, south, north);
		fromTarget.latitude = held - target.latitude;
		if (held != middle) {
			m_center = pointAt({.latitude = held, .longitude = target.longitude + fromTarget.longitude});
			groundTurn.setMiddle(m_center);
		}
	}

	void WorldCamera::update(float dt) {
		if (fromTarget.latitude == 0.0 && fromTarget.longitude == 0.0) {
			return;
		}
		constexpr float kSmoothFactor = 10.0F;
		const double	left = static_cast<double>(1.0F - std::min(1.0F, kSmoothFactor * dt));
		fromTarget = {.latitude = fromTarget.latitude * left, .longitude = fromTarget.longitude * left};
		// The easing alone never arrives, so what is keyed on the point under a still pointer would keep changing.
		// A sixth of a pixel at the closest zoom level.
		constexpr double kSettledMeters = 1e-3;
		if (planetRadius() * std::hypot(fromTarget.latitude, fromTarget.longitude * std::cos(target.latitude)) < kSettledMeters) {
			fromTarget = {};
		}
		m_center = pointAt({.latitude = target.latitude + fromTarget.latitude, .longitude = target.longitude + fromTarget.longitude});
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

	bool WorldCamera::zoomAbout(
		cedar::Vec2 screen, bool in, int viewportWidth, int viewportHeight, float pixelsPerMeter, CoveredEdges covered
	) {
		const WorldCamera before = *this;
		const WorldPoint  place = screenToWorld(screen.x, screen.y, viewportWidth, viewportHeight, pixelsPerMeter);
		if (in) {
			zoomIn();
		} else {
			zoomOut();
		}
		if (m_zoom == before.m_zoom) {
			return false;
		}
		constexpr double kSameGroundMeters = 0.003; // the two places' own rounding
		const auto		 isUnderPointer = [&] {
			  return distanceMeters(place, screenToWorld(screen.x, screen.y, viewportWidth, viewportHeight, pixelsPerMeter)) <= kSameGroundMeters;
		};
		// The view turns as its centre goes east or west, so far from the centre the ground takes more than one try.
		constexpr int kMostTries = 8;
		for (int tries = 0; tries < kMostTries && !isUnderPointer(); ++tries) {
			const cedar::Vec2 off = worldToScreen(place, viewportWidth, viewportHeight, pixelsPerMeter) - screen;
			setCenter(screenToWorld(
				static_cast<float>(viewportWidth) * 0.5F + off.x,
				static_cast<float>(viewportHeight) * 0.5F + off.y,
				viewportWidth,
				viewportHeight,
				pixelsPerMeter
			));
		}
		keepOffPoles(viewportHeight, pixelsPerMeter, covered);
		if (!isUnderPointer()) {
			*this = before;
			return false;
		}
		return true;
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
