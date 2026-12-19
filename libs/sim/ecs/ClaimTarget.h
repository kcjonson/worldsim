#pragma once

// What a claim is on: a remembered thing by its place key, an entity, or a goal. See /docs/technical/task-claims.md.

#include "EntityID.h"
#include "PlaceKey.h"

#include <compare>
#include <cstdint>

namespace ecs {

	enum class TargetKind : uint8_t {
		WorldKey, // a place key (ecs::placeKey), in ClaimTarget::place
		Entity,	  // EntityID, in ClaimTarget::id
		Goal	  // GoalTask::id, in ClaimTarget::id
	};

	/// Built only through the factories, so a world-key target carries its place key and the others their id, never
	/// one integer read in two key spaces.
	struct ClaimTarget {
		TargetKind kind = TargetKind::Entity;
		uint64_t   id = 0;
		PlaceKey   place;

		[[nodiscard]] static ClaimTarget entity(EntityID entity) { return {.kind = TargetKind::Entity, .id = entity}; }
		[[nodiscard]] static ClaimTarget goal(uint64_t goalId) { return {.kind = TargetKind::Goal, .id = goalId}; }
		[[nodiscard]] static ClaimTarget worldKey(PlaceKey key) { return {.kind = TargetKind::WorldKey, .place = key}; }

		[[nodiscard]] bool empty() const { return kind == TargetKind::WorldKey ? place.empty() : id == 0; }

		bool				 operator==(const ClaimTarget&) const = default;
		std::strong_ordering operator<=>(const ClaimTarget&) const = default;
	};

} // namespace ecs
