#pragma once

// The one way colony work asks for goods. A destination that needs items (a crafting station, a construction site) names
// them, and the goals that bring them are opened, kept, and closed here, so whatever counts as a source serves every
// destination alike. See /docs/technical/crafting-provisioning-architecture.md (Provisioning model).

#include "ColonyHarvest.h"

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_set>

namespace ecs {

	class World;

	/// Keeps the goals that supply destinations, against what the colony knows as one poll of a goal system finds it: worked
	/// out at the first item found wanting, so a poll with nothing to supply reads no memory.
	class ColonySupply {
	  public:
		explicit ColonySupply(World& ecsWorld)
			: world(ecsWorld) {}

		/// Keeps one child goal of root goal `rootGoalId` per way of getting each of `items` its destination still needs, and
		/// closes every other one it had: a Haul while the item is known in stock (loose or stored, collectColonyStock), a
		/// Harvest while a harvestable yielding it is known, both when both are, so a regrowing bush never hides known stock,
		/// and with neither a Haul that waits NoSource. A goal only marks that a way is open; how much more to bring is the
		/// root's remaining need net of in-flight, so it stays as it is trip after trip. For a destination with nowhere to
		/// stand (rotatable-placed-items 12) every goal is NowhereToStand. Returns whether every one of `items` is in.
		bool keepGoals(uint64_t rootGoalId, std::span<const uint32_t> items);

	  private:
		World&										world;
		std::optional<std::unordered_set<uint32_t>> stock;
		std::optional<ColonyHarvest>				harvest;
	};

	/// Holds the goals that supply root goal `rootGoalId` (Blocked), until ColonySupply::keepGoals next opens them.
	void holdSupplyGoals(uint64_t rootGoalId);

} // namespace ecs
