#pragma once

// What one colonist's look has to ask about: the plants and shore points near him that he doesn't know, and the things he
// remembers that may be gone (docs/technical/vision-architecture.md, D4). What he comes to know follows from his memory and
// the ground alone, but where the list was gathered decides when he next counts as near what he knows, and so what goes
// first at the cap: a save has to keep it.

#include "../PlaceKey.h"
#include "../SightCounts.h"

#include <assets/placement/PlacementExecutor.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace assets {
	class SpatialIndex;
}

namespace world::globe {
	class GroundKeeper;
}

namespace ecs {

	struct KnownWorldEntity;
	struct Memory;

	class LookList {
	  public:
		struct Chunk {
			world::ChunkCoordinate coordinate;
			std::uint64_t		   groundVersion = 0; // 0 while the simulation has no ground there
			std::uint64_t		   indexVersion = 0;  // SpatialIndex::membershipVersion, 0 while its things aren't placed
			/// What is placed there; null while nothing is, and good while indexVersion is its version.
			const assets::SpatialIndex* index = nullptr;
		};

		/// A plant or a rock he doesn't know, and could.
		struct Plant {
			world::WorldPoint point;
			glm::dvec2		  metersFromMiddle{0.0}; // of its chunk
			std::size_t		  chunk = 0;			 // in chunks()
			std::uint32_t	  defNameId = 0;
			std::uint16_t	  capabilityMask = 0;
		};

		/// A thing he remembers as near as the list reaches that no placed one is known to answer for: a pile, furniture, or a
		/// plant since removed.
		struct Unplaced {
			world::WorldPoint	   point;
			world::ChunkCoordinate chunk;
		};

		struct Look {
			const assets::PlacementExecutor*  placement = nullptr;
			const world::globe::GroundKeeper* ground = nullptr;
			std::uint32_t					  shoreDefNameId = 0;
			world::WorldPoint				  center;
			float							  radiusMeters = 0.0F;
			/// How far he may go before the plants and shore points are gathered again.
			float stepMeters = 0.0F;
			/// The shore is a kind of thing new to him, so a point he remembers teaches him too.
			bool learnsShore = false;
		};

		/// Makes it answer for `look`, by the ground and his memory as they are now.
		void refresh(const Look& look, Memory& memory, SightClock& clock);

		/// `removed`, whose key is `key`, has left its chunk's index. To be told of every removal between two looks.
		void takeRemoval(const assets::PlacementExecutor::RemovedEntity& removed, const PlaceKey& key, const Memory& memory);

		/// Those near him in the order of the chunks' names, and in a chunk in its index's order.
		[[nodiscard]] const std::vector<Chunk>& chunks() const { return nearChunks; }
		[[nodiscard]] const Chunk*				chunkAt(world::ChunkCoordinate coordinate) const;

		/// In the order a look takes them in, which it takes out of here as he comes to know them.
		std::vector<Plant>			   plants;
		std::vector<world::WorldPoint> shorePoints;

		[[nodiscard]] const std::unordered_map<PlaceKey, Unplaced>& unplaced() const { return notPlaced; }

		/// Moves when it is gathered again or a removal touches it.
		[[nodiscard]] std::uint64_t changes() const { return changeCount; }

	  private:
		[[nodiscard]] static Chunk chunkNow(const Look& look, world::ChunkCoordinate coordinate);
		/// Whether the chunks near him are as they were.
		[[nodiscard]] bool isGroundTheSame(const Look& look) const;
		/// Takes in what he has come to know and forgotten since the last look. False when he has forgotten something the list
		/// would have to hold again, or his memory can't say what changed.
		[[nodiscard]] bool takeMemoryChanges(const Look& look, const Memory& memory);
		void gather(const Look& look, Memory& memory, SightClock& clock);
		/// Whether a thing with that key, which stands at `point` or in the same cell, is placed in `chunk`.
		[[nodiscard]] static bool isPlaced(const PlaceKey& key, const world::WorldPoint& point, const Chunk& chunk);

		std::vector<Chunk>					   nearChunks;
		std::unordered_map<PlaceKey, Unplaced> notPlaced;
		world::WorldPoint					   gatheredFrom;
		float								   reach = 0.0F; // everything as near to gatheredFrom is held
		bool								   holdsKnownShore = false;
		bool								   isGathered = false;
		std::uint64_t						   memoryRead = 0; // Memory::worldEntityChanges
		std::uint64_t						   changeCount = 0;
	};

} // namespace ecs
