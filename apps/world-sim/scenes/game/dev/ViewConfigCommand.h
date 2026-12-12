#pragma once

// /api/dev/view-config (walls-with-height 3.6, 17.2): reads view.xml, construction/rendering.xml, and the pattern
// blocks of construction/materials.xml again and runs each, whole or not at all, in that order.

#include <filesystem>
#include <string>

namespace world_sim {

	struct ViewConfigAnswer {
		/// Each problem of each file refused, which file kept its running config, and what the other files changed;
		/// empty when all three were taken.
		std::string refusal;
		/// The answer's fields when all three were taken: each file's changed keys and its revision.
		std::string fields;
	};

	/// Reloads `configRoot / rendering/view.xml`, `configRoot / construction/rendering.xml`, and the pattern blocks of
	/// `configRoot / construction/materials.xml`.
	[[nodiscard]] ViewConfigAnswer reloadViewConfigs(const std::filesystem::path& configRoot);

} // namespace world_sim
