#pragma once

// What asked for a garment when it went on. In a header of its own, for the item and the steps of a change to hold.

#include <cstdint>
#include <string>

namespace outfits {

	enum class ConditionId : uint32_t {};

	/// What asked for a garment when it went on, so that it makes way once that is over: one of the player's conditions, or a
	/// definition with an amount, for a garment in none of the slots that count when bare. Neither when nothing did.
	struct PutOnFor {
		std::string definition; ///< ClothingCondition::id
		ConditionId condition{};

		bool operator==(const PutOnFor&) const = default;
	};

} // namespace outfits
