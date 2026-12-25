#include "WorldCamera.h"

#include <glm/common.hpp>
#include <glm/vec2.hpp>


namespace world {

	namespace {

		// The world's size on the screen, in metres.
		glm::dvec2 viewMeters(int viewportWidth, int viewportHeight, float pixelsPerMeter, float zoom) {
			const double metersPerPixel = 1.0 / (static_cast<double>(pixelsPerMeter) * static_cast<double>(zoom));
			return {static_cast<double>(viewportWidth) * metersPerPixel, static_cast<double>(viewportHeight) * metersPerPixel};
		}

	} // namespace

	GroundBox VisibleGround::boxFrom(WorldPoint place) const {
		// The corners are read from the first, so a place half way round the world never sees two of them on opposite sides.
		glm::dvec2 low(0.0);
		glm::dvec2 high(0.0);
		for (const WorldPoint& corner : corners) {
			const glm::dvec2 fromFirst = offsetExact(corners.front(), corner);
			low = glm::min(low, fromFirst);
			high = glm::max(high, fromFirst);
		}
		return {.low = offsetExact(place, corners.front()) + low, .size = high - low};
	}

	void WorldCamera::move(float dx, float dy, float dt) {
		// Scale pan speed inversely with zoom so screen distance feels consistent
		const float effectiveSpeed = m_panSpeed / m_zoom;
		m_targetCenter = m_targetCenter + ViewTurn(turn()).toGround(glm::vec2(dx * effectiveSpeed * dt, dy * effectiveSpeed * dt));
	}

	void WorldCamera::update(float dt) {
		constexpr float kSmoothFactor = 10.0F;
		const float		t = std::min(1.0F, kSmoothFactor * dt);
		m_center = lerp(m_center, m_targetCenter, static_cast<double>(t));
		// The easing alone never arrives, so what is keyed on the point under a still pointer would keep changing.
		// A sixth of a pixel at the closest zoom level.
		constexpr double kSettledMeters = 1e-3;
		if (distanceMeters(m_center, m_targetCenter) < kSettledMeters) {
			m_center = m_targetCenter;
		}
		groundTurn.setMiddle(m_center);
	}

	WorldPoint WorldCamera::screenToWorld(float screenX, float screenY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::dvec2 size = viewMeters(viewportWidth, viewportHeight, pixelsPerMeter, m_zoom);
		const double	 across = static_cast<double>(screenX) / static_cast<double>(viewportWidth) - 0.5;
		const double	 down = static_cast<double>(screenY) / static_cast<double>(viewportHeight) - 0.5;
		return groundTurn.place(m_center, {across * size.x, down * size.y});
	}

	cedar::Vec2 WorldCamera::worldToScreen(WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::vec2 fromCenter = groundTurn.meters(m_center, point);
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
					groundTurn.place(m_center, {-half.x, -half.y}),
					groundTurn.place(m_center, {half.x, -half.y}),
					groundTurn.place(m_center, {half.x, half.y}),
					groundTurn.place(m_center, {-half.x, half.y}),
				}};
	}

} // namespace world
