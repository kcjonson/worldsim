#include "scenes/game/dev/CameraStateJson.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevJson.h"

#include <world/camera/WorldCamera.h>

#include <glm/vec2.hpp>

namespace world_sim {

	std::string cameraStateJson(const world::WorldCamera& camera, float pixelsPerMeter, int logicalWidth, int logicalHeight) {
		// Metres from the landing beside the point, as the scenario scripts read them (world-coordinates.md 13).
		const glm::vec2		   center(devMetersFromLanding(camera.center()));
		const world::GroundBox visible = camera.visibleGround(logicalWidth, logicalHeight, pixelsPerMeter).boxFrom(devLandingPoint());
		const glm::vec2		   low(visible.low);
		const glm::vec2		   high = low + glm::vec2(visible.size);
		return "{\"center\":{\"x\":" + jsonNumber(center.x) + ",\"y\":" + jsonNumber(center.y) +
			   ",\"point\":" + devPointJson(camera.center()) + "},\"zoom\":" + jsonNumber(camera.zoom()) + ",\"pixelsPerMeter\":" + jsonNumber(pixelsPerMeter * camera.zoom()) +
			   ",\"window\":{\"width\":" + std::to_string(logicalWidth) + ",\"height\":" + std::to_string(logicalHeight) +
			   "},\"visible\":{\"minX\":" + jsonNumber(low.x) + ",\"minY\":" + jsonNumber(low.y) +
			   ",\"maxX\":" + jsonNumber(high.x) + ",\"maxY\":" + jsonNumber(high.y) + "}}";
	}

} // namespace world_sim
