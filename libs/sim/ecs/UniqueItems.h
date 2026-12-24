#pragma once

// The items that are their own thing: whose they are, where each one is, and what ends with its holder.
//
// Related docs:
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include "EntityID.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace ecs {

	class World;

	/// What `entity` is to an owner: a pile's unique item, or `entity` itself.
	[[nodiscard]] EntityID ownedThing(const World& world, EntityID entity);

	/// The colonist who owns `entity`, or the item in it when it is a pile; kInvalidEntity when it is shared.
	[[nodiscard]] EntityID ownerOf(const World& world, EntityID entity);

	/// Give `entity`, or the item in it when it is a pile, to `colonist`, who has a Colonist; kInvalidEntity shares it. A bed
	/// is communal no longer, whoever gave it. A colonist has one bed, so one given another lets go of the first, and he
	/// knows where the new one stands.
	void setOwner(World& world, EntityID entity, EntityID colonist);

	/// Whether `entity` is something colonists sleep on, in its crate or out of it.
	[[nodiscard]] bool isBed(const World& world, EntityID entity);

	/// Whether the player has set the bed `entity` for anyone to sleep in and nobody to own.
	[[nodiscard]] bool isCommunal(const World& world, EntityID entity);

	/// Set the bed `bed` communal, taking it from its owner. Anything that is no bed is left as it is.
	void setCommunal(World& world, EntityID bed);

	/// `colonist` has fallen asleep in `bed`: it is his from now on when it is shared, not communal, and he has none.
	void ownBedSleptIn(World& world, EntityID colonist, EntityID bed);

	/// The owner of `bed` knows where it stands, seen or not, unless it is in its crate. Nothing for a bed with no owner.
	void rememberOwnBed(World& world, EntityID bed);

	/// What `colonist` owns and doesn't have on them is shared: they have left the colony without it.
	void shareLeftBehind(World& world, EntityID colonist);

	/// From now on the unique items a destroyed entity holds end with it, and what a destroyed colonist owned is shared.
	/// Once for each world, before it holds any.
	void followDestroyedHoldersAndOwners(World& world);

	/// Where an item is: a slot of an inventory, on the body, or a pile. A two-hand item is in BothHands once.
	enum class ItemPlace : std::uint8_t { LeftHand, RightHand, BothHands, Belt, Worn, Pack, Pile };

	/// "left hand", "pack", ...
	[[nodiscard]] const char* itemPlaceName(ItemPlace place);

	struct PlacedStack {
		EntityID		   holder;
		ItemPlace		   place;
		const std::string& defName;
		std::uint32_t	   quantity;
		EntityID		   uniqueItem;
	};

	/// Every stack in an inventory and every pile, by inventory then by pile. A crate in the hands isn't an item, and a
	/// pile at zero is gone.
	void forEachPlacedStack(const World& world, const std::function<void(const PlacedStack&)>& visit);

	/// What breaks the rules every unique item keeps: it is in exactly one place, of its own definition, alone; and nothing
	/// counted has an id. `onTheirWay` are the items in goods between two places. Empty when all is well.
	[[nodiscard]] std::vector<std::string> uniqueItemFaults(const World& world, std::span<const EntityID> onTheirWay = {});

} // namespace ecs
