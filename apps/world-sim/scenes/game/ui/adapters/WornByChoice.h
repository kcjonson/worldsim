#pragma once

// "Worn by" on a selected garment: who is told to wear that very one
// (docs/design/game-systems/colonists/clothing/dressing.md, Told to wear one thing).

#include "scenes/game/ui/components/InfoSlot.h"

#include <assets/AssetRegistry.h>
#include <ecs/World.h>

#include <functional>
#include <optional>

namespace world_sim {

	/// Tell `colonist` to wear `item`, or nobody (kInvalidEntity).
	using WearerChosenCallback = std::function<void(ecs::EntityID item, ecs::EntityID colonist)>;

	/// Nobody, or one of the colony's colonists. None for what is no garment worn in a slot.
	[[nodiscard]] std::optional<ChoiceSlot> wornByChoice(
		const ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID item, const WearerChosenCallback& onWearerChosen
	);

	/// Does what the choice says. Nothing when the garment or the colonist is gone by then.
	void chooseWearer(ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID item, ecs::EntityID colonist);

} // namespace world_sim
