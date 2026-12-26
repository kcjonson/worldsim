#pragma once

// Which one material a craft with a choice of them ("4 of any cloth") is made of. The goal system and the crafting
// dialog read the same answer, so what the player is told is short is what the station waits on. See
// /docs/technical/crafting-provisioning-architecture.md (Recipes with a choice of material).

#include "ColonyHarvest.h"

#include "../ClaimIndex.h"
#include "../EntityID.h"
#include "../PlaceKey.h"

#include <world/coordinates/WorldPoint.h>

#include <queries/QueryEvaluator.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <unordered_map>
#include <vector>

namespace assets {
	struct RecipeDef;
}

namespace ecs {

	class World;

	/// How much of each material the colony has and what is promised of it, as one poll or refresh finds it. Each part is
	/// read when first asked about, so a colony whose recipes offer no choice pays for the claims alone.
	class CraftMaterials {
	  public:
		explicit CraftMaterials(World& ecsWorld);

		/// Whether the next unit of `recipe` at `station` could be finished in `item`: the station lacks none, a colonist
		/// can cut it, or those who can get to the station can bring what is lacking and leave every other craft made of it, and
		/// every building site that takes it, as much of what it waits for as it could be brought anyway. A storage
		/// container's minimum may be used up. What a crafting station holds is that station's.
		[[nodiscard]] bool enough(EntityID station, const assets::RecipeDef& recipe, uint32_t item);

		/// Whether there would be enough with a way to all of it, for the others too, and with what stations put out found:
		/// what is short is only out of reach, for now.
		[[nodiscard]] bool enoughOnceReached(EntityID station, const assets::RecipeDef& recipe, uint32_t item);

		/// `quantity` units of `item` are about to leave a station for the ground by it, or storage there: a station read later
		/// in the same poll waits for them to be found.
		void puttingOut(uint32_t item, uint32_t quantity);

		[[nodiscard]] const ClaimIndex& claims() const { return claimIndex; }

	  private:
		/// Shared units in one place, less those somebody is on his way for by their ids: a pile or a storage container some
		/// member knows, or a member's hands and pack, one laid by to sleep included; or those a station put out that nobody has
		/// seen.
		struct Goods {
			uint32_t		  quantity = 0;
			PlaceKey		  key;
			world::WorldPoint at;
			bool			  everyoneKnows = false; ///< a storage container's; a pile each has to know himself
			EntityID		  carrier = kInvalidEntity;
			bool			  noWay = false; ///< in a pack its carrier laid by and has no way to, or seen by nobody
		};

		/// A pack laid by to sleep (laidByPacks).
		struct Pack {
			EntityID colonist = kInvalidEntity;
			EntityID pack = kInvalidEntity;
			bool	 noWay = false;
		};

		/// Units still lacking at the destinations that can be brought the same goods.
		struct Promise {
			const std::vector<bool>* reaches = nullptr; ///< by index in goodsOf
			uint32_t				 units = 0;
		};

		/// Those who can get to a destination (AIDecisionSystem::listWhoCanSupply). Stations with the same ones share it, so
		/// a colony on one ground counts an item once however many it has.
		struct Crew {
			std::vector<EntityID>							members; // by id
			std::unordered_map<uint32_t, std::vector<bool>> reachedOf;
		};

		[[nodiscard]] std::vector<Goods>& goods(uint32_t item);
		[[nodiscard]] Crew&				  crew(EntityID destination, world::WorldPoint at);
		/// Which of the goods, by index in goodsOf, one of the destination's crew has or can get to, as far as is known.
		[[nodiscard]] const std::vector<bool>& reached(EntityID destination, world::WorldPoint at, uint32_t item);
		/// What the other crafts settled on `item`, or that take nothing else, and the building sites still lack.
		[[nodiscard]] std::vector<Promise> promisedElsewhere(EntityID station, uint32_t item);
		/// Whether `station` can have `lacking` units with the others getting as much as they could without it. `onceReached`:
		/// with a way to everything for it, and for each other to what it has none to.
		[[nodiscard]] bool leftFor(EntityID station, uint32_t item, uint32_t lacking, bool onceReached);

		World&														world;
		ClaimIndex													claimIndex;
		std::optional<ColonyHarvest>								harvest;
		std::optional<std::vector<queries::KnownStorageContainer>> stores;
		std::optional<std::vector<Pack>>							packs;
		std::unordered_map<uint32_t, std::vector<Goods>>			goodsOf;
		std::deque<Crew>											crews; // a reference to one outlives the next's arrival
		std::unordered_map<EntityID, std::size_t>					crewOf;
	};

	/// `item` is on its way to `station` or has reached it: a unit that hadn't settled, and may settle on it, is made of it
	/// from here on, and no other station's unit may settle on it until the goal system next finds there is enough for both.
	void settleMaterial(World& world, EntityID station, uint32_t item);

} // namespace ecs
