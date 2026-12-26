#pragma once

// Whether a colonist holds the tool a cut takes or could go and get one: the one reading behind the crafting and storage
// dialogs, the station panel, the Tasks list (ColonyHarvest), the waits of marks (MarkSystem), and the work table
// (WorkRowStats), so what the player is told waits on a tool is what no decision would find one for
// (AIDecisionSystem::lookForTool). It counts the places the query a fetch names looks in. See /docs/technical/queries-and-chains.md (A cut whose tool he goes for).

#include "../EntityID.h"
#include "../PlaceKey.h"

#include <world/coordinates/WorldPoint.h>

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
		/// or in the pack, or could get one: his own or a shared one, lying loose where he himself remembers it, or in a storage
		/// container the colony knows, set up and with room to stand at it, whatever minimum it keeps, and in his reach
		/// (AIDecisionSystem::inReach). One another colonist holds is that colonist's, unless he only carries it as goods, and one
		/// that belongs to somebody is fetched by nobody else; one of two hands counts only for whoever holds it. Always so for no
		/// tool; never for one with no inventory.
		///
		/// Left out, as they change from one decision to the next: whether another is on his way to it, and whether he has a hand,
		/// belt slot, or pack slot for it. Left out too: how far the work is by way of it.
		[[nodiscard]] bool couldHave(const std::string& toolType, EntityID colonist, const Memory& memory);

		/// How `colonist`, a member of the colony whose memory this is, null for one with none, stands to tools of `toolType` by
		/// the claims of the last decisions; Own for no tool. One out of his reach counts, so that the work table can say so.
		[[nodiscard]] ToolAccess accessOf(const std::string& toolType, EntityID colonist, const Memory* memory);
		/// Whether `colonist`, a member of the colony, has a tool of `toolType` of his own (holdsOwnTool).
		[[nodiscard]] bool hasOwn(const std::string& toolType, EntityID colonist);
		/// Whether `colonist`, who could have a tool of `toolType` (couldHave), carries one or has a hand, belt slot, or pack slot
		/// for one he knows of.
		[[nodiscard]] bool hasRoomForOne(const std::string& toolType, EntityID colonist, const Memory& memory);

		/// Whether a tool of `toolType` that `colonist` owns is where he could go and get it, as couldHave reads it.
		[[nodiscard]] bool ownInReach(const std::string& toolType, EntityID colonist, const Memory& memory);

	  private:
		/// Whether `takes(item, place, key)` holds for a one-hand tool of `toolType` `colonist` could go for: his own, or with
		/// `ownOnly` false a shared one, stored or loose.
		template <typename Takes>
		[[nodiscard]] bool anyPlaced(const std::string& toolType, EntityID colonist, const Memory& memory, bool ownOnly, const Takes& takes);
		/// Whether each tool of `toolType` that `colonist` could go for is one another colonist is on his way to or
		/// carrying as goods, by the claims of the last decisions, so there is none for him now.
		[[nodiscard]] bool othersHaveEach(const std::string& toolType, EntityID colonist, const Memory& memory);

		/// The tools of one type the colony has, those lying loose aside.
		struct Kind {
			const std::string*	  toolType = nullptr;
			std::vector<EntityID> holders;
			/// Those a colonist carries as goods, but for one of two hands: anybody could get one once it is set down.
			std::vector<uint32_t> carried;
			struct Stored {
				EntityID		  storageContainer = kInvalidEntity;
				PlaceKey		  key;
				world::WorldPoint position;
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
		/// Whether a loose tool he may take lies at `key`, which `colonist` remembers, or has gone and he hasn't seen that yet:
		/// his own, or with `ownOnly` false a shared one.
		[[nodiscard]] bool liesAt(const PlaceKey& key, EntityID colonist, const Memory& memory, bool ownOnly);

		World&						 world;
		const assets::AssetRegistry& registry;
		std::vector<Kind>			 kinds;
		bool						 gathered = false;
	};

} // namespace ecs
