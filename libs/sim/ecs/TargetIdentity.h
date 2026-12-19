#pragma once

// Which one a query's candidate or a chain's target is, by the kind of key it really has. Two are the same target exactly
// when their identities are equal; ties among candidates rank by it (the alternative's index, then its value).

#include "EntityID.h"
#include "PlaceKey.h"

#include <compare>
#include <cstdint>
#include <variant>

namespace ecs {

	/// A goal's builder spot or wall side, by its index among them.
	struct SpotIndex {
		std::uint32_t value = 0;

		bool				 operator==(const SpotIndex&) const = default;
		std::strong_ordering operator<=>(const SpotIndex&) const = default;
	};

	/// A `place="around"` point, by its index in the query's draws.
	struct DrawIndex {
		std::uint32_t value = 0;

		bool				 operator==(const DrawIndex&) const = default;
		std::strong_ordering operator<=>(const DrawIndex&) const = default;
	};

	/// None for a place that is just a point (the creature's own); a remembered thing's or a storage container's place
	/// key; a mover's or a destination's entity; a spot; an around point.
	using TargetIdentity = std::variant<std::monostate, PlaceKey, EntityID, SpotIndex, DrawIndex>;

} // namespace ecs
