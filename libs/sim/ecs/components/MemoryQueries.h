#pragma once

// How many remembered sources a need's nearest-of route request names. See
// /docs/design/game-systems/colonists/memory.md for design details.

#include "Task.h"

#include <cstddef>

namespace ecs {

/// How many sources one need decision asks a route for at once: its nearest-of request names this many
/// goals, the nearest by straight line that pass its query, and the task holds them (SourceChoices).
/// A round that finds no known way widens the next (SourceReachMemo::queryRoundWidening) up to kWidestRound.
inline constexpr std::size_t kNearestOfCount = 8;
inline constexpr std::size_t kWidestRound	 = SourceChoices::kCapacity;

} // namespace ecs
