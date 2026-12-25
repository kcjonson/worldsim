#pragma once

// WorldCamera - 2D camera for panning around the world.
// It looks straight down at its centre, a place, with north up (docs/technical/world-coordinates.md 3.1 and 7).

#include "world/camera/GroundTurn.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <cedar/math/Types.h>

#include <glm/common.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstddef>

namespace world {

/// Screen pixels a metre at zoom 1, in the game.
inline constexpr float kBasePixelsPerMeter = 8.0F;

/// Predefined zoom levels for snap-to-zoom behavior
inline constexpr std::array<float, 13> kZoomLevels = {
	0.25F, 0.5F, 0.75F, 1.0F, 1.5F, 2.0F, 3.0F, 4.0F, 6.0F, 8.0F, 10.0F, 15.0F, 20.0F
};
inline constexpr size_t kDefaultZoomIndex = 6;  // 3.0x (displays as 100%)

/// An upright box in metres from a place.
struct GroundBox {
	glm::dvec2 low{0.0};
	glm::dvec2 size{0.0};

	/// The size of the box centred on the place this one is measured from that holds all of it.
	[[nodiscard]] glm::dvec2 centredSize() const { return 2.0 * glm::max(-low, low + size); }
};

/// The ground on the screen: the places under its four corners, clockwise from the top left.
struct VisibleGround {
	std::array<WorldPoint, 4> corners;

	/// The smallest upright box that holds the corners, measured from `place`.
	[[nodiscard]] GroundBox boxFrom(WorldPoint place) const;
};

/// Camera for 2D world view with panning support.
class WorldCamera {
  public:
	WorldCamera() { setZoomIndex(kDefaultZoomIndex); }

	/// Jump to a place, with no smoothing.
	void setCenter(WorldPoint center) {
		m_center = center;
		m_targetCenter = center;
		fromTarget = glm::dvec2(0.0);
		groundTurn.setMiddle(m_center);
	}

	[[nodiscard]] WorldPoint center() const { return m_center; }

	[[nodiscard]] ChunkCoordinate currentChunk() const { return m_center.chunk(); }

	/// How the ground stands on the screen: every place's turn, the drawing's and a click's, is asked of it.
	[[nodiscard]] const GroundTurn& ground() const { return groundTurn; }

	/// The buildings of the ground shown, each of which stands as one (GroundTurn::setPieces).
	void setBuildings(const GroundPieces* buildings) { groundTurn.setPieces(buildings); }
	/// GroundTurn::setRedrawTurn, for the dev tools and tests.
	void setRedrawTurn(double degrees) { groundTurn.setRedrawTurn(degrees); }

	/// Set pan speed (world units per second)
	void setPanSpeed(float speed) { m_panSpeed = speed; }
	[[nodiscard]] float panSpeed() const { return m_panSpeed; }

	/// Set zoom level (1.0 = normal, >1 = zoomed in, <1 = zoomed out)
	void setZoom(float zoom) {
		m_zoom = std::max(0.1F, std::min(25.0F, zoom));
		groundTurn.setScale(static_cast<double>(kBasePixelsPerMeter * m_zoom));
	}
	[[nodiscard]] float zoom() const { return m_zoom; }

	/// Get current zoom index in kZoomLevels
	[[nodiscard]] size_t zoomIndex() const { return m_zoomIndex; }

	/// Zoom in one step (increase zoom level index)
	void zoomIn() {
		if (m_zoomIndex < kZoomLevels.size() - 1) {
			setZoomIndex(m_zoomIndex + 1);
		}
	}

	/// Zoom out one step (decrease zoom level index)
	void zoomOut() {
		if (m_zoomIndex > 0) {
			setZoomIndex(m_zoomIndex - 1);
		}
	}

	/// Set zoom to specific index
	void setZoomIndex(size_t index) {
		m_zoomIndex = std::min(index, kZoomLevels.size() - 1);
		setZoom(kZoomLevels[m_zoomIndex]);
	}

	/// Get zoom as percentage integer (100 = 3.0x, which is the "normal" view)
	[[nodiscard]] int zoomPercent() const { return static_cast<int>((m_zoom / 3.0F) * 100.0F); }

	/// Movement input (call each frame)
	/// Goes east along the circle of latitude and south along the meridian, so that a pan east comes back to where it began
	/// beside a pole as anywhere.
	/// @param dx Movement across the screen (-1 = left, +1 = right)
	/// @param dy Movement along the screen (-1 = up, +1 = down)
	/// @param dt Delta time in seconds
	void move(float dx, float dy, float dt);

	/// Ease the centre to where the pan has taken it, coming to rest there.
	void update(float dt);

	/// How fast a pan goes over the ground, in metres a second east and south.
	[[nodiscard]] glm::dvec2 speedFor(float dx, float dy) const;

	/// Stop short of a pole, where the rock is near the edge of a view this many pixels high.
	void keepOffPoles(int viewportHeight, float pixelsPerMeter);

	/// The world point under a screen position (0,0 is the top left).
	[[nodiscard]] WorldPoint screenToWorld(float screenX, float screenY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// Where a world point is on the screen.
	[[nodiscard]] cedar::Vec2 worldToScreen(WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// The same of a thing's many points, by the one footing asked for it (GroundTurn::footing).
	[[nodiscard]] cedar::Vec2 worldToScreen(const Footing& footing, WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// Convert a world-space distance to screen pixels
	[[nodiscard]] float worldDistanceToScreen(float worldDistance, float pixelsPerMeter) const {
		return worldDistance * pixelsPerMeter * m_zoom;
	}

	/// The ground the screen shows.
	[[nodiscard]] VisibleGround visibleGround(int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

  private:
	WorldPoint m_center;
	WorldPoint m_targetCenter;
	// From the target to the centre in metres: a place is whole millimetres, which would stop the easing short.
	glm::dvec2 fromTarget{0.0};
	float	   m_panSpeed = 500.0F;	// World units per second
	float	   m_zoom = 3.0F;
	size_t	   m_zoomIndex = kDefaultZoomIndex;
	GroundTurn groundTurn;
};

}  // namespace world
