#pragma once

// What the player sees, as the order tools, the hunt badges, and the selection panel carry it: the ground he has seen,
// and what a colonist sees now, as two tests a unit test can stand in for. A creature is judged by the one mover rule
// (ecs/MoverSight.h), which the renderer and selection ask too; this only feeds it these tests. With player visibility
// off (none registered, or the dev reveal on) he sees everything.

#include <ecs/EntityID.h>
#include <ecs/MoverSight.h>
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

		/// Whether `creature` lives and shows by the mover rule where it stands now.
		[[nodiscard]] bool seesCreature(const ecs::World& world, ecs::EntityID creature) const {
			if (!world.isAlive(creature)) {
				return false;
			}
			const auto* location = world.getComponent<ecs::Location>(creature);
			return location != nullptr &&
				   ecs::moverShows(world, creature, location->point, [this](world::WorldPoint point) { return sees(point); });
		}
	};

} // namespace world_sim
