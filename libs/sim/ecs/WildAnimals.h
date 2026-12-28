#pragma once

// Wild animals: the creatures other than the human, placed in herds by their <herd> rows when a chunk first loads, and
// spawned as movers that decide through the same chains, routes, and actions as a colonist. They have no colony, mood,
// or memory model beyond what a route needs. See /docs/technical/colony-orders.md (Animals and hunting).

#include "AnimalKey.h"
#include "EntityID.h"
#include "NeedLevels.h"

#include <assets/Entries.h>
#include <world/Biome.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>
#include <world/globe/GroundKeeper.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace ecs {

	class World;

	/// About how large the pieces are that a chunk is cut into for its herds (WorldGrid::pieces). Each holds at most one herd
	/// of each creature. A <herd chance> is for a square of this side: a piece of another area rolls its share of it, so
	/// there are as many animals to the hectare everywhere.
	inline constexpr double kHerdPieceMeters = 128.0;

	/// The farthest a herd's animals stand from its middle at placement.
	inline constexpr double kHerdSpreadMeters = 5.0;

	/// One animal a chunk's placement puts down.
	struct HerdAnimal {
		/// Its herd by its place among the chunk's, and its own place in the herd, one left out for its ground counted.
		AnimalKey		  key;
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

	/// Every animal `library`'s creatures place in `chunk`: for each creature and each herd piece of the chunk, the
	/// first of its <herd> rows whose biome is the piece middle's rolls its chance, and a herd that comes up puts its
	/// animals within kHerdSpreadMeters of a point in the piece, leaving out any that would stand where it cannot.
	/// The same seed, chunk, creatures and ground give the same animals, to the bit, with every compiler and standard
	/// library. Where they finally stand is not: GameScene snaps a point inside the sim area to the mesh of the moment, so a
	/// spawn point there can differ with mesh timing.
	[[nodiscard]] std::vector<HerdAnimal>
	herdsInChunk(const assets::EntryLibrary& library, world::ChunkCoordinate chunk, uint64_t worldSeed, const HerdGround& ground);

	/// Which chunks put their herds down: each placed chunk once a session, so a chunk that unloads and is placed again
	/// puts down none and an animal lives on whatever its chunk does after.
	class HerdChunks {
	  public:
		/// The chunks `changes` placed that have put down no herds yet, each once, ordered by their keys, so a seed's animals
		/// have the same ids whatever order its chunks were placed in.
		[[nodiscard]] std::vector<world::ChunkCoordinate> fresh(std::span<const world::globe::GroundChange> changes) const;

		/// Count `chunk` as having put its herds down.
		void record(world::ChunkCoordinate chunk) { herded.insert(chunk); }

	  private:
		std::unordered_set<world::ChunkCoordinate> herded;
	};

	/// The wild creatures and their need lists, and the one way an animal is spawned.
	class WildAnimals {
	  public:
		/// Loads every creature of `library` but the human (kHumanDefinition) with its need list. Returns the need list
		/// errors; nothing is kept when there are any.
		std::vector<std::string> load(const assets::EntryLibrary& library);

		/// Whether `creature` names a wild creature this loaded.
		[[nodiscard]] bool isWild(std::string_view creature) const;

		/// Puts the animal `key` names, of `creature`, at `point`; kInvalidEntity when that is no wild creature, or the animal
		/// is simulated already. One that belongs to no herd takes LiveAnimals::nextLooseKey.
		EntityID spawn(World& world, const AnimalKey& key, std::string_view creature, world::WorldPoint point) const;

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
