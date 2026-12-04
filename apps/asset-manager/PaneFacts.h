#pragma once

// What the detail pane's key and value rows share: the key column, and how a length in metres is written (to the
// millimetre, trailing zeros dropped, the unit left to the list's heading so a wrap never parts a value from it).

#include <cmath>
#include <format>
#include <string>

namespace asset_manager {

	/// The key column's width, and the gap to the value beside it.
	inline constexpr float kPaneKeyWidth = 120.0F;
	inline constexpr float kPaneKeyGap = 12.0F;

	inline std::string meters(float value) {
		return std::format("{:g}", std::round(static_cast<double>(value) * 1000.0) / 1000.0);
	}

	/// A point as one token, "(x,y)", so a wrapped line never parts its coordinates.
	inline std::string pointText(float x, float y) {
		return "(" + meters(x) + "," + meters(y) + ")";
	}

	/// A width and a depth or height, "w x h".
	inline std::string sizeText(float width, float height) {
		return meters(width) + " x " + meters(height);
	}

} // namespace asset_manager
