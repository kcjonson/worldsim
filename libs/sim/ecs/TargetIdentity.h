#pragma once

// Which one a query's candidate or a chain's target is. The alternative is its kind (QueryCandidate::kind,
// ChainTarget::kind read it), so a kind can't be paired with another kind's key. Two are the same target exactly when
// their identities are equal; ties among candidates rank by it (the alternative's index, then its value). Every
// alternative is its own type, so a bare integer is no identity.

#include "AnimalKey.h"
#include "EntityID.h"
#include "PlaceKey.h"

#include <fields/StripKey.h>

#include <compare>
#include <cstdint>
#include <type_traits>
#include <variant>

namespace ecs {

	/// A storage container the colony knows: its place key, as Memory files it, and the container.
	struct StorageContainerKey {
		PlaceKey place;
		EntityID container = kInvalidEntity;

		bool				 operator==(const StorageContainerKey&) const = default;
		std::strong_ordering operator<=>(const StorageContainerKey&) const = default;
	};

	/// A creature someone knows is about, by its entity now: it names it only while it is simulated.
	struct MoverKey {
		EntityID entity = kInvalidEntity;

		bool				 operator==(const MoverKey&) const = default;
		std::strong_ordering operator<=>(const MoverKey&) const = default;
	};

	/// An entity an option names: a goal's destination, a station, a blueprint, a packaged thing.
	struct EntityKey {
		EntityID entity = kInvalidEntity;

		bool				 operator==(const EntityKey&) const = default;
		std::strong_ordering operator<=>(const EntityKey&) const = default;
	};

	/// A goal's builder spot or wall side, by its index among them.
	struct SpotIndex {
		std::uint32_t value = 0;

		bool				 operator==(const SpotIndex&) const = default;
		std::strong_ordering operator<=>(const SpotIndex&) const = default;
	};

	/// The stand beside a goal's destination, for a goal with neither builder spots nor wall sides.
	struct GoalStand {
		bool				 operator==(const GoalStand&) const = default;
		std::strong_ordering operator<=>(const GoalStand&) const = default;
	};

	/// A `place="around"` point, by its index in the query's draws.
	struct DrawIndex {
		std::uint32_t value = 0;

		bool				 operator==(const DrawIndex&) const = default;
		std::strong_ordering operator<=>(const DrawIndex&) const = default;
	};

	/// A place that is only its point: where the creature stands, a goal's place with no entity, an order's place.
	struct PointPlace {
		bool				 operator==(const PointPlace&) const = default;
		std::strong_ordering operator<=>(const PointPlace&) const = default;
	};

	/// What a mark is on (MarkRegistry): a placed thing by its place key, or a wild animal by its own.
	using MarkTarget = std::variant<PlaceKey, AnimalKey>;

	/// None for an unresolved target; a remembered thing by its place key; then the kinds above.
	using TargetIdentity = std::variant<
		std::monostate, PlaceKey, StorageContainerKey, MoverKey, EntityKey, SpotIndex, GoalStand, DrawIndex, PointPlace, fields::StripKey>;

	static_assert(sizeof(MarkTarget) == sizeof(std::variant<PlaceKey>), "a creature's name makes no mark's target larger");
	static_assert(sizeof(TargetIdentity) == sizeof(std::variant<StorageContainerKey>), "a storage container's key is the largest");
	static_assert(!std::is_constructible_v<TargetIdentity, std::uint64_t> && !std::is_convertible_v<std::uint64_t, TargetIdentity>);

	/// A remembered thing's or a storage container's place key, the key their route verdicts are under; none otherwise.
	[[nodiscard]] inline const PlaceKey* placeKeyOf(const TargetIdentity& identity) {
		if (const auto* container = std::get_if<StorageContainerKey>(&identity)) {
			return &container->place;
		}
		return std::get_if<PlaceKey>(&identity);
	}

	/// A creature's own key for its route verdicts, so one holds as it moves: its entity, under a name no place has.
	[[nodiscard]] inline PlaceKey creatureVerdictKey(EntityID creature) {
		return {world::WorldCell::placeless(creature), 0};
	}

	/// The creature a creatureVerdictKey names; kInvalidEntity for any other key.
	[[nodiscard]] inline EntityID creatureOfVerdictKey(const PlaceKey& key) {
		return key.placelessNumber().value_or(kInvalidEntity);
	}

	/// The key a route's verdict on a target is held under (SourceReachMemo): a thing's or a storage container's place key,
	/// a creature's own key, else the key of the point `at`.
	[[nodiscard]] inline PlaceKey verdictKeyOf(const TargetIdentity& identity, world::WorldPoint at) {
		if (const PlaceKey* place = placeKeyOf(identity)) {
			return *place;
		}
		if (const auto* mover = std::get_if<MoverKey>(&identity)) {
			return creatureVerdictKey(mover->entity);
		}
		return placeKey(at, 0);
	}

	/// A storage container, a creature, or an entity target; kInvalidEntity for a thing or a place.
	[[nodiscard]] inline EntityID entityOf(const TargetIdentity& identity) {
		if (const auto* container = std::get_if<StorageContainerKey>(&identity)) {
			return container->container;
		}
		if (const auto* mover = std::get_if<MoverKey>(&identity)) {
			return mover->entity;
		}
		if (const auto* named = std::get_if<EntityKey>(&identity)) {
			return named->entity;
		}
		return kInvalidEntity;
	}

} // namespace ecs
