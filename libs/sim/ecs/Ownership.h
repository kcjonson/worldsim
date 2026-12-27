#pragma once

// Who may use and move a thing. A shared thing is anybody's; an owned one is its owner's alone.
//
// By name is shared goods only, whoever asks: work, storage, crafting, and stock never count or take an owned item,
// not even for its owner. His own is taken as the one item it is, by its id. Counted goods have no owner.
//
// Related docs:
// - /docs/design/game-systems/colonists/ownership.md
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include "ClaimIndex.h"
#include "EntityID.h"
#include "Goods.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace assets {
	struct AssetDefinition;
}

namespace ecs {

	class World;
	struct Inventory;

	/// Whether `colonist` may use or move `item`: a counted good or a shared item, or his own. kInvalidEntity is the
	/// colony, whose work may touch only what is shared.
	[[nodiscard]] bool mayTake(const World& world, EntityID colonist, EntityID item);

	/// Whether a thing of this kind can be somebody's: clothes, tools, beds, and storage containers.
	[[nodiscard]] bool canHaveOwner(const assets::AssetDefinition* definition);

	/// The items tasks other than `self` are on their way for by their ids: a count or a take by name leaves each to its task.
	/// None with no index to read.
	struct ItemsClaimed {
		const ClaimIndex* index = nullptr;
		ClaimExclusion	  self;

		[[nodiscard]] std::optional<ClaimHolder> holderOf(EntityID item) const;
	};

	/// Shared units of `defName` in the pack and the hands, or in a storage container's or a station's store, less those in
	/// `claimed`. The belt is equipment and what is worn isn't carried, so neither is counted.
	[[nodiscard]] uint32_t
	sharedQuantity(const World& world, const Inventory& inventory, const std::string& defName, const ItemsClaimed& claimed = {});

	/// Up to `quantity` of what sharedQuantity counts: the pack first, then the hands, so a unit held ready is the last to
	/// go.
	Goods removeShared(const World& world, Inventory& inventory, const std::string& defName, uint32_t quantity, const ItemsClaimed& claimed = {});

	/// Whether `item` is in the hands, on the belt, or in the pack; one that is worn is in none of them.
	[[nodiscard]] bool holdsItem(const Inventory& inventory, EntityID item);

	/// `item` itself out of the hands, the belt, or the pack; empty when it isn't there.
	Goods takeItem(Inventory& inventory, EntityID item);

	/// Whether `colonist` owns a tool of `toolType` he could go for, wherever it is: he goes for no other while he can get it.
	/// A two-hand one is never fetched, so it doesn't count.
	[[nodiscard]] bool ownsTool(const World& world, EntityID colonist, std::string_view toolType);

	/// Those tools, in no order.
	[[nodiscard]] std::vector<EntityID> ownTools(const World& world, EntityID colonist, std::string_view toolType);

	/// What `colonist` gives up for a slot he needs: a spare, a one-hand tool of his in `inventory` with another of its type
	/// that stays. One the player gave him stays, and so does the one at work: `lifted`, out of a hand this moment, or else the
	/// one in a hand. Of the rest one in the pack goes before one on the belt, and that before one in a hand. None is one
	/// that he hauls to storage, or that a step of his clothes names.
	/// kInvalidEntity when he has no spare.
	[[nodiscard]] EntityID
	toolToPartWith(const World& world, EntityID colonist, const Inventory& inventory, EntityID lifted = kInvalidEntity);

	/// Whether `colonist`, with `inventory` on him, could take `item`, a tool, for himself: there is room for it
	/// (roomForTool), or a spare makes room (toolToPartWith).
	[[nodiscard]] bool canTakeTool(const World& world, EntityID colonist, const Inventory& inventory, uint32_t item);

	/// Who has `tool` on them, or in the pack they laid by to sleep; kInvalidEntity for nobody.
	[[nodiscard]] EntityID carrierOf(const World& world, EntityID tool);

	/// Whether `mover`'s work is moving `item` itself, on the way to it or with it in hand: it comes to rest by itself, and its
	/// owner has only to wait.
	[[nodiscard]] bool isMovingThing(const World& world, EntityID mover, EntityID item);

	/// What `colonist` takes `tool` from while a fellow colonist has it: them, or the pile of the pack they laid by. Only one the
	/// player gave him, and only while they are at something where they stand, asleep included: on the move they set it down
	/// (AIDecisionSystem::setDownWhatIsNotHisToKeep). kInvalidEntity otherwise, and while their work is moving it.
	[[nodiscard]] EntityID holderToTakeFrom(const World& world, EntityID colonist, EntityID tool);

	/// Whether `tool`, which `colonist` owns, is on somebody else who is about to set it down, or was let go of and doesn't lie
	/// anywhere yet. Either way he hasn't lost it, and there is nowhere to go for it this moment.
	[[nodiscard]] bool isToBeSetDown(const World& world, EntityID colonist, EntityID tool);

	/// Whether that is so of any tool of `toolType` he owns.
	[[nodiscard]] bool ownToolToBeSetDown(const World& world, EntityID colonist, std::string_view toolType);

	/// `colonist` has equipped `item` for his work: a shared tool is his from now on, and those of its type in `givenUpOn` he
	/// lets go of. While he owns one he hasn't given up on, a shared one stays shared. Nothing for anything else.
	void ownToolEquipped(World& world, EntityID colonist, EntityID item, std::span<const EntityID> givenUpOn);

	/// The owner of `old` has `better` in its place: `old` is anybody's from now on.
	void letGoFor(World& world, EntityID old, EntityID better);

	/// Whether any of `goods` belongs to somebody.
	[[nodiscard]] bool anyOwned(const World& world, const Goods& goods);

} // namespace ecs
