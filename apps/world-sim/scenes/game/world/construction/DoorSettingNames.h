#pragma once

// A door's setting in words, as the door verb and view, and a recorded game's orders, write it.

#include <construction/ConstructionWorld.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <utility>

namespace world_sim {

	inline constexpr std::array<std::pair<construction::DoorSetting, std::string_view>, 3> kDoorSettingNames{{
		{construction::DoorSetting::Ordinary, "ordinary"},
		{construction::DoorSetting::AlwaysOpen, "always-open"},
		{construction::DoorSetting::LockedClosed, "locked-closed"},
	}};

	[[nodiscard]] inline std::string_view doorSettingName(construction::DoorSetting setting) {
		return std::ranges::find(kDoorSettingNames, setting, [](const auto& named) { return named.first; })->second;
	}

	[[nodiscard]] inline std::optional<construction::DoorSetting> doorSettingNamed(std::string_view name) {
		const auto named = std::ranges::find(kDoorSettingNames, name, [](const auto& known) { return known.second; });
		return named != kDoorSettingNames.end() ? std::optional(named->first) : std::nullopt;
	}

} // namespace world_sim
