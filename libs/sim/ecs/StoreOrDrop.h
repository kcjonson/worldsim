#pragma once

// Getting rid of something a colonist holds: put it away in storage within reach first, and
// only drop what storage can't take. Every path where a colonist frees its hands or overflows
// its pack (hand clearing, stowing a tool for an armful, a chain-interrupted carry, crafted
// output that doesn't fit) goes through storeOrDrop, so the rule lives in one place. Garments go this way only when they
// have nowhere on the colonist to be: one in a hand that is needed stays with them (storeOrDropHeld).

#include "DropResourceCallback.h"
#include "EntityID.h"
#include "Goods.h"

#include "assets/AssetDefinition.h" // ItemCategory

#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <functional>
#include <string>

namespace ecs {

	class World;
	struct Inventory;
	struct StorageConfiguration;

	/// How close (meters, from where the item would land) a storage container must be for a
	/// colonist to put the item in it instead of dropping it. "At their feet or very close": the
	/// colonist does not walk for this.
	inline constexpr float kStoreWithinReachMeters = 1.5F;

	/// How many more units of `defName` a storage container takes: 0 unless its configuration
	/// accepts the item; otherwise its physical room (stack headroom + free slots, the Inventory's
	/// addableCount) clamped to the configured max for the item, against which everybody's units count. The one "what does
	/// this storage container take" rule, shared by the storage-to-storage pull and storeOrDrop.
	[[nodiscard]] uint32_t storageRoomFor(
		const StorageConfiguration& config,
		const Inventory&			inventory,
		const std::string&			defName,
		assets::ItemCategory		category
	);

	/// Get rid of `goods` a colonist standing at `position` has let go of: deposit
	/// as much as fits into placed storage within kStoreWithinReachMeters (nearest first; not
	/// Packaged, not a crafting station, not behind a built wall), then drop the rest through
	/// `drop`. Somebody's own go each to the best of those in reach that takes it (bestStorageFor), still his; shared goods
	/// go into nobody's own. Safe inside a system's view loop: it only mutates existing Inventory components and
	/// the drop callback enqueues. `stored`, when set, is told each storage container that took something. Returns
	/// units stored.
	uint32_t storeOrDrop(
		World& world, Goods goods, world::WorldPoint position, const DropResourceCallback& drop,
		const std::function<void(EntityID container)>& stored = {}
	);

	/// `colonist` lets go of a tool he has a second of (toolToPartWith), with `lifted` out of his hand, for the slot it is in:
	/// storeOrDrop takes it, still his. Whether there was one.
	bool partWithSpareTool(
		World&										   world,
		EntityID									   colonist,
		world::WorldPoint							   position,
		const DropResourceCallback&					   drop,
		EntityID									   lifted = kInvalidEntity,
		const std::function<void(EntityID container)>& stored = {}
	);

	/// storeOrDrop for `goods` lifted out of a hand of `colonist`. A garment, whoever's it is, stays with him instead, as
	/// handsCanBeFreed counts on: in the pack, whatever it weighs, where a counted stack (slotToMakeWay) or else a spare tool
	/// (partWithSpareTool) goes in its place when no slot is free, or back in the hand when none can. So does his own one-hand
	/// tool, but with no slot to be had it is set down, still his.
	void storeOrDropHeld(
		World&										   world,
		EntityID									   colonist,
		Goods										   goods,
		world::WorldPoint							   position,
		const DropResourceCallback&					   drop,
		const std::function<void(EntityID container)>& stored = {}
	);

} // namespace ecs
