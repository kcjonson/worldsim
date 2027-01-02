#pragma once

// What cutting can bring the colony, and the tool it waits on. The goal systems, the Tasks list, and the crafting and
// storage dialogs read it. A row of the Tasks list speaks of its cut alone, where the dialogs also count loose piles and
// stock, so a cut can read blocked while the dialog finds its item elsewhere.

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;

	/// The items the colony's known harvestables yield, by defNameId. A harvestable offers its yield only through a colony
	/// member who remembers it and holds the tool its cut needs, or could go and get one (ObtainableTools), as a cut is
	/// offered to the colonist deciding it. Of a cut that takes a tool, only those the player lets do that work count, as in a
	/// mark's wait (MarkSystem): with the only axe on somebody who may not fell, the wood waits on an axe. With everybody who
	/// remembers the harvestable forbidden the tool isn't what is wrong, and the work table says what is (WorkStalls). Not
	/// asked: what changes from one decision to the next (whether the yield fits what he can carry, whether he can reach the
	/// thing, and whether it is regrowing or claimed).
	struct ColonyHarvest {
		std::unordered_set<uint32_t> cuttable;
		/// Items none of that offers, though a member remembers a harvestable that yields them: the tool type ("Axe") none of
		/// the members who remember one could have.
		std::unordered_map<uint32_t, std::string> missingTool;

		/// Whether any member remembers a harvestable yielding `item`, whatever tool it takes.
		[[nodiscard]] bool knows(uint32_t item) const { return cuttable.contains(item) || missingTool.contains(item); }

		/// The tool type `item` waits on; empty when a member could cut for it, or none remembers a source.
		[[nodiscard]] const std::string& missingToolFor(uint32_t item) const;
	};

	/// One pass over each member's harvestable definitions: build it once per poll or refresh and ask it about every item.
	[[nodiscard]] ColonyHarvest collectColonyHarvest(World& world, const assets::AssetRegistry& registry);

} // namespace ecs
