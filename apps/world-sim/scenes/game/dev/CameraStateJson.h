#pragma once

// The JSON of `/api/state?what=camera`: where the world camera looks, enough to turn a world point into
// the logical window pixel `/api/input` takes and back. Numbers print to three decimals.

#include <world/coordinates/WorldPoint.h>

#include <string>

namespace world {
	class WorldCamera;
}

namespace world_sim {

	/// `pixelsPerMeter` is the scale at zoom 1; the width and height are the window's logical size.
	std::string cameraStateJson(const world::WorldCamera& camera, float pixelsPerMeter, int logicalWidth, int logicalHeight);

	/// The answer of `/api/dev/pixel`: a place and the logical window pixel it is drawn at, true however far the camera is
	/// from the landing. None for a place too far from the camera to have one.
	std::string cameraPixelJson(const world::WorldCamera& camera, world::WorldPoint place, float pixelsPerMeter, int logicalWidth, int logicalHeight);

} // namespace world_sim
