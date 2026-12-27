#include "scenes/game/dev/DoorCommand.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevJson.h"

#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>
#include <ecs/systems/DoorSystem.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <sstream>
#include <string_view>
#include <utility>

namespace world_sim {

	namespace {
		using construction::DoorSetting;

		constexpr std::array<std::pair<DoorSetting, std::string_view>, 3> kSettingNames{{
			{DoorSetting::Ordinary, "ordinary"},
			{DoorSetting::AlwaysOpen, "always-open"},
			{DoorSetting::LockedClosed, "locked-closed"},
		}};
	} // namespace

	std::string setDoorNamed(construction::ConstructionWorld& world, const std::string& id, const std::string& setting) {
		const auto named = std::ranges::find(kSettingNames, setting, &std::pair<DoorSetting, std::string_view>::second);
		if (named == kSettingNames.end()) {
			return "door: set= is ordinary, always-open, or locked-closed, not '" + setting + "'";
		}
		const construction::OpeningId door = std::strtoull(id.c_str(), nullptr, 10);
		if (world.getOpening(door) == nullptr) {
			return "door: no door #" + id;
		}
		if (!world.setDoorSetting(door, named->first)) {
			return "door: opening #" + id + " is a " + world.getOpening(door)->type + ", not a door";
		}
		return {};
	}

	std::string doorsJson(const construction::ConstructionWorld& world, const ecs::DoorSystem& doors) {
		std::ostringstream out;
		out << "{\"settingVersion\":" << world.doorSettingVersion() << ",\"doors\":[";
		const char* separator = "";
		for (const construction::Opening& door : world.openings()) {
			if (!construction::isDoor(door)) {
				continue;
			}
			const glm::dvec2 middle = devMetersFromLanding(construction::openingMiddle(world, door));
			const auto		 named = std::ranges::find(kSettingNames, door.setting, &std::pair<DoorSetting, std::string_view>::first);
			const auto		 state = doors.stateOf(door.id);
			out << separator << "{\"id\":" << door.id << ",\"wall\":" << door.segment << ",\"entity\":" << door.entity << ",\"x\":" << jsonNumber(middle.x)
				<< ",\"y\":" << jsonNumber(middle.y) << ",\"built\":" << (door.state == construction::FoundationState::Built ? "true" : "false")
				<< ",\"setting\":\"" << named->second << "\",\"state\":";
			if (state.has_value()) {
				out << (state->isOpen ? "\"open\"}" : "\"closed\"}");
			} else {
				out << "null}";
			}
			separator = ",";
		}
		out << "]}";
		return out.str();
	}

} // namespace world_sim
