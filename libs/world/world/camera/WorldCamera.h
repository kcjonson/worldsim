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
};

/// The ground on the screen: the places under its four corners, clockwise from the top left.
struct VisibleGround {
	std::array<WorldPoint, 4> corners;

	/// The smallest upright box that holds the corners, measured from `place`.
	[[nodiscard]] GroundBox boxFrom(WorldPoint place) const;
};

/// How much of the view's top and bottom the interface covers, in the viewport's pixels.
struct CoveredEdges {
	float top = 0.0F;
	float bottom = 0.0F;
};

/// The camera over the ground: a place on the planet, a zoom, and a pan.
class WorldCamera {
  public:
	WorldCamera() { setZoomIndex(kDefaultZoomIndex); }

	/// Jump to a place, with no smoothing.
	void setCenter(WorldPoint center);

	[[nodiscard]] WorldPoint center() const { return m_center; }

	[[nodiscard]] ChunkCoordinate currentChunk() const { return m_center.chunk(); }

	/// How the ground stands on the screen: every place's turn, the drawing's and a click's, is asked of it.
	[[nodiscard]] const GroundTurn& ground() const { return groundTurn; }

	/// The buildings of the ground shown, each of which stands as one (GroundTurn::setPieces).
	void setBuildings(const GroundPieces* buildings) { groundTurn.setPieces(buildings); }
	/// GroundTurn::setRedrawTurn, for the dev tools and tests.
	void setRedrawTurn(double degrees) { groundTurn.setRedrawTurn(degrees); }

	/// Set pan speed, in metres a second at zoom 1.
	void setPanSpeed(float speed) { m_panSpeed = speed; }
	[[nodiscard]] float panSpeed() const { return m_panSpeed; }

	/// Set zoom level (1.0 = normal, >1 = zoomed in, <1 = zoomed out)
	void setZoom(float zoom) {
		m_zoom = std::max(0.1F, std::min(25.0F, zoom));
		groundTurn.setScale(static_cast<double>(kBasePixelsPerMeter * m_zoom));
	}
	[[nodiscard]] float zoom() const { return m_zoom; }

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

	[[nodiscard]] size_t zoomIndex() const { return m_zoomIndex; }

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

	/// How fast a pan goes over the ground from where it has got to, in metres a second east and south. Close by a pole the
	/// view turns as it goes round, and east and west are held to where that is 45 degrees a second.
	[[nodiscard]] glm::dvec2 speedFor(float dx, float dy) const;

	/// Stop short of a pole, where the rock is near the edge of a view this many pixels high and clear of what covers it.
	/// Called between move and update: easing toward a place past the stop would swing the view round the pole.
	void keepOffPoles(int viewportHeight, float pixelsPerMeter, CoveredEdges covered);

	/// The world point under a screen position (0,0 is the top left).
	[[nodiscard]] WorldPoint screenToWorld(float screenX, float screenY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// setZoomIndex, with the ground under this screen position staying there, and no smoothing. Does nothing where
	/// keepOffPoles would move that ground.
	/// @return whether it zoomed
	bool zoomAbout(cedar::Vec2 screen, size_t index, int viewportWidth, int viewportHeight, float pixelsPerMeter, CoveredEdges covered);

	/// Where a world point is on the screen.
	[[nodiscard]] cedar::Vec2 worldToScreen(WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// The same of a thing's many points, by the one footing asked for it (GroundTurn::footing).
	[[nodiscard]] cedar::Vec2 worldToScreen(const Footing& footing, WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// Convert a distance on the ground, in metres, to screen pixels
	[[nodiscard]] float worldDistanceToScreen(float worldDistance, float pixelsPerMeter) const {
		return worldDistance * pixelsPerMeter * m_zoom;
	}

	/// The ground the screen shows.
	[[nodiscard]] VisibleGround visibleGround(int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

  private:
	// In radians.
	struct Angles {
		double latitude = 0.0;
		double longitude = 0.0;
	};
	[[nodiscard]] static Angles anglesOf(WorldPoint point);
	[[nodiscard]] static WorldPoint pointAt(const Angles& angles);

	WorldPoint m_center;
	// Where the pan has got to, and from there to the centre. Angles, as beside a pole a place's whole millimetres lose the
	// longitude, and as easing along them goes round the pole and never faster than the pan does.
	Angles	   target;
	Angles	   fromTarget;
	float	   m_panSpeed = 500.0F;	// Metres a second
	float	   m_zoom = 3.0F;
	size_t	   m_zoomIndex = kDefaultZoomIndex;
	GroundTurn groundTurn;
};

}  // namespace world
