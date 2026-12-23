#include "WorldCamera.h"

#include <glm/vec2.hpp>

namespace world {

	namespace {

		// The world's size on the screen, in metres.
		glm::dvec2 viewMeters(int viewportWidth, int viewportHeight, float pixelsPerMeter, float zoom) {
			const double metersPerPixel = 1.0 / (static_cast<double>(pixelsPerMeter) * static_cast<double>(zoom));
			return {static_cast<double>(viewportWidth) * metersPerPixel, static_cast<double>(viewportHeight) * metersPerPixel};
		}

	} // namespace

	void WorldCamera::move(float dx, float dy, float dt) {
		// Scale pan speed inversely with zoom so screen distance feels consistent
		const float effectiveSpeed = m_panSpeed / m_zoom;
		m_targetCenter = m_targetCenter + glm::vec2(dx * effectiveSpeed * dt, dy * effectiveSpeed * dt);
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
	}

	WorldPoint WorldCamera::screenToWorld(float screenX, float screenY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::dvec2 view = viewMeters(viewportWidth, viewportHeight, pixelsPerMeter, m_zoom);
		const double	 across = static_cast<double>(screenX) / static_cast<double>(viewportWidth) - 0.5;
		const double	 down = static_cast<double>(screenY) / static_cast<double>(viewportHeight) - 0.5;
		return m_center + glm::dvec2(across * view.x, down * view.y);
	}

	cedar::Vec2 WorldCamera::worldToScreen(WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::vec2 fromCenter = offset(m_center, point);
		const float		scale = pixelsPerMeter * m_zoom;
		return cedar::Vec2{
			fromCenter.x * scale + static_cast<float>(viewportWidth) * 0.5F,
			fromCenter.y * scale + static_cast<float>(viewportHeight) * 0.5F,
		};
	}

	VisibleArea WorldCamera::visibleArea(int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const glm::dvec2 view = viewMeters(viewportWidth, viewportHeight, pixelsPerMeter, m_zoom);
		return {.low = m_center + view * -0.5, .sizeMeters = view};
	}

} // namespace world
