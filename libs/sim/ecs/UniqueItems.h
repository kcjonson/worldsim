#pragma once

// The items that are their own thing: whose they are, where each one is, and what ends with its holder.
//
// Related docs:
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include "EntityID.h"
#include "PlaceKey.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {

	class LoosePileIndex;
	class World;
	struct Inventory;
	struct Memory;

	/// What `entity` is to an owner: a pile's unique item, or `entity` itself.
	[[nodiscard]] EntityID ownedThing(const World& world, EntityID entity);

	/// The colonist who owns `entity`, or the item in it when it is a pile; kInvalidEntity when it is shared.
	[[nodiscard]] EntityID ownerOf(const World& world, EntityID entity);

	/// Give `entity`, or the item in it when it is a pile, to `colonist`, who has a Colonist; kInvalidEntity shares it. A bed
	/// is communal no longer, whoever gave it. A colonist has one bed, so one given another lets go of the first. He
	/// knows where a bed or a tool he is given is.
	void setOwner(World& world, EntityID entity, EntityID colonist);

	/// The same as the player's own choice (Owner::given).
	void giveTo(World& world, EntityID entity, EntityID colonist);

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

	/// The owner of `tool` knows where it is, seen or not: the pile it lies in, or the storage container that holds it unless
	/// that is in its crate. Nothing for a tool with no owner, or on somebody.
	void rememberOwnTool(World& world, EntityID tool);

	/// Whether `colonist` last knew a tool of his to lie at `place` and nothing lies there now, which he learns by going there.
	/// With no `piles` to read, what lies there isn't asked.
	[[nodiscard]] bool looksForOwnToolAt(const World& world, const LoosePileIndex* piles, EntityID colonist, const Memory& memory, PlaceKey place);

	/// How many tools of `toolType` `colonist` owns and knows a place of (Memory::ownToolPlaces).
	[[nodiscard]] uint32_t knownOwnTools(const World& world, EntityID colonist, const Memory& memory, std::string_view toolType);

	/// What can be taken out of at `place`: a storage container's Inventory, or what is in the pack laid by there
	/// (LaidByPack), whose place is its pile. Null for anything else.
	[[nodiscard]] const Inventory* goodsAt(const World& world, EntityID place);
	[[nodiscard]] Inventory*	   goodsAt(World& world, EntityID place);

	/// Sets `things` to the unique items `colonist` has in their hands, on their belt, on their body, and in their pack, and
	/// the crate they carry.
	void readThingsOn(const World& world, EntityID colonist, std::vector<EntityID>& things);

	/// What `colonist` owns and doesn't have on them is shared, and so is the crate they carry: they have left the colony
	/// without it.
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

	/// Every stack in `inventory`, which is `holder`'s: the hands, the belt, what is worn, then the pack. A crate in the hands
	/// isn't an item.
	void forEachStackIn(EntityID holder, const Inventory& inventory, const std::function<void(const PlacedStack&)>& visit);

	/// Every stack in an inventory, every pile, and what is in each pack laid by to sleep (its holder the pack's own item),
	/// in that order. A crate in the hands isn't an item, and a pile at zero is gone.
	void forEachPlacedStack(const World& world, const std::function<void(const PlacedStack&)>& visit);

	struct ItemWhere {
		EntityID  holder = kInvalidEntity;
		ItemPlace place = ItemPlace::Pile;
	};

	/// Where the unique item `item` is; none while it is on its way between two places, or gone.
	[[nodiscard]] std::optional<ItemWhere> findItem(const World& world, EntityID item);

	/// What breaks the rules every unique item keeps: it is in exactly one place, of its own definition, alone; and nothing
	/// counted has an id. `onTheirWay` are the items in goods between two places. Empty when all is well.
	[[nodiscard]] std::vector<std::string> uniqueItemFaults(const World& world, std::span<const EntityID> onTheirWay = {});

} // namespace ecs
