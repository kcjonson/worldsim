#pragma once

// Who may use and move a thing. A shared thing is anybody's; an owned one is its owner's alone.
//
// By name is shared goods only, whoever asks: work, storage, crafting, and stock never count or take an owned item,
// not even for its owner. His own is taken as the one item it is, by its id. Counted goods have no owner.
//
// Related docs:
// - /docs/design/game-systems/colonists/ownership.md
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include "EntityID.h"
#include "Goods.h"

#include <cstdint>
#include <string>

namespace ecs {

	class ClaimIndex;
	class World;
	struct Inventory;

	/// Whether `colonist` may use or move `item`: a counted good or a shared item, or his own. kInvalidEntity is the
	/// colony, whose work may touch only what is shared.
	[[nodiscard]] bool mayTake(const World& world, EntityID colonist, EntityID item);

	/// Shared units of `defName` in the pack and the hands, or in a storage container's or a station's store. The belt is
	/// equipment and isn't counted.
	[[nodiscard]] uint32_t sharedQuantity(const World& world, const Inventory& inventory, const std::string& defName);

	/// Up to `quantity` of what sharedQuantity counts: the pack first, then the hands, so a unit held ready is the last to
	/// go. An item claimed by its id in `claims` is left for whoever claimed it.
	Goods removeShared(const World& world, Inventory& inventory, const std::string& defName, uint32_t quantity, const ClaimIndex* claims = nullptr);

	/// Whether `item` is in the hands, on the belt, or in the pack.
	[[nodiscard]] bool holdsItem(const Inventory& inventory, EntityID item);

	/// `item` itself out of the hands, the belt, or the pack; empty when it isn't there.
	Goods takeItem(Inventory& inventory, EntityID item);

	/// Whether any of `goods` belongs to somebody.
	[[nodiscard]] bool anyOwned(const World& world, const Goods& goods);

} // namespace ecs
