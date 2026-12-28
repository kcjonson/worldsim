#pragma once

// What a field may be, from assets/config/fields/fields.xml.

#include <construction/OutlineRules.h>

#include <filesystem>
#include <string>
#include <vector>

namespace fields {

	struct FieldConfig {
		construction::OutlineLimits outline;
		/// Between the lines that show which way the rows run.
		double rowLineSpacingMeters = 1.0;
	};

	struct FieldConfigLoad {
		FieldConfig				 config;
		std::vector<std::string> errors;
	};

	/// Every number must be in the file, and nothing else.
	[[nodiscard]] FieldConfigLoad loadFieldConfig(const std::filesystem::path& file);

} // namespace fields
