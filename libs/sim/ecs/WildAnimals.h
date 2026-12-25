#pragma once

// Wild animals: the creatures other than the human, spawned as movers that decide through the same chains, routes, and
// actions as a colonist. They have no colony, mood, or memory model beyond what a route needs. See
// /docs/technical/colony-orders.md (Animals and hunting).

#include "EntityID.h"
#include "NeedLevels.h"

#include <assets/Entries.h>
#include <world/coordinates/WorldPoint.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {

	class World;

	/// The wild creatures and their need lists, and the one way an animal is spawned.
	class WildAnimals {
	  public:
		/// Loads every creature of `library` but the human (kHumanDefinition) with its need list. Returns the need list
		/// errors; nothing is kept when there are any.
		std::vector<std::string> load(const assets::EntryLibrary& library);

		/// Whether `creature` names a wild creature this loaded.
		[[nodiscard]] bool isWild(std::string_view creature) const;

		/// Spawns one animal of `creature` standing at `point`; kInvalidEntity when it is no wild creature.
		EntityID spawn(World& world, std::string_view creature, world::WorldPoint point) const;

	  private:
		struct Species {
			std::string name;
			NeedLevels	needs;
			std::optional<float> walkSpeed;
			std::optional<float> sightRadius;
		};
		std::vector<Species> species;
	};

} // namespace ecs
