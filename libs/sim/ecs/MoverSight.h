#pragma once

// What the player sees of a mover (player-visibility.md 3.6, 3.7): a thing that moves by itself (an AgentRadius) and
// is no colony member shows only while a colonist sees both where it is drawn and where it stands; a colony member
// always does. The picture may run behind the simulation (simulation-threading.md): by the drawn place alone a creature
// that stepped out of sight would still show, and one could show on ground nobody saw it on. The renderer draws by it,
// selection picks by it, and the order tools and the hunt badges find and follow a creature by it. What is no mover is
// not this rule's to hide: selection and the order tools gate it on ground the player has seen instead.

#include "ColonyMembership.h"
#include "EntityID.h"
#include "World.h"
#include "components/AgentRadius.h"
#include "components/Location.h"
#include "systems/PlayerVisibilitySystem.h"

#include <world/coordinates/WorldPoint.h>

namespace ecs {

	[[nodiscard]] inline bool isMover(const World& world, EntityID entity) { return world.getComponent<AgentRadius>(entity) != nullptr; }

	/// Whether `entity`, drawn at `drawn`, shows to the player by the mover rule; `inSight(point)` is whether a
	/// colonist sees that point now, asked only of a mover that is no colony member.
	template <typename InSight>
	[[nodiscard]] bool moverShows(const World& world, EntityID entity, world::WorldPoint drawn, InSight&& inSight) {
		if (!isMover(world, entity) || isColonyMember(world, entity)) {
			return true;
		}
		const auto* standing = world.getComponent<Location>(entity);
		return standing != nullptr && inSight(drawn) && (standing->point == drawn || inSight(standing->point));
	}

	/// The mover rule against player visibility: with it off (`visibility` null, PlayerVisibilitySystem::gate) every
	/// mover shows.
	[[nodiscard]] inline bool
	moverShows(const World& world, EntityID entity, world::WorldPoint drawn, const PlayerVisibilitySystem* visibility) {
		return moverShows(world, entity, drawn, [visibility](world::WorldPoint at) { return visibility == nullptr || visibility->isVisible(at); });
	}

} // namespace ecs
