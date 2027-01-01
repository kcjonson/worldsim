#pragma once

// What a field may be, from assets/config/fields/fields.xml.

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

	struct FieldConfig {
		construction::OutlineLimits outline;
		/// Between the lines that show which way the rows run.
		double	  rowLineSpacingMeters = 1.0;
		StripSize strips;
	};

	struct FieldConfigLoad {
		FieldConfig				 config;
		std::vector<std::string> errors;
	};

	/// Every number must be in the file, and nothing else.
	[[nodiscard]] FieldConfigLoad loadFieldConfig(const std::filesystem::path& file);

} // namespace fields
