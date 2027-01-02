#pragma once

// Whether a colonist holds the tool a cut takes or could go and get one: the one reading behind the crafting and storage
// dialogs, the station panel, the Tasks list (ColonyHarvest), the waits of marks (MarkSystem), and the work table
// (WorkRowStats), so what the player is told waits on a tool is what no decision would find one for
// (AIDecisionSystem::lookForTool). It counts the places the query a fetch names looks in. See /docs/technical/queries-and-chains.md (A cut whose tool he goes for).

#include "../EntityID.h"
#include "../PlaceKey.h"

#include <nav/MeshComponents.h>

#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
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

	/// How a colonist could come by a tool, and so what he could cut with one.
	struct ToolWays {
		/// He has one, or somebody carries one as goods, who will set it down.
		bool has = false;
		/// Where one he could go and get lies, and how far off.
		struct Way {
			world::WorldPoint position;
			float			  meters = 0.0F;
		};
		std::vector<Way>				 ways;
		std::optional<world::WorldPoint> from; ///< where he stands
		/// How far he may walk before an answer of lacksFor changes, of those asked.
		float margin = std::numeric_limits<float>::max();

		[[nodiscard]] bool any() const { return has || !ways.empty(); }
		/// The walk to `place` by way of the tool it is shortest by; 0 for one he has.
		[[nodiscard]] float metersTo(world::WorldPoint place) const;
		/// Whether he lacks a tool to work at `place` with: there is none he could get, or `place` is near enough to work at but
		/// not by way of any.
		[[nodiscard]] bool lacksFor(world::WorldPoint place);
		/// Whether the same tools lie at the same places.
		[[nodiscard]] bool sameTools(const ToolWays& other) const;
	};

	/// Answers of AIDecisionSystem::inReach, kept by one who asks every update. Each asker has its own, so that one never changes
	/// what another is told.
	struct ReachMemory {
		struct Answer {
			EntityID		  colonist = kInvalidEntity;
			world::WorldPoint from; ///< where he stood: which side of a thing he would work it from goes by that
			std::uint64_t	  askedAt = 0; ///< on AIDecisionSystem's clock
			bool			  inReach = false;
		};
		std::unordered_map<PlaceKey, std::vector<Answer>> answers;
		uint64_t										  epoch = 0; ///< NavigationSystem::connectivityEpoch they were asked at
	};

	/// The colony's tools as they are when first asked, each member's packs and the storage containers gone through once
	/// however many ask: build one for a poll, a refresh, or an update.
	class ObtainableTools {
	  public:
		/// `reach` is the asker's own, for one who asks every update; with none each way is asked afresh.
		ObtainableTools(World& colonyWorld, const assets::AssetRegistry& assetRegistry, ReachMemory* reach = nullptr)
			: world(colonyWorld),
			  registry(assetRegistry),
			  reachMemory(reach) {}

		/// Whether `colonist`, a member of the colony whose memory this is, holds a tool of `toolType`, in a hand, on the belt,
		/// or in the pack, or could get one: his own or a shared one, lying loose where he himself remembers it, or in a storage
		/// container the colony knows, set up and with room to stand at it, whatever minimum it keeps, and in his reach
		/// (AIDecisionSystem::inReach). One another colonist holds is that colonist's, unless he only carries it as goods or the
		/// player gave it to this one (listGivenTools), and one that belongs to somebody is fetched by nobody else; one of two
		/// hands counts only for whoever holds it. Always so for no tool; never for one with no inventory.
		///
		/// Left out, as they change from one decision to the next: whether another is on his way to a shared one, and whether he
		/// has a hand, belt slot, or pack slot for it.
		[[nodiscard]] bool couldHave(const std::string& toolType, EntityID colonist, const Memory& memory) {
			return waysTo(toolType, colonist, memory).any();
		}
		/// Those ways, worked out once for each colonist and type. While one of his own is about to be set down
		/// (ownToolToBeSetDown), or claimed by one who sets it aside, a shared one is none, one he hauls included: he waits for his.
		[[nodiscard]] const ToolWays& waysTo(const std::string& toolType, EntityID colonist, const Memory& memory);

		/// Whether `colonist` could get what a cut of `definition` takes, and by way of it one of those he remembers, as
		/// AIDecisionSystem::chooseTool chooses: within the limit, and with a way there. Also so when there is none he could get to
		/// with a tool in his hand, so that the tool isn't what is wrong. Left out: whether another is at it, and whether it is ripe.
		[[nodiscard]] bool couldCut(uint32_t definition, EntityID colonist, const Memory& memory);

		/// How `colonist`, a member of the colony whose memory this is, null for one with none, stands to tools of `toolType` by
		/// the claims of the last decisions; Own for no tool. One out of his reach counts, so that the work table can say so; a
		/// shared one while he waits for his own doesn't (waysTo).
		[[nodiscard]] ToolAccess accessOf(const std::string& toolType, EntityID colonist, const Memory* memory);
		/// Whether `colonist`, a member of the colony, has a tool of `toolType` of his own (holdsOwnTool).
		[[nodiscard]] bool hasOwn(const std::string& toolType, EntityID colonist);
		/// Whether `colonist`, who could have a tool of `toolType` (couldHave), carries one or could take one he knows of
		/// (canTakeTool).
		[[nodiscard]] bool hasRoomForOne(const std::string& toolType, EntityID colonist, const Memory& memory);

		/// The tools of `toolType` that `colonist` owns and can't get: not on him, nor about to be set down, and on somebody
		/// or lying where he can't go or where he doesn't know. The ways are asked afresh, whatever reach memory there is.
		[[nodiscard]] std::vector<EntityID> lostTools(const std::string& toolType, EntityID colonist, const Memory& memory);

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

		/// Whether `tool`, his own, is where `key` names as far as he knows: an `item` in a storage container, or loose.
		[[nodiscard]] bool restsAt(EntityID tool, uint32_t item, const PlaceKey& key, EntityID colonist, const Memory& memory);

		struct Asked {
			std::string toolType;
			EntityID	colonist = kInvalidEntity;
			ToolWays	ways;
		};

		World&						 world;
		const assets::AssetRegistry& registry;
		ReachMemory*				 reachMemory = nullptr;
		std::vector<Kind>			 kinds;
		std::deque<Asked>			 asked;
		/// Each colonist's component, by who asked for it (AIDecisionSystem::inReach).
		std::unordered_map<EntityID, std::optional<geometry::nav::ComponentLabel>> standsIn;
		bool						 gathered = false;
	};

} // namespace ecs
