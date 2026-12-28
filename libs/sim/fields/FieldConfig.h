#pragma once

// What a field may be, from assets/config/fields/fields.xml.

#include <construction/OutlineRules.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fields {

	/// What a colonist takes on at once: so much along the rows of a band so wide.
	struct StripSize {
		std::int64_t widthMm = 1000;
		std::int64_t lengthMm = 10'000;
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
