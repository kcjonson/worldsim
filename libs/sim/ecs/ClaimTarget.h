#pragma once

// What a claim is on: a remembered thing by its place key, an entity, a goal, a wild animal by its own key, or a strip. See
// /docs/technical/task-claims.md.

#include "AnimalKey.h"
#include "EntityID.h"
#include "PlaceKey.h"

#include <fields/StripKey.h>

#include <compare>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <variant>

namespace ecs {

	/// A GoalTask's id, apart from an EntityID, which is a uint64_t too.
	struct GoalId {
		std::uint64_t value = 0;

		bool				 operator==(const GoalId&) const = default;
		std::strong_ordering operator<=>(const GoalId&) const = default;
	};

	/// A variant with one alternative per key space, so one integer is never read in two of them. An entity is named only
	/// through entity(), since an EntityID is a bare integer; nothing builds one empty (std::optional where none is meant).
	/// A wild animal is never named by its entity, which goes when the animal is no longer simulated.
	struct ClaimTarget : std::variant<PlaceKey, EntityID, GoalId, AnimalKey, fields::StripKey> {
		explicit ClaimTarget(PlaceKey key)
			: variant(std::in_place_type<PlaceKey>, key) {}
		explicit ClaimTarget(GoalId goal)
			: variant(std::in_place_type<GoalId>, goal) {}
		explicit ClaimTarget(AnimalKey animal)
			: variant(std::in_place_type<AnimalKey>, animal) {}
		explicit ClaimTarget(const fields::StripKey& strip)
			: variant(std::in_place_type<fields::StripKey>, strip) {}

		[[nodiscard]] static ClaimTarget entity(EntityID entity) { return ClaimTarget(std::in_place_type<EntityID>, entity); }
		[[nodiscard]] static ClaimTarget goal(std::uint64_t goalId) { return ClaimTarget(GoalId{goalId}); }
		[[nodiscard]] static ClaimTarget worldKey(PlaceKey key) { return ClaimTarget(key); }
		[[nodiscard]] static ClaimTarget strip(const fields::StripKey& key) { return ClaimTarget(key); }

		[[nodiscard]] const PlaceKey* place() const { return std::get_if<PlaceKey>(this); }
		[[nodiscard]] const fields::StripKey* stripKey() const { return std::get_if<fields::StripKey>(this); }
		[[nodiscard]] EntityID		  entityId() const { return std::get<EntityID>(*this); }
		[[nodiscard]] std::uint64_t	  goalId() const { return std::get<GoalId>(*this).value; }

		/// What the one of `visitors` for its kind returns. It takes one for each kind, so a kind added later is missed nowhere.
		template <typename... Visitors>
		decltype(auto) match(Visitors&&... visitors) const {
			struct Each : std::decay_t<Visitors>... {
				using std::decay_t<Visitors>::operator()...;
			};
			return std::visit(Each{std::forward<Visitors>(visitors)...}, static_cast<const variant&>(*this));
		}

	  private:
		ClaimTarget(std::in_place_type_t<EntityID> tag, EntityID entity)
			: variant(tag, entity) {}
	};

	/// What a claim on the mover `name` names is on.
	[[nodiscard]] inline ClaimTarget claimOnMover(const MoverName& name) {
		const auto* animal = std::get_if<AnimalKey>(&name);
		return animal != nullptr ? ClaimTarget(*animal) : ClaimTarget::entity(std::get<EntityID>(name));
	}

	static_assert(sizeof(ClaimTarget) == sizeof(std::variant<PlaceKey, EntityID, GoalId>), "an animal's key and a strip's make no claim larger");
	static_assert(!std::is_default_constructible_v<ClaimTarget>);
	static_assert(!std::is_constructible_v<ClaimTarget, std::uint64_t> && !std::is_convertible_v<std::uint64_t, ClaimTarget>);

} // namespace ecs
