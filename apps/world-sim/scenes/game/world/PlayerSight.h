#pragma once

// What the player sees, as player visibility answers it (player-visibility.md): the ground he has seen, and what a
// colonist sees now. A wild animal is drawn, picked, ordered, and followed by its hunt badge only while it stands in
// sight, and every one of those asks here. With player visibility off (none registered, or the dev reveal on) he sees
// everything.

#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <ecs/components/Location.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <world/coordinates/WorldPoint.h>

#include <functional>

namespace world_sim {

	struct PlayerSight {
		/// Whether the player has seen the ground at a point. Every point when empty.
		std::function<bool(world::WorldPoint point)> seen;
		/// Whether a colonist sees a point now. Every point when empty.
		std::function<bool(world::WorldPoint point)> visible;

		[[nodiscard]] static PlayerSight of(ecs::World& world) {
			const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
			if (visibility == nullptr) {
				return {};
			}
			return {
				.seen = [visibility](world::WorldPoint point) { return visibility->isSeen(point); },
				.visible = [visibility](world::WorldPoint point) { return visibility->isVisible(point); },
			};
		}

		[[nodiscard]] bool hasSeen(world::WorldPoint point) const { return !seen || seen(point); }
		[[nodiscard]] bool sees(world::WorldPoint point) const { return !visible || visible(point); }

		/// Whether `creature` lives and stands in sight now.
		[[nodiscard]] bool seesCreature(const ecs::World& world, ecs::EntityID creature) const {
			if (!world.isAlive(creature)) {
				return false;
			}
			const auto* location = world.getComponent<ecs::Location>(creature);
			return location != nullptr && sees(location->point);
		}
	};

} // namespace world_sim
