#pragma once

// WorldCamera - 2D camera for panning around the world.
// Its centre is a world point; every move adds a small offset to it (docs/technical/world-coordinates.md 3.1 and 7).

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <cedar/graphics/Rect.h>
#include <cedar/math/Types.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace world {

/// Predefined zoom levels for snap-to-zoom behavior
inline constexpr std::array<float, 13> kZoomLevels = {
	0.25F, 0.5F, 0.75F, 1.0F, 1.5F, 2.0F, 3.0F, 4.0F, 6.0F, 8.0F, 10.0F, 15.0F, 20.0F
};
inline constexpr size_t kDefaultZoomIndex = 6;  // 3.0x (displays as 100%)

/// Camera for 2D world view with panning support.
class WorldCamera {
  public:
	WorldCamera() : m_zoomIndex(kDefaultZoomIndex), m_zoom(kZoomLevels[kDefaultZoomIndex]) {}

	/// Jump to a place, with no smoothing.
	void setCenter(WorldPoint center) {
		m_center = center;
		m_targetCenter = center;
	}

	[[nodiscard]] WorldPoint center() const { return m_center; }

	[[nodiscard]] ChunkCoordinate currentChunk() const { return m_center.chunk(); }

	/// Set pan speed (world units per second)
	void setPanSpeed(float speed) { m_panSpeed = speed; }
	[[nodiscard]] float panSpeed() const { return m_panSpeed; }

	/// Set zoom level (1.0 = normal, >1 = zoomed in, <1 = zoomed out)
	void setZoom(float zoom) { m_zoom = std::max(0.1F, std::min(25.0F, zoom)); }
	[[nodiscard]] float zoom() const { return m_zoom; }

	/// Get current zoom index in kZoomLevels
	[[nodiscard]] size_t zoomIndex() const { return m_zoomIndex; }

	/// Zoom in one step (increase zoom level index)
	void zoomIn() {
		if (m_zoomIndex < kZoomLevels.size() - 1) {
			m_zoomIndex++;
			m_zoom = kZoomLevels[m_zoomIndex];
		}
	}

	/// Zoom out one step (decrease zoom level index)
	void zoomOut() {
		if (m_zoomIndex > 0) {
			m_zoomIndex--;
			m_zoom = kZoomLevels[m_zoomIndex];
		}
	}

	/// Set zoom to specific index
	void setZoomIndex(size_t index) {
		m_zoomIndex = std::min(index, kZoomLevels.size() - 1);
		m_zoom = kZoomLevels[m_zoomIndex];
	}

	/// Get zoom as percentage integer (100 = 3.0x, which is the "normal" view)
	[[nodiscard]] int zoomPercent() const { return static_cast<int>((m_zoom / 3.0F) * 100.0F); }

	/// Movement input (call each frame)
	/// @param dx Horizontal movement (-1 = left, +1 = right)
	/// @param dy Vertical movement (-1 = down, +1 = up)
	/// @param dt Delta time in seconds
	void move(float dx, float dy, float dt);

	/// Ease the centre towards where the pan has taken it.
	void update(float dt);

	/// The world point under a screen position (0,0 is the top left).
	[[nodiscard]] WorldPoint screenToWorld(float screenX, float screenY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// Where a world point is on the screen.
	[[nodiscard]] cedar::Vec2 worldToScreen(WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// Convert a world-space distance to screen pixels
	[[nodiscard]] float worldDistanceToScreen(float worldDistance, float pixelsPerMeter) const {
		return worldDistance * pixelsPerMeter * m_zoom;
	}

	// The play frame's float forms (docs/technical/world-coordinates.md 13), for the readers that have not moved to
	// points: the renderers (step 7), the tools' drawing (step 10), the dev views (step 9), the chunk manager, and the
	// visibility system (step 14). They go at step 16.

	void setPosition(WorldPosition pos);
	[[nodiscard]] WorldPosition position() const;
	[[nodiscard]] cedar::Rect getVisibleRect(int viewportWidth, int viewportHeight, float pixelsPerMeter) const;
	[[nodiscard]] std::pair<WorldPosition, WorldPosition> getVisibleCorners(int viewportWidth, int viewportHeight, float pixelsPerMeter) const;
	[[nodiscard]] cedar::Vec2 worldToScreen(float worldX, float worldY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

  private:
	WorldPoint m_center;
	WorldPoint m_targetCenter;
	float	   m_panSpeed = 500.0F;	// World units per second
	float	   m_zoom = 3.0F;
	size_t	   m_zoomIndex = kDefaultZoomIndex;
};

}  // namespace world
