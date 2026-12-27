#pragma once

// "Owner" on a selected bed, storage container, garment, or tool (docs/design/game-systems/colonists/ownership.md).

#include "scenes/game/ui/components/InfoSlot.h"

#include <ecs/World.h>

#include <functional>

namespace world_sim {

	/// Give `item` to a colonist, or share it (kInvalidEntity).
	using OwnerChosenCallback = std::function<void(ecs::EntityID item, ecs::EntityID colonist)>;

	/// Set `bed` communal.
	using CommunalChosenCallback = std::function<void(ecs::EntityID bed)>;

	/// Whose `item` is, and everyone it can be given to: the colony's colonists, and its owner if they have left it.
	/// With `onCommunalChosen` (a bed's), it can be set communal too.
	[[nodiscard]] ChoiceSlot ownerChoice(
		const ecs::World&			  world,
		ecs::EntityID				  item,
		const OwnerChosenCallback&	  onOwnerChosen,
		const CommunalChosenCallback& onCommunalChosen = {}
	);

} // namespace world_sim
