#pragma once

// Outfits (outfits/ColonyOutfits.h) for the dev server: /api/dev/outfit.

#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <optional>
#include <string>

namespace world_sim {

	/// Ticks `types` in the outfit called `name`, which is made if there is none, and assigns it to `colonist` if one is
	/// given. `types` is places in the slots' trees of types, by commas: "Outerwear/Coats,Tops,Head/Nothing". The message of
	/// the 400, nothing done; empty when it was.
	std::string tickOutfit(ecs::World& world, const std::string& name, const std::string& types, std::optional<ecs::EntityID> colonist);

} // namespace world_sim
