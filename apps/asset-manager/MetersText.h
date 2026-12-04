#pragma once

// How the detail pane writes lengths in metres: to the millimetre, trailing zeros dropped, the unit left to the list's
// heading so a wrap never parts a value from it.

#include <cmath>
#include <format>
#include <string>

namespace asset_manager {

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
