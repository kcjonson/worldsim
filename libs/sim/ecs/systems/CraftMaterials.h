#pragma once

// Which one material a craft with a choice of them ("4 of any cloth") is made of. The goal system and the crafting
// dialog read the same answer, so what the player is told is short is what the station waits on. See
// /docs/technical/crafting-provisioning-architecture.md (Recipes with a choice of material).

#include "ColonyHarvest.h"

#include "../ClaimIndex.h"
#include "../EntityID.h"

#include <queries/QueryEvaluator.h>

#include <cstdint>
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
		/// can cut it, or what the colony has of it covers what is lacking and what every other craft made of it, and every
		/// building site that takes it, still waits for. A storage container's minimum may be used up. What a crafting station
		/// holds is that station's.
		[[nodiscard]] bool enough(EntityID station, const assets::RecipeDef& recipe, uint32_t item);

		/// Whether there would be enough with a way to all of it: what is short is only out of reach, for now.
		[[nodiscard]] bool enoughOnceReached(EntityID station, const assets::RecipeDef& recipe, uint32_t item);

		[[nodiscard]] const ClaimIndex& claims() const { return claimIndex; }

	  private:
		/// Shared units of `item` in the piles and storage containers some member knows, and in the members' hands and packs,
		/// one laid by to sleep included, less those somebody is on his way for by their ids.
		struct Units {
			uint32_t reached = 0;	  ///< some member can get to them, as far as is known (AIDecisionSystem::someoneCanFetch)
			uint32_t outOfReach = 0;
		};
		[[nodiscard]] const Units& units(uint32_t item);
		/// Units of `item` the other crafts settled on it, or that take nothing else, and the building sites still lack.
		[[nodiscard]] uint32_t promisedElsewhere(EntityID station, uint32_t item) const;

		World&														world;
		ClaimIndex													claimIndex;
		std::optional<ColonyHarvest>								harvest;
		std::optional<std::vector<queries::KnownStorageContainer>> stores;
		std::unordered_map<uint32_t, Units>							unitsOf;
	};

	/// `item` is on its way to `station` or has reached it: a unit that hadn't settled, and may settle on it, is made of it
	/// from here on, and no other station's unit may settle on it until the goal system next finds there is enough for both.
	void settleMaterial(World& world, EntityID station, uint32_t item);

} // namespace ecs
