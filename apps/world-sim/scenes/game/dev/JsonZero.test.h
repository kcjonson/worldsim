#pragma once

#include <ecs/PlaceRounding.test.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <string>
#include <string_view>

namespace world_sim::testing {

	/// A place is kept to a millimetre, so what stands on an axis prints as 0.000 or as -0.000.
	inline std::string withoutSignOfZero(std::string json) {
		for (std::size_t at = json.find("-0.000"); at != std::string::npos; at = json.find("-0.000", at)) {
			json.erase(at, 1);
		}
		return json;
	}

	/// Whether the JSON holds `piece`, each number with decimals in it within a place's rounding of the one there.
	inline bool containsNear(std::string_view json, std::string_view piece) {
		const auto beginsNear = [piece](std::string_view text) {
			std::string_view expected = piece;
			while (!expected.empty()) {
				double		wanted = 0.0;
				double		found = 0.0;
				const auto	wantedEnd = std::from_chars(expected.data(), expected.data() + expected.size(), wanted);
				const auto	foundEnd = std::from_chars(text.data(), text.data() + text.size(), found);
				if (wantedEnd.ec == std::errc{} && foundEnd.ec == std::errc{}) {
					const bool whole = std::string_view(expected.data(), wantedEnd.ptr).find('.') == std::string_view::npos;
					if (std::abs(wanted - found) > (whole ? 0.0 : static_cast<double>(ecs::test::kPlaceRoundingMeters) + 1e-9)) {
						return false;
					}
					expected.remove_prefix(static_cast<std::size_t>(wantedEnd.ptr - expected.data()));
					text.remove_prefix(static_cast<std::size_t>(foundEnd.ptr - text.data()));
				} else if (!text.empty() && text.front() == expected.front()) {
					expected.remove_prefix(1);
					text.remove_prefix(1);
				} else {
					return false;
				}
			}
			return true;
		};
		for (std::size_t at = 0; at < json.size(); ++at) {
			if (beginsNear(json.substr(at))) {
				return true;
			}
		}
		return false;
	}

} // namespace world_sim::testing
