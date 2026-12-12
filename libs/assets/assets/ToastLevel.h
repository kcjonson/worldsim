#pragma once

// How loudly the player is told of something in mood's data: no toast, a warning, or a critical one. Mood's toast table
// names the level of each event (/docs/design/game-systems/colonists/mood.md, Toasts and alerts).

#include <array>
#include <cstdint>
#include <string_view>

namespace assets {

	enum class ToastLevel : uint8_t { None, Warn, Crit };

	/// Each level as data writes it, in the enum's order.
	inline constexpr std::array<std::string_view, 3> kToastLevelNames = {"none", "warn", "crit"};

} // namespace assets
