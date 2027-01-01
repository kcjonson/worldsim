#pragma once

// MinimumsBeingMet Component
//
// On a storage container, the minimums it is being refilled to: each from when enough of it is missing
// (PriorityConfig::getRefillStartsAt) until it is met, with the most that was missing in that time. A refill is weighed
// against tilling, building, and marked work by that and not by what is missing now, or one far off would be left partway
// and begun again with each unit taken out. Kept by StorageGoalSystem; absent while there is none.
//
// Related docs:
// - /docs/design/game-systems/colonists/hauling-priority.md (Against other work)

#include "assets/AssetDefinition.h" // For ItemCategory

#include <algorithm>
#include <cstdint>
#include <vector>

namespace ecs {

	struct MinimumsBeingMet {
		struct Minimum {
			uint32_t			 item = 0; ///< its defNameId; 0 for the category's own total
			assets::ItemCategory category = assets::ItemCategory::None;
			uint32_t			 units = 0;			 ///< the minimum; set to another, it starts afresh
			float				 mostMissing = 0.0F; ///< of it, 0 to 1

			bool operator==(const Minimum&) const = default;
		};
		std::vector<Minimum> minimums; ///< the items', then the categories'

		/// The most that was missing of the item's own minimum or its category's, whichever is more; 0 with neither being met.
		[[nodiscard]] float mostMissing(uint32_t item, assets::ItemCategory category) const {
			float most = 0.0F;
			for (const Minimum& each : minimums) {
				if (each.item == item || (each.item == 0 && each.category == category)) {
					most = std::max(most, each.mostMissing);
				}
			}
			return most;
		}

		bool operator==(const MinimumsBeingMet&) const = default;
	};

} // namespace ecs
