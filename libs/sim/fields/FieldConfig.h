#pragma once

// What a field may be and how its crops grow, from assets/config/fields/fields.xml.

#include <construction/OutlineRules.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fields {

	/// Something in the way closes the whole width of its strip, by half metres along the row from the strip's start.
	inline constexpr std::int64_t kHalfMetreMm = 500;

	/// What a colonist takes on at once: so much along the rows of a band so wide.
	struct StripSize {
		std::int64_t widthMm = 1000;
		std::int64_t lengthMm = 10'000; // no more half metres than an integer has bits, which say which are closed
	};

	/// What holds for every crop, whatever its own figures are.
	struct GrowthRules {
		double speed = 1.0;				// times the warmth a crop gathers, and nothing else
		double ripeHoldFloorDays = 2.0; // the least time a ripe crop keeps its whole yield, however short the year
	};

	struct FieldConfig {
		construction::OutlineLimits outline;
		StripSize					strips;
		GrowthRules					growth;
	};

	struct FieldConfigLoad {
		FieldConfig				 config;
		std::vector<std::string> errors;
	};

	/// Every number must be in the file, and nothing else.
	[[nodiscard]] FieldConfigLoad loadFieldConfig(const std::filesystem::path& file);

} // namespace fields
