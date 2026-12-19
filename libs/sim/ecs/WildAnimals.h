#pragma once

// Wild animals: the creatures other than the human, placed in herds by their <herd> rows when a chunk first loads, and
// spawned as movers that decide through the same chains, routes, and actions as a colonist. They have no colony, mood,
// or memory model beyond what a route needs. See /docs/technical/colony-orders.md (Animals and hunting).

#include "EntityID.h"
#include "NeedLevels.h"

#include <assets/Entries.h>
#include <world/Biome.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {

	class World;

	/// The side of a herd square: each holds at most one herd of each creature, rolled by its <herd chance>.
	inline constexpr double kHerdSquareMeters = 128.0;

	/// The farthest a herd's animals stand from its middle at placement.
	inline constexpr double kHerdSpreadMeters = 5.0;

	/// How far from a new colony's landing its landing herd stands: inside the first view of the crew.
	inline constexpr double kLandingHerdMeters = 16.0;

	/// What an animal sees by: enough for the walls in reach of a wander, and a small mesh around it.
	inline constexpr float kWildSightMeters = 12.0F;

	/// How fast an animal walks, in metres a second.
	inline constexpr float kWildWalkSpeed = 1.4F;

	/// One animal a chunk's placement puts down.
	struct HerdAnimal {
		std::string		  creature;
		world::WorldPoint point;
	};

	/// The ground of a loaded chunk, as placement asks about it.
	struct HerdGround {
		/// The biome at a point of the chunk.
		std::function<world::Biome(world::WorldPoint)> biomeAt;
		/// Whether an animal can stand at a point of the chunk (not in water).
		std::function<bool(world::WorldPoint)> standable;
	};

	/// Every animal `library`'s creatures place in `chunk`: for each creature and each herd square of the chunk, the
	/// first of its <herd> rows whose biome is the square middle's rolls its chance, and a herd that comes up puts its
	/// animals within kHerdSpreadMeters of a point in the square, leaving out any that would stand where it cannot.
	/// The same seed and chunk give the same animals on every machine.
	[[nodiscard]] std::vector<HerdAnimal>
	herdsInChunk(const assets::EntryLibrary& library, world::ChunkCoordinate chunk, uint64_t worldSeed, const HerdGround& ground);

	/// The herd a new colony lands in sight of, so every start has animals to watch: of the first creature with a
	/// <herd> row for the biome at `origin`, that row's most animals within kHerdSpreadMeters of a point
	/// kLandingHerdMeters from `origin`, the bearing drawn from the seed. None when no creature lives in that biome.
	[[nodiscard]] std::vector<HerdAnimal>
	landingHerd(const assets::EntryLibrary& library, world::WorldPoint origin, uint64_t worldSeed, const HerdGround& ground);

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
		};
		std::vector<Species> species;
	};

} // namespace ecs
