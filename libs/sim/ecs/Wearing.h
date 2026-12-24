#pragma once

// What a colonist has on: the garments in Inventory::worn, each a unique item. putOn and takeOff are the only ways one
// gets on and off.
//
// Related docs:
// - /docs/design/game-systems/colonists/clothing/slots.md (what can be worn together)
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include "EntityID.h"
#include "Goods.h"
#include "figure/WornLooks.h"

#include <outfits/PutOnFor.h>

#include <span>
#include <string>
#include <vector>

namespace ecs {

	class World;
	struct Inventory;

	/// What comes off when a garment of `defName` goes on, innermost first.
	[[nodiscard]] std::vector<EntityID> wouldComeOff(const Inventory& inventory, const std::string& defName);

	/// Puts `garment` on `colonist`, whose it is from now on, for `putOnFor`, which it keeps while it is on. What it
	/// clashes with (wouldComeOff) comes off and is returned, still whose it was, for the caller to put somewhere. Goods
	/// that aren't one garment, or for somebody who is no colonist, are returned as they came.
	[[nodiscard]] std::vector<Goods> putOn(World& world, EntityID colonist, Goods garment, const outfits::PutOnFor& putOnFor = {});

	/// Takes `garment` off `colonist`, for the caller to put somewhere. Empty when they don't have it on.
	Goods takeOff(World& world, EntityID colonist, EntityID garment);

	/// Whether a garment of `defName` comes off to sleep: a pack (worn on the back) or armour, by its definition.
	[[nodiscard]] bool comesOffToSleep(const std::string& defName);

	/// Makes the garments `looks` shows, of the materials it names, and puts them on `colonist`, who has nothing on.
	void dressIn(World& world, EntityID colonist, const WornLooks& looks);

	/// How what `inventory` has on looks. Copies names: keep it, and make it again once wearsExactly is false.
	[[nodiscard]] WornLooks wornLooks(const World& world, const Inventory& inventory);

	/// The garments on, innermost first.
	[[nodiscard]] std::vector<EntityID> wornItems(const Inventory& inventory);

	/// Whether `garments` are what wornItems gives. What a garment is made of never changes, so what was made from them
	/// stands.
	[[nodiscard]] bool wearsExactly(const Inventory& inventory, std::span<const EntityID> garments);

} // namespace ecs
