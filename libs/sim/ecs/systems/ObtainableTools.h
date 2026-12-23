#pragma once

// Whether a colonist holds the tool a cut takes or could go and get one: the one reading behind the crafting and storage
// dialogs, the station panel, the Tasks list (ColonyHarvest), the waits of marks (MarkSystem), and the work table
// (WorkRowStats), so what the player is told waits on a tool is what no decision would find one for
// (AIDecisionSystem::lookForTool). It counts the places the query a fetch names looks in. See /docs/technical/queries-and-chains.md (A cut whose tool he goes for).

#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Inventory;
	struct Memory;

	/// The colony's tools as they are when first asked: build one for a poll, a refresh, or an update.
	class ObtainableTools {
	  public:
		ObtainableTools(World& colonyWorld, const assets::AssetRegistry& assetRegistry)
			: world(colonyWorld),
			  registry(assetRegistry) {}

		/// Whether the colonist with this memory and inventory holds a tool of `toolType`, in a hand, on the belt, or in the
		/// pack, or could get one: lying loose where he himself remembers it, or in a storage container the colony knows, set
		/// up and with room to stand at it, whatever minimum it keeps, or on another member of the colony. A tool of two
		/// hands counts only for whoever holds it. Always so for no tool; never for one
		/// with no inventory.
		///
		/// Left out, as they change from one decision to the next: whether another is on his way to it, whether he has a hand,
		/// belt slot, or pack slot for it, how far off it is, whether he has a way to it, and whether the colonist who has it
		/// can spare it now (toolsToSpare: asleep, at work with it, or carrying it in for somebody).
		[[nodiscard]] bool couldHave(const std::string& toolType, const Memory& memory, const Inventory* inventory);

	  private:
		/// The tool types anybody could get one of, wherever he has been.
		[[nodiscard]] const std::vector<std::string>& anybodys();

		World&						 world;
		const assets::AssetRegistry& registry;
		std::vector<std::string>	 anybodysTypes;
		bool						 anybodysRead = false;
	};

} // namespace ecs
