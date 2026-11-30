#pragma once

#include <cstdint>

namespace assets {

	/// Which checks a load runs, stated by every load. Each def is checked for what reading it needs either way; the asset
	/// tools and CI add the checks that only authoring needs, too costly to run at every game start
	/// (rotatable-placed-items.md, section 5).
	enum class AssetChecks : uint8_t {
		Game,	   ///< what a def must pass to load
		Authoring, ///< those, and rule 12: every parts def's view, at the turns rule12Turns names, within the stop vertex limit
	};

} // namespace assets
