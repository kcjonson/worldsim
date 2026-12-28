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

	/// The entity of whom `name` names: a wild animal's while it is simulated, else kInvalidEntity; anyone else's is the
	/// name itself, alive or not.
	[[nodiscard]] inline EntityID moverNamed(const World& world, const MoverName& name) {
		const auto* animal = std::get_if<AnimalKey>(&name);
		return animal != nullptr ? world.liveAnimals().find(*animal) : std::get<EntityID>(name);
	}

} // namespace ecs
