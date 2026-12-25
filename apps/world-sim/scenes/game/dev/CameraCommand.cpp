#include "scenes/game/dev/CameraCommand.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <utility>

namespace world_sim {

	std::function<double(world::WorldPoint)> checkeredTurns(double degrees) {
		if (degrees == 0.0) {
			return {};
		}
		return [radians = degrees * std::numbers::pi / 180.0](world::WorldPoint place) {
			const world::ChunkCoordinate chunk = place.chunk();
			return (chunk.band() + chunk.number()) % 2 == 0 ? 0.0 : radians;
		};
	}

	std::function<double(world::WorldPoint)> turnsAtLatitude(double degrees, const world::WorldCamera& camera) {
		if (degrees == 0.0) {
			return {};
		}
		constexpr double kEarthRadiusMeters = 6'371'000.0;
		// The parallels curve toward the pole, up the screen in the north: what stands east leans anticlockwise.
		return [&camera, perMeter = -std::tan(degrees * std::numbers::pi / 180.0) / kEarthRadiusMeters](world::WorldPoint place) {
			return world::offsetExact(camera.center(), place).x * perMeter;
		};
	}

	std::optional<CameraCommand>
	parseCameraCommand(const std::map<std::string, std::string>& params, const EntityPlace& entityPlace, std::string& error) {
		const auto has = [&params](const char* name) {
			return params.contains(name);
		};
		const auto parseNumber = [&params](const char* name, double& out) -> bool {
			const auto it = params.find(name);
			if (it == params.end()) {
				return false;
			}
			const std::string& value = it->second;
			char*			   end = nullptr;
			const double	   parsed = std::strtod(value.c_str(), &end);
			if (end == value.c_str() || *end != '\0' || !std::isfinite(parsed)) {
				return false;
			}
			out = parsed;
			return true;
		};
		const auto parseFloat = [&parseNumber](const char* name, float& out) -> bool {
			double value = 0.0;
			if (!parseNumber(name, value) || !std::isfinite(static_cast<float>(value))) {
				return false;
			}
			out = static_cast<float>(value);
			return true;
		};

		CameraCommand cmd;
		bool		  malformed = false;
		if (has("x") || has("y") || has("anchor")) {
			DevCoordinate position;
			if (has("anchor")) {
				const DevCoordinateParse anchor = parseDevCoordinate(params.at("anchor"));
				if (!anchor.coordinate || anchor.coordinate->offsetMeters != glm::dvec2(0.0)) {
					error = "Camera anchor: " + (anchor.coordinate ? "'" + params.at("anchor") + "' is a coordinate; give the offset as x and y" : anchor.error);
					return std::nullopt;
				}
				position.anchor = anchor.coordinate->anchor;
			}
			if (has("x") || has("y")) {
				malformed |= !parseNumber("x", position.offsetMeters.x) || !parseNumber("y", position.offsetMeters.y);
			}
			if (!malformed) {
				DevPoint center = resolveDevCoordinate(position, entityPlace);
				if (!center.point) {
					error = "Camera centre: " + center.error;
					return std::nullopt;
				}
				cmd.center = center.point;
			}
		}
		if (has("zoom")) {
			cmd.hasZoom = parseFloat("zoom", cmd.zoom);
			malformed |= !cmd.hasZoom;
		}
		for (const auto& [name, degrees] : {std::pair{"turn", &cmd.turnDegrees}, std::pair{"redrawturn", &cmd.redrawTurnDegrees}, std::pair{"chunkturn", &cmd.chunkTurnDegrees},
									  std::pair{"latitude", &cmd.latitudeDegrees}}) {
			if (has(name)) {
				malformed |= !parseNumber(name, degrees->emplace());
			}
		}
		if (has("panx") || has("pany")) {
			cmd.hasPan = true;
			if (has("panx") && !parseFloat("panx", cmd.panX)) {
				malformed = true;
			}
			if (has("pany") && !parseFloat("pany", cmd.panY)) {
				malformed = true;
			}
			cmd.panX = std::clamp(cmd.panX, -1.0F, 1.0F);
			cmd.panY = std::clamp(cmd.panY, -1.0F, 1.0F);
		}
		if (malformed) {
			error = "Camera parameters must be finite numbers (x+y together, zoom, turn, redrawturn, chunkturn, latitude, panx, pany)";
			return std::nullopt;
		}
		if (!cmd.center && !cmd.hasZoom && !cmd.turnDegrees && !cmd.redrawTurnDegrees && !cmd.chunkTurnDegrees && !cmd.latitudeDegrees && !cmd.hasPan) {
			error = "Camera action requires x+y, anchor, zoom, turn, redrawturn, chunkturn, latitude, panx, or pany parameters";
			return std::nullopt;
		}
		return cmd;
	}

} // namespace world_sim
