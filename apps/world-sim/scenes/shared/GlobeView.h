#pragma once

// GlobeView - reusable 3D planet view for scenes (WorldCreator, LandingSite).
// Owns the planet-view mesh/colorizer/renderer/camera, renders the globe into
// a logical-coordinate rect, and handles orbit/zoom/pick input within it.
//
// Render-order contract: call render() BEFORE any 2D Primitives for the frame
// region; the globe blits immediately while Primitives batches flush later,
// so 2D UI always composites on top.

#include <planet-view/OrbitCamera.h>
#include <planet-view/PlanetColorizer.h>
#include <planet-view/PlanetMesh.h>
#include <planet-view/PlanetPicker.h>
#include <planet-view/PlanetRenderer.h>
#include <worldgen/data/GeneratedWorld.h>

#include <cedar/CoordinateSystem/CoordinateSystem.h>
#include <cedar/graphics/Rect.h>
#include <cedar/math/Types.h>
#include <threading/TaskPool.h>
#include <sitka/Input.h>

#include <memory>
#include <optional>
#include <vector>

namespace world_sim {

class GlobeView {
  public:
	// (Re)build the globe from a world snapshot. Safe to call repeatedly;
	// rebuilds mesh/colorizer when the grid changes, otherwise just recolors.
	void setWorld(std::shared_ptr<const worldgen::GeneratedWorld> world);

	// Recolor from the current world (e.g. after a progressive snapshot).
	void refreshColors();

	void setColorMode(planetview::ColorMode mode);
	planetview::ColorMode colorMode() const { return mode; }
	void cycleColorMode();

	bool isReady() const;

	// True once at least one full colorizer bake has reached the GPU; before
	// this the globe renders with empty textures and should stay hidden.
	bool hasContent() const { return colorizer.hasContent(); }

	// Orbit so the whole disc is `fill` of the shorter side of `rect`, until the wheel first zooms: from then on
	// the distance is the player's. Called each frame, it follows a resized window.
	void fitDisc(const cedar::Rect& rect, float fill);

	// True from a left press inside the rect until its release: the scene holds the pointer for the globe.
	bool isPressed() const { return pressed; }

	// Where the current or last left press went down, in the space of handleInput's events. A click picks
	// here: what was under the pointer when it went down, on a globe that has not turned since.
	cedar::Vec2 lastPressPoint() const { return pressPoint; }

	// True when the current or last left press travelled past sitka::kDragThreshold and turned the globe. The ui
	// still calls a press a click when its release is back within the threshold, so a click after one picks
	// nothing.
	bool pressTurnedGlobe() const { return turned; }

	void update(float dt) { camera.update(dt); }

	// True while the camera turns or zooms, or its reveal spin can still start (OrbitCamera::isMoving), so
	// a position projected now may not hold.
	bool isCameraMoving() const { return camera.isMoving(); }

	// Keyboard pan: spin yaw / tilt pitch by radians (pitch obeys the camera's
	// zoom gate). For scenes that drive the camera from held keys.
	void panCamera(float dYaw, float dPitch) { camera.nudge(dYaw, dPitch); }

	// Render the globe into `rect` (the window's logical px, top-left origin;
	// may extend past the viewport — the framebuffer clips) on the window
	// `window`. `alpha` fades the disc; around it the blit is transparent, so
	// the scene backdrop shows.
	void render(const cedar::Rect& rect, const cedar::Viewport& window, float alpha = 1.0F);

	// Orbit drag / wheel zoom within rect, from a ui pointer event at its screen
	// position. A left press holds the globe still; it turns only once the pointer
	// has travelled past sitka::kDragThreshold, the travel at which the ui stops
	// calling the press a click, and from that point, so it starts without a jump.
	// Right-click cycles color mode when cycleOnRightClick. Returns true when the
	// event was consumed.
	bool handleInput(sitka::PointerEvent& event, const cedar::Rect& rect, bool cycleOnRightClick);

	// Ray-pick the lat/lon under a position inside rect, both in one space.
	std::optional<worldgen::LatLon> pick(cedar::Vec2 pos, const cedar::Rect& rect) const;

	// Project a lat/lon to a position inside rect, in rect's space (false if behind globe).
	bool projectLatLon(worldgen::LatLon site, const cedar::Rect& rect,
	                   float& outX, float& outY) const;

	// The outline of the ground within `meters` of a pole as it shows, in rect's space and convex; empty when none
	// of it faces the camera.
	std::vector<cedar::Vec2> groundRoundPole(bool north, double meters, const cedar::Rect& rect) const;

	const std::shared_ptr<const worldgen::GeneratedWorld>& world() const { return currentWorld; }

  private:
	// pool must outlive colorizer: it bakes on the pool asynchronously and waits
	// on those bakes in its destructor. Declaration order = construction order;
	// reverse is destruction order, so pool is destroyed last.
	foundation::TaskPool        pool;
	planetview::PlanetMesh      mesh;
	planetview::PlanetColorizer colorizer;
	planetview::PlanetRenderer  renderer;
	planetview::OrbitCamera     camera;

	std::shared_ptr<const worldgen::GeneratedWorld> currentWorld;
	const worldgen::SphereGrid* builtGrid{nullptr};
	planetview::ColorMode       mode{planetview::ColorMode::Terrain};
	cedar::Vec2            pressPoint{};
	bool                        pressed{false};
	bool                        zoomed{false}; // the wheel has set the distance
	bool                        turned{false}; // the press passed the threshold: the camera drags

	void chooseMinDistance(uint32_t n);

	static bool contains(const cedar::Rect& r, cedar::Vec2 p) {
		return p.x >= r.x && p.x <= r.x + r.width && p.y >= r.y && p.y <= r.y + r.height;
	}
};

} // namespace world_sim
