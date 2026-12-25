#pragma once

// /api/control?action=camera, the control GameScene registers, which it applies in its next update.
// Only what the request names applies: a centre, zoom (factor), turn (degrees the ground stands turned
// on the screen, clockwise), redrawturn (degrees a wall may turn before it is laid again), chunkturn (degrees
// every other chunk, as on a chessboard, and what stands on it is turned past its neighbours), latitude (degrees:
// each place is turned as it is there on Earth, by how far east of the centre it is; 0 for none), and panx, pany (-1..1, a direction held like the movement keys until set back to 0). The centre is x and y together, metres east and south of
// an anchor (DevCoordinate.h), the landing unless anchor= names another; anchor= alone centres on it.

#include "scenes/game/dev/DevCoordinate.h"

#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPoint.h>

#include <functional>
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
		std::optional<double>			 chunkTurnDegrees;
		std::optional<double>			 latitudeDegrees;
		bool							 hasPan = false;
		float							 panX = 0.0F;
		float							 panY = 0.0F;
	};

	/// What chunkturn= gives the camera (world::GroundTurn::setOwnTurns); empty at 0.
	std::function<double(world::WorldPoint)> checkeredTurns(double degrees);
	/// What latitude= gives `camera`, which must outlive it; empty at 0.
	std::function<double(world::WorldPoint)> turnsAtLatitude(double degrees, const world::WorldCamera& camera);

	/// The camera control's parameters; nullopt, with the 400's message in error, when one isn't a finite
	/// number, x or y comes alone, the anchor names no place, or none is given.
	std::optional<CameraCommand>
	parseCameraCommand(const std::map<std::string, std::string>& params, const EntityPlace& entityPlace, std::string& error);

} // namespace world_sim
