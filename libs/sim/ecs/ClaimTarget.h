#pragma once

// What a claim is on: a remembered thing by its place key, an entity, or a goal. See /docs/technical/task-claims.md.

#include "EntityID.h"
#include "PlaceKey.h"

#include <compare>
#include <cstdint>
#include <variant>

namespace ecs {

	/// A GoalTask's id, apart from an EntityID, which is a uint64_t too.
	struct GoalId {
		std::uint64_t value = 0;

		bool				 operator==(const GoalId&) const = default;
		std::strong_ordering operator<=>(const GoalId&) const = default;
	};

	/// A variant with one alternative per key space, so one integer is never read in two of them. The factories name the
	/// key space where an id alone would not.
	struct ClaimTarget : std::variant<PlaceKey, EntityID, GoalId> {
		using variant::variant;

		[[nodiscard]] static ClaimTarget entity(EntityID entity) { return ClaimTarget{std::in_place_type<EntityID>, entity}; }
		[[nodiscard]] static ClaimTarget goal(std::uint64_t goalId) { return ClaimTarget{GoalId{goalId}}; }
		[[nodiscard]] static ClaimTarget worldKey(PlaceKey key) { return ClaimTarget{key}; }

		[[nodiscard]] const PlaceKey* place() const { return std::get_if<PlaceKey>(this); }
		[[nodiscard]] EntityID		  entityId() const { return std::get<EntityID>(*this); }
		[[nodiscard]] std::uint64_t	  goalId() const { return std::get<GoalId>(*this).value; }
	};

} // namespace ecs
