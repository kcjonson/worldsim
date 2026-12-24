#pragma once

// /api/control?action=camera, the control GameScene registers, which it applies in its next update.
// Only what the request names applies: a centre, zoom (factor), turn (degrees the ground stands turned
// on the screen, clockwise), redrawturn (degrees the view may turn before walls and drawing order are made
// again), and panx, pany (-1..1, a direction held like the movement keys until set back to 0). The centre is x and y together, metres east and south of
// an anchor (DevCoordinate.h), the landing unless anchor= names another; anchor= alone centres on it.

#include "scenes/game/dev/DevCoordinate.h"

#include <world/coordinates/WorldPoint.h>

#include <map>
#include <optional>
#include <string>

namespace world_sim {

	struct CameraCommand {
		std::optional<world::WorldPoint> center;
		bool							 hasZoom = false;
		float							 zoom = 0.0F;
		std::optional<double>			 turnDegrees;
		std::optional<double>			 redrawTurnDegrees;
		bool							 hasPan = false;
		float							 panX = 0.0F;
		float							 panY = 0.0F;
	};

	/// The camera control's parameters; nullopt, with the 400's message in error, when one isn't a finite
	/// number, x or y comes alone, the anchor names no place, or none is given.
	std::optional<CameraCommand>
	parseCameraCommand(const std::map<std::string, std::string>& params, const EntityPlace& entityPlace, std::string& error);

} // namespace world_sim
