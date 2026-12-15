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

	void WorldCamera::setPosition(WorldPosition pos) {
		setCenter(WorldPoint{} + glm::vec2(pos.x, pos.y));
	}

	WorldPosition WorldCamera::position() const {
		const glm::vec2 meters = offset(WorldPoint{}, m_center);
		return {meters.x, meters.y};
	}

	cedar::Rect WorldCamera::getVisibleRect(int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const float			worldWidth = static_cast<float>(viewportWidth) / (pixelsPerMeter * m_zoom);
		const float			worldHeight = static_cast<float>(viewportHeight) / (pixelsPerMeter * m_zoom);
		const WorldPosition at = position();
		return cedar::Rect{at.x - worldWidth * 0.5F, at.y - worldHeight * 0.5F, worldWidth, worldHeight};
	}

	std::pair<WorldPosition, WorldPosition> WorldCamera::getVisibleCorners(int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const cedar::Rect rect = getVisibleRect(viewportWidth, viewportHeight, pixelsPerMeter);
		return {WorldPosition{rect.x, rect.y}, WorldPosition{rect.x + rect.width, rect.y + rect.height}};
	}

	cedar::Vec2 WorldCamera::worldToScreen(float worldX, float worldY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const {
		const cedar::Rect rect = getVisibleRect(viewportWidth, viewportHeight, pixelsPerMeter);
		const float		  normalizedX = (worldX - rect.x) / rect.width;
		const float		  normalizedY = (worldY - rect.y) / rect.height;
		return cedar::Vec2{normalizedX * static_cast<float>(viewportWidth), normalizedY * static_cast<float>(viewportHeight)};
	}

} // namespace world
