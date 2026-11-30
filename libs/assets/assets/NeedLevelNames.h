#pragma once

// The names a need's levels go by: the attributes of a <need>, which a thought source's `threshold` names.
// See /docs/technical/interruptable-crafts.md (Needs in three levels).

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

namespace assets {

	/// Highest first. A need is at its top level at or above the first, and one level lower below each.
	inline constexpr std::array<std::string_view, 3> kNeedThresholdNames = {"seek", "urgent", "critical"};

	/// The index of a threshold name in kNeedThresholdNames; size() when it names none.
	[[nodiscard]] constexpr std::size_t needThresholdIndex(std::string_view name) {
		return static_cast<std::size_t>(std::ranges::find(kNeedThresholdNames, name) - kNeedThresholdNames.begin());
	}

} // namespace assets
