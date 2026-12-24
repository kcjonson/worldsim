#pragma once

// WorldCamera - 2D camera for panning around the world.
// Its centre is a world point; every move adds a small offset to it (docs/technical/world-coordinates.md 3.1 and 7).
// The view can stand turned against the ground's axes: a pan follows the screen, and what is drawn for one direction of
// the screen (a wall's faces, the front to back order) is drawn for drawnTurn(), which follows turn() in steps.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/WorldPoint.h"

#include <cedar/math/Types.h>

#include <glm/common.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace world {

/// Predefined zoom levels for snap-to-zoom behavior
inline constexpr std::array<float, 13> kZoomLevels = {
	0.25F, 0.5F, 0.75F, 1.0F, 1.5F, 2.0F, 3.0F, 4.0F, 6.0F, 8.0F, 10.0F, 15.0F, 20.0F
};
inline constexpr size_t kDefaultZoomIndex = 6;  // 3.0x (displays as 100%)

/// How far the view may turn, in degrees, before what is drawn for one direction of the screen is drawn again.
inline constexpr double kRedrawTurnDegrees = 0.5;

/// A turn of the ground on the screen, clockwise: from ground metres (x east, y south) to view metres (x right, y down
/// the screen) and back.
struct ViewTurn {
	double cosine = 1.0;
	double sine = 0.0;

	ViewTurn() = default;
	bool operator==(const ViewTurn&) const = default;
	explicit ViewTurn(double radians) : cosine(std::cos(radians)), sine(std::sin(radians)) {}

	template <typename Number>
	[[nodiscard]] glm::vec<2, Number> toView(glm::vec<2, Number> ground) const {
		const auto across = static_cast<Number>(cosine);
		const auto along = static_cast<Number>(sine);
		return {ground.x * across - ground.y * along, ground.y * across + ground.x * along};
	}

	template <typename Number>
	[[nodiscard]] glm::vec<2, Number> toGround(glm::vec<2, Number> view) const {
		const auto across = static_cast<Number>(cosine);
		const auto along = static_cast<Number>(sine);
		return {view.x * across + view.y * along, view.y * across - view.x * along};
	}
};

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
	WorldCamera() : m_zoomIndex(kDefaultZoomIndex), m_zoom(kZoomLevels[kDefaultZoomIndex]) {}

	/// Jump to a place, with no smoothing.
	void setCenter(WorldPoint center) {
		m_center = center;
		m_targetCenter = center;
	}

	[[nodiscard]] WorldPoint center() const { return m_center; }

	[[nodiscard]] ChunkCoordinate currentChunk() const { return m_center.chunk(); }

	/// How far the ground stands turned on the screen, in radians, clockwise about the centre; within half a turn.
	[[nodiscard]] double turn() const { return turnRadians; }

	/// The turn the view's walls, items, and drawing order are made for: turn() as it was when it last left this one by
	/// more than the redraw turn, to a hundredth of a degree (assets::kTurnQuantaPerTurn, an item's own step).
	[[nodiscard]] double drawnTurn() const { return drawnTurnRadians; }

	/// Turn the view at once, whatever `radians` is.
	void setTurn(double radians);

	/// How far turn() may leave drawnTurn(), in degrees. Applies from the next setTurn.
	void				 setRedrawTurn(double degrees) { redrawTurnDegrees = degrees; }
	[[nodiscard]] double redrawTurn() const { return redrawTurnDegrees; }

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
	/// @param dx Movement across the screen (-1 = left, +1 = right)
	/// @param dy Movement along the screen (-1 = up, +1 = down)
	/// @param dt Delta time in seconds
	void move(float dx, float dy, float dt);

	/// Ease the centre to where the pan has taken it, coming to rest there.
	void update(float dt);

	/// The world point under a screen position (0,0 is the top left).
	[[nodiscard]] WorldPoint screenToWorld(float screenX, float screenY, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// Where a world point is on the screen.
	[[nodiscard]] cedar::Vec2 worldToScreen(WorldPoint point, int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

	/// Convert a world-space distance to screen pixels
	[[nodiscard]] float worldDistanceToScreen(float worldDistance, float pixelsPerMeter) const {
		return worldDistance * pixelsPerMeter * m_zoom;
	}

	/// The ground the screen shows.
	[[nodiscard]] VisibleGround visibleGround(int viewportWidth, int viewportHeight, float pixelsPerMeter) const;

  private:
	WorldPoint m_center;
	WorldPoint m_targetCenter;
	float	   m_panSpeed = 500.0F;	// World units per second
	float	   m_zoom = 3.0F;
	size_t	   m_zoomIndex = kDefaultZoomIndex;
	double	   turnRadians = 0.0;
	double	   drawnTurnRadians = 0.0;
	double	   redrawTurnDegrees = kRedrawTurnDegrees;
	ViewTurn   view; // turnRadians, as its cosine and sine
};

}  // namespace world
