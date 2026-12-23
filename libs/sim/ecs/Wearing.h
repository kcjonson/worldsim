#pragma once

// What a colonist has on: the garments in Inventory::worn, each a unique item. putOn and takeOff are the only ways one
// gets on and off.
//
// Related docs:
// - /docs/design/game-systems/colonists/clothing.md (what can be worn together)
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include "EntityID.h"
#include "Goods.h"
#include "figure/WornLooks.h"

#include <cedar/graphics/Color.h>

#include <span>
#include <string>
#include <vector>

namespace ecs {

	class World;
	struct Inventory;

	/// What comes off when a garment of `defName` goes on, innermost first.
	[[nodiscard]] std::vector<EntityID> wouldComeOff(const Inventory& inventory, const std::string& defName);

	/// Puts `garment` on `colonist`, whose it is from now on. What it clashes with (wouldComeOff) comes off and is
	/// returned, still whose it was, for the caller to put somewhere. Goods that aren't one garment, or for somebody who
	/// is no colonist, are returned as they came.
	[[nodiscard]] std::vector<Goods> putOn(World& world, EntityID colonist, Goods garment);

	/// Takes `garment` off `colonist`, for the caller to put somewhere. Empty when they don't have it on.
	Goods takeOff(World& world, EntityID colonist, EntityID garment);

	/// Makes the garments `looks` shows, in its colours, and puts them on `colonist`, who has nothing on.
	void dressIn(World& world, EntityID colonist, const WornLooks& looks);

	/// The colours of `garment`, a unique item: its own, or its definition's.
	[[nodiscard]] std::vector<cedar::Color> garmentColors(const World& world, EntityID garment);

	/// How what `inventory` has on looks. Copies names and colours: keep it, and make it again once wearsExactly is false.
	[[nodiscard]] WornLooks wornLooks(const World& world, const Inventory& inventory);

	/// The garments on, innermost first.
	[[nodiscard]] std::vector<EntityID> wornItems(const Inventory& inventory);

	/// Whether `garments` are what wornItems gives. A garment never changes its look, so what was made from them stands.
	[[nodiscard]] bool wearsExactly(const Inventory& inventory, std::span<const EntityID> garments);

} // namespace ecs
