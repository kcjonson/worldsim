#pragma once

// From a mover's entity to who it is (MoverName), and back.

#include "AnimalKey.h"
#include "EntityID.h"
#include "World.h"
#include "components/WildAnimal.h"

namespace ecs {

	/// Who the mover `entity` is: a wild animal's key, anyone else's entity.
	[[nodiscard]] inline MoverName moverNameOf(const World& world, EntityID entity) {
		const auto* animal = world.getComponent<WildAnimal>(entity);
		return animal != nullptr ? MoverName(animal->key) : MoverName(entity);
	}

	/// The live entity of whom `name` names; kInvalidEntity while there is none.
	[[nodiscard]] inline EntityID moverNamed(const World& world, const MoverName& name) {
		if (const auto* animal = std::get_if<AnimalKey>(&name)) {
			return world.liveAnimals().find(*animal);
		}
		const EntityID entity = std::get<EntityID>(name);
		return world.isAlive(entity) ? entity : kInvalidEntity;
	}

} // namespace ecs
