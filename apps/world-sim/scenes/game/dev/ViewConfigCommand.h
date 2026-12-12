#pragma once

// /api/dev/view-config (walls-with-height 3.6): reads view.xml and construction/rendering.xml again and runs each, whole
// or not at all, view.xml first.

#include <filesystem>
#include <string>

namespace world_sim {

	struct ViewConfigAnswer {
		/// Each problem of each file refused, which file kept its running config, and what the other file changed;
		/// empty when both were taken.
		std::string refusal;
		/// The answer's fields when both were taken: each file's changed keys and its revision.
		std::string fields;
	};

	/// Reloads `configRoot / rendering/view.xml` and `configRoot / construction/rendering.xml`.
	[[nodiscard]] ViewConfigAnswer reloadViewConfigs(const std::filesystem::path& configRoot);

} // namespace world_sim
