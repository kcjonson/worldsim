#pragma once

// What the player may see (player-visibility.md). The whole map is shown as revealed until the round seen record
// (vision::globe::SeenArea) and each colonist's feed into it are joined here, so there is no one for `gate` to give and
// nothing asks the rest.

#include "../ISystem.h"

#include <world/coordinates/WorldPoint.h>

#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace ecs {

	class World;

	class PlayerVisibilitySystem : public ISystem {
	  public:
		void update(float /*deltaTime*/) override {}

		// After VisionSystem, whose sight it reads, and before anything that asks it.
		[[nodiscard]] int		  priority() const override { return 46; }
		[[nodiscard]] const char* name() const override { return "PlayerVisibility"; }

		[[nodiscard]] bool isSeen(world::WorldPoint /*point*/) const { return true; }
		// In a player colonist's sight now.
		[[nodiscard]] bool isVisible(world::WorldPoint /*point*/) const { return true; }
		// The whole outline is seen.
		[[nodiscard]] bool covers(const std::vector<world::WorldPoint>& /*outline*/) const { return true; }
		// The seen point on the way from `from` to `to` nearest `to`.
		[[nodiscard]] std::optional<world::WorldPoint> lastSeenToward(world::WorldPoint /*from*/, world::WorldPoint to) const { return to; }
		// Moves when the seen record does.
		[[nodiscard]] std::uint64_t epoch() const { return 0; }
		[[nodiscard]] bool			revealed() const { return true; }

		// The system when the player's input and sight rules apply: null when none is registered or the map is
		// revealed, so a caller gates exactly when it is handed one.
		[[nodiscard]] static const PlayerVisibilitySystem* gate(World& /*world*/) { return nullptr; }
	};

} // namespace ecs
