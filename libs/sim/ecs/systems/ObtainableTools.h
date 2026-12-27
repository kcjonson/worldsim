#pragma once

// Whether a colonist holds the tool a cut takes or could go and get one: the one reading behind the crafting and storage
// dialogs, the station panel, the Tasks list (ColonyHarvest), the waits of marks (MarkSystem), and the work table
// (WorkRowStats), so what the player is told waits on a tool is what no decision would find one for
// (AIDecisionSystem::lookForTool). It counts the places the query a fetch names looks in. See /docs/technical/queries-and-chains.md (A cut whose tool he goes for).

#include "../EntityID.h"

#include <cstdint>
#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Memory;

	/// How a colonist stands to a type of tool, the best last.
	enum class ToolAccess : uint8_t {
		None,	   // he has none of his own, and there is none he could get
		OthersGet, // another is on his way to each there is that he could get, or carrying it as goods
		CouldGet,  // off the ground, or out of storage
		Own
	};

	/// The colony's tools as they are when first asked, each member's packs and the storage containers gone through once
	/// however many ask: build one for a poll, a refresh, or an update.
	class ObtainableTools {
	  public:
		ObtainableTools(World& colonyWorld, const assets::AssetRegistry& assetRegistry)
			: world(colonyWorld),
			  registry(assetRegistry) {}

		/// Whether `colonist`, a member of the colony whose memory this is, holds a tool of `toolType`, in a hand, on the belt,
		/// or in the pack, or could get one: his own when he owns one, wherever that is, else a shared one, lying loose where he
		/// himself remembers it, or in a storage container the colony knows, set up and with room to stand at it, whatever minimum
		/// it keeps. One another colonist holds
		/// is that colonist's, unless he only carries it as goods, and one that belongs to somebody is fetched by nobody else;
		/// one of two hands counts only for whoever holds it. Always so for no tool; never for one with no inventory.
		///
		/// Left out, as they change from one decision to the next: whether another is on his way to it, whether he has a hand,
		/// belt slot, or pack slot for it, how far off it is, and whether he has a way to it.
		[[nodiscard]] bool couldHave(const std::string& toolType, EntityID colonist, const Memory& memory);

		/// How `colonist`, a member of the colony whose memory this is, null for one with none, stands to tools of `toolType` by
		/// the claims of the last decisions; Own for no tool.
		[[nodiscard]] ToolAccess accessOf(const std::string& toolType, EntityID colonist, const Memory* memory);
		/// Whether `colonist`, a member of the colony, has a tool of `toolType` of his own (holdsOwnTool).
		[[nodiscard]] bool hasOwn(const std::string& toolType, EntityID colonist);
		/// Whether `colonist`, who could have a tool of `toolType` (couldHave), carries one or has a hand, belt slot, or pack slot
		/// for one he could get.
		[[nodiscard]] bool hasRoomForOne(const std::string& toolType, EntityID colonist, const Memory& memory);

	  private:
		/// Whether there is a one-hand tool of `toolType` for `colonist` to go and get, of an item `fits` takes.
		template <typename Fits>
		[[nodiscard]] bool couldFetch(const std::string& toolType, EntityID colonist, const Memory& memory, const Fits& fits);
		/// Whether each tool of `toolType` that `colonist` could get (couldHave) is one another colonist is on his way to or
		/// carrying as goods, by the claims of the last decisions, so there is none for him now.
		[[nodiscard]] bool othersHaveEach(const std::string& toolType, EntityID colonist, const Memory& memory);

		/// The tools of one type the colony has, those lying loose aside.
		struct Kind {
			const std::string*	  toolType = nullptr;
			std::vector<EntityID> holders;
			/// Those in storage or carried as goods, but for one of two hands: anybody could get one, wherever he has been.
			std::vector<uint32_t> anybodys;
			struct Stored {
				EntityID storageContainer = kInvalidEntity;
				uint32_t item = 0;
				/// The one item it is and whose, for one with an owner; none for the shared ones.
				EntityID uniqueItem = kInvalidEntity;
				EntityID owner = kInvalidEntity;
			};
			std::vector<Stored> stored;
		};
		/// Null for a type the colony has none of but what may lie loose.
		[[nodiscard]] const Kind* kindOf(const std::string& toolType);
		void					  gather();
		/// Whether `colonist` remembers a loose `item` that is his, or with `ownOnly` false one that is shared, or has gone and
		/// nobody has seen that yet.
		[[nodiscard]] bool knowsLoose(uint32_t item, EntityID colonist, const Memory& memory, bool ownOnly);

		World&						 world;
		const assets::AssetRegistry& registry;
		std::vector<Kind>			 kinds;
		bool						 gathered = false;
	};

} // namespace ecs
