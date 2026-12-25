#pragma once

#include <string>

namespace world_sim::testing {

	/// A place is kept to a millimetre, so what stands on an axis prints as 0.000 or as -0.000.
	inline std::string withoutSignOfZero(std::string json) {
		for (std::size_t at = json.find("-0.000"); at != std::string::npos; at = json.find("-0.000", at)) {
			json.erase(at, 1);
		}
		return json;
	}

} // namespace world_sim::testing
