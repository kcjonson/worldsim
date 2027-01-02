#pragma once

// The JSON of `/api/state?what=items`: every item that is its own thing (ecs::UniqueItem) with what it is made of, a
// garment's colours, whose it is, and where it is, and what uniqueItemFaults says of them.

#include <ecs/EntityID.h>
#include <ecs/PlacedItemIndex.h>
#include <outfits/PutOnFor.h>

#include <span>
#include <string>

namespace ecs {
	class World;
	struct Inventory;
}

namespace world_sim {

	/// The colours of a garment, a unique item, as `["#RRGGBB",...]`; empty for any other item.
	std::string garmentColorsJson(const ecs::World& world, ecs::EntityID garment);

	/// What a garment is on for: the condition's definition, or the id `what=clothing` gives the player's own.
	std::string putOnForText(const outfits::PutOnFor& putOnFor);

	/// What `colonist` has still to put on, take off, and put away, in order, as `[{"step","id","for"},...]`: `changing` in
	/// `what=colonists`.
	std::string clothesChangeJson(const ecs::World& world, ecs::EntityID colonist);

	/// What `inventory` has on, innermost first, as `[{"garment","id","material","colors"},...]`: `worn` in `what=colonists`.
	std::string wornJson(const ecs::World& world, const ecs::Inventory& inventory);

	/// A placed item's `"useAreas":[ring,...]` and `"standing":[ring,...]`, where a colonist may stand in them as last
	/// worked out, outer rings of `[x,y]` in metres from the landing: fields of `what=placement`.
	std::string useAreaFields(const ecs::PlacedItemIndex::Entry& item);

	/// `onTheirWay` are the items in drops waiting for the end of the tick.
	std::string itemsStateJson(const ecs::World& world, std::span<const ecs::EntityID> onTheirWay);

} // namespace world_sim
