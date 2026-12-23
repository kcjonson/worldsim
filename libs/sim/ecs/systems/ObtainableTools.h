#pragma once

// Whether a colonist holds the tool a cut takes or could go and get one: the one reading behind the crafting and storage
// dialogs, the station panel, the Tasks list (ColonyHarvest), the waits of marks (MarkSystem), and the work table
// (WorkRowStats), so what the player is told waits on a tool is what no decision would find one for
// (AIDecisionSystem::lookForTool). It counts the places the query a fetch names looks in. See /docs/technical/queries-and-chains.md (A cut whose tool he goes for).

#include "../EntityID.h"

#include <queries/QueryEvaluator.h>

#include <cstdint>
#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Memory;

	/// The colony's tools as they are when first asked, each member's packs and the storage containers gone through once
	/// however many ask: build one for a poll, a refresh, or an update.
	class ObtainableTools {
	  public:
		ObtainableTools(World& colonyWorld, const assets::AssetRegistry& assetRegistry)
			: world(colonyWorld),
			  registry(assetRegistry) {}

		/// Whether `colonist`, a member of the colony whose memory this is, holds a tool of `toolType`, in a hand, on the belt,
		/// or in the pack, or could get one: lying loose where he himself remembers it, or in a storage container the colony
		/// knows, set up and with room to stand at it, whatever minimum it keeps, or on another member of the colony. A tool of
		/// two hands counts only for whoever holds it. Always so for no tool; never for one with no inventory.
		///
		/// Left out, as they change from one decision to the next: whether another is on his way to it, whether he has a hand,
		/// belt slot, or pack slot for it, how far off it is, whether he has a way to it, and whether the colonist who has it
		/// can spare it now (toolsToSpare: asleep, at work with it, or carrying it in for somebody).
		[[nodiscard]] bool couldHave(const std::string& toolType, EntityID colonist, const Memory& memory);

		/// What keeps a tool from a colonist with nothing else to do: he has nowhere to put one; nowhere but on a fellow
		/// colonist who can't spare it now; or, neither being so, there is no way to one he could go by.
		enum class Withheld : uint8_t { NoWay, InUse, NoRoom };
		/// Asked of one who could have a tool of `toolType` (couldHave), holds none, and whose last decision, with no work to
		/// do, found him none.
		[[nodiscard]] Withheld whyWithheld(const std::string& toolType, EntityID colonist, const Memory& memory);

	  private:
		/// The tools of one type the colony has, those lying loose aside.
		struct Kind {
			const std::string* toolType = nullptr;
			/// A row for each kind each member holds.
			std::vector<queries::HeldTool> held;
			std::vector<uint32_t>		   stored;
			/// Anybody could get one, wherever he has been: one that isn't of two hands is in storage or on a member.
			bool anybodys = false;
		};
		/// Null for a type the colony has none of but what may lie loose.
		[[nodiscard]] const Kind* kindOf(const std::string& toolType);
		void					  gather();

		World&						 world;
		const assets::AssetRegistry& registry;
		std::vector<Kind>			 kinds;
		bool						 gathered = false;
	};

} // namespace ecs
