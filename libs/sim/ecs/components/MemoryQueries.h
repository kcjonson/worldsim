#pragma once

// Memory Query Functions for AI Decision Making
// Free functions that query Memory using AssetRegistry for capability lookups.
// See /docs/design/game-systems/colonists/memory.md for design details.

#include "Memory.h"
#include "Task.h"

#include "../EntityID.h"

#include "assets/AssetDefinition.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <tuple>
#include <vector>

namespace ecs {

/// How many sources one need decision asks a route for at once: its nearest-of request names this many
/// goals, the nearest by straight line that pass its filter, and the task holds them (SourceChoices).
/// A round that finds no known way widens the next (SourceReachMemo::roundWidening) up to kWidestRound.
inline constexpr std::size_t kNearestOfCount = 8;
inline constexpr std::size_t kWidestRound	 = SourceChoices::kCapacity;

/// A source and its squared straight-line distance. A remembered world entity has `entity`; a storage
/// container the colony knows has `storage` instead, `key` its world key, `item` what it is a source of (also
/// set for a loose pile, whose entity is the item itself), and `storageIndex` its place in the caller's
/// list of storage containers. `goal` is where a route to it ends: the source itself, or the stand point beside the
/// placed obstacle it lies in, set by whoever admits it.
struct SourceCandidate {
	float					distSq;
	uint64_t				key;
	const KnownWorldEntity* entity;
	glm::vec2				position;
	uint32_t				item = 0;
	EntityID				storage = kInvalidEntity;
	uint32_t				storageIndex = 0;
	glm::vec2				goal{0.0F, 0.0F};
};

/// A candidate at `position` seen from `fromPosition`.
[[nodiscard]] inline SourceCandidate sourceCandidate(const glm::vec2& fromPosition, uint64_t key, const glm::vec2& position) {
	const glm::vec2 diff = position - fromPosition;
	return {.distSq = glm::dot(diff, diff), .key = key, .entity = nullptr, .position = position, .goal = position};
}

/// The candidate keyed `keepKey` (the source the colonist is heading for) comes off first, whatever its
/// distance.
inline void putKeptFirst(std::vector<SourceCandidate>& scratch, std::optional<uint64_t> keepKey) {
	if (!keepKey.has_value()) {
		return;
	}
	for (SourceCandidate& candidate : scratch) {
		if (candidate.key == *keepKey) {
			candidate.distSq = -1.0F;
		}
	}
}

/// Hand `scratch`'s candidates to `visit` nearest by straight line first, ties broken by key and then
/// item (every item in one storage container shares its key) so the order is deterministic, until it returns
/// false. Only the candidates handed over are ordered (a heap), and `scratch` is consumed. True when
/// every candidate was handed over.
template <typename Visit> bool visitNearestFirst(std::vector<SourceCandidate>& scratch, Visit&& visit) {
	const auto farther = [](const SourceCandidate& a, const SourceCandidate& b) {
		return std::tie(a.distSq, a.key, a.item) > std::tie(b.distSq, b.key, b.item);
	};
	std::make_heap(scratch.begin(), scratch.end(), farther);
	while (!scratch.empty()) {
		std::pop_heap(scratch.begin(), scratch.end(), farther);
		SourceCandidate nearest = scratch.back();
		scratch.pop_back();
		if (!visit(nearest)) {
			return scratch.empty();
		}
	}
	return true;
}

/// A need's nearest-of route request, filled with the survivors of its search nearest first: complete at `size`
/// sources, or at the source the creature heads for (`keptKey`) when that comes first, which is then named alone.
class NearestOfRound {
  public:
	NearestOfRound(SourceChoices& newChoices, std::size_t newSize, std::optional<uint64_t> newKeptKey)
		: choices(newChoices),
		  size(newSize),
		  keptKey(newKeptKey) {}

	[[nodiscard]] bool complete() const { return choices.size() >= size || (choices.size() == 1 && keptKey == choices[0].sourceKey); }
	void			   push(const SourceChoice& choice) { choices.push(choice); }

  private:
	SourceChoices&			choices;
	std::size_t				size;
	std::optional<uint64_t> keptKey;
};

} // namespace ecs
