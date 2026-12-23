#pragma once

// Why the give verb gives nothing of a material, or put fewer units into an inventory than it was asked for, and
// why a storage container takes neither a unit nor a rule.

#include <cstdint>
#include <string>

namespace assets {
	struct AssetDefinition;
	enum class ItemCategory : uint8_t;
}
namespace ecs {
	struct Inventory;
}

namespace world_sim {

	/// What kept `inventory` from taking more of `material` through `slot` (hands, belt, or anything
	/// else for the pack or a storage container), read after the give: the other items in the hands by name, an
	/// armful his carry weight leaves no room for, a full belt, or no room.
	std::string giveShortfallReason(const ecs::Inventory& inventory, const std::string& material, const std::string& slot);

	/// How many of `material` `inventory` takes through `slot` right now: the give verb makes no more than that.
	std::uint32_t giveRoom(const ecs::Inventory& inventory, const std::string& material, const std::string& slot);

	/// Why `definition` can't be made of `madeOf`, the item `name`: it is counted, `madeOf` is no item, or it is a garment
	/// and `madeOf` is no material of its group (AssetDefinition::isMaterialOf). Empty when it can, and for no `name`.
	std::string giveMadeOfRefusal(const assets::AssetDefinition& definition, const assets::AssetDefinition* madeOf, const std::string& name);

	/// What a dev verb makes a `defName` of: `madeOf`, or with none what a garment usually is (assets::usualMaterial).
	std::string materialGiven(const std::string& defName, const std::string& madeOf);

	/// Why `material` is given nowhere: empty for an item, else that its registry `definition` is
	/// missing (an unknown name, which an inventory would take as it takes any string) or is not an
	/// item (furniture, a station).
	std::string giveMaterialRefusal(const assets::AssetDefinition* definition, const std::string& material);

	/// Why a storage container of definition `container` gets neither a rule for nor a unit of `item` (an item's
	/// defName, or "*" for all of `category`): empty when its definition holds `category`, else "<item or
	/// category> is not something a <container> holds", or that it has no definition. The give and storage verbs
	/// both answer with it, so neither builds a container a player's storage dialog could not.
	std::string storageHoldsRefusal(const assets::AssetDefinition* container, const std::string& item, assets::ItemCategory category);

} // namespace world_sim
