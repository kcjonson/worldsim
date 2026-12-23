#pragma once

// What cutting can bring the colony, and the tool it waits on. The goal systems, the Tasks list, and the crafting and
// storage dialogs read it. A row of the Tasks list speaks of its cut alone, where the dialogs also count loose piles and
// stock, so a cut can read blocked while the dialog finds its item elsewhere.

#include "../EntityID.h"

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;

	/// The items the colony's known harvestables yield, by defNameId. A harvestable offers its yield only through a colony
	/// member who remembers it and whose own hands, belt, or pack hold the tool its cut needs (inventoryHoldsToolType):
	/// the memory and inventory a cut's source query reads for the colonist deciding it, so one colonist's tree and
	/// another's axe cut nothing. Not asked: whether the yield fits what he can carry, whether he can reach the thing, and
	/// whether it is regrowing or claimed, which change from one decision to the next.
	struct ColonyHarvest {
		std::unordered_set<uint32_t> cuttable;
		/// Items none of that offers, though a member remembers a harvestable that yields them: the tool type ("Axe") the
		/// members who remember one would have to carry.
		std::unordered_map<uint32_t, std::string> missingTool;

		/// Whether any member remembers a harvestable yielding `item`, whatever tool it takes.
		[[nodiscard]] bool knows(uint32_t item) const { return cuttable.contains(item) || missingTool.contains(item); }

		/// The tool type `item` waits on; empty when a member can cut for it, or none remembers a source.
		[[nodiscard]] const std::string& missingToolFor(uint32_t item) const;
	};

	/// One pass over each member's harvestable definitions: build it once per poll or refresh and ask it about every item.
	[[nodiscard]] ColonyHarvest collectColonyHarvest(World& world, const assets::AssetRegistry& registry);

	/// The same of `colonists` alone, as though they were the whole colony.
	[[nodiscard]] ColonyHarvest collectHarvestOf(const World& world, const assets::AssetRegistry& registry, std::span<const EntityID> colonists);

} // namespace ecs
