#pragma once

#include "Play.h"

#include <globe/PatchableMesh.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

// What goes into the detailed ground at a tick, by NavFeed's rules and its budget, for any variant to use. It stands in for
// NavFeed, which doesn't say which ask came in when, and it knows the recorded country instead of a ChunkLoader. The two are
// held to the same edits by Checks.h's compareWithNavFeed.

namespace prototype {

	enum class AskKind : std::uint8_t { Ground, Structure, ChunkIn, ChunkOut };

	// Something asked that is now in the mesh, or was found to be there already.
	struct Landing {
		AskKind		  kind = AskKind::Ground;
		std::uint32_t id = 0; // of the ask, and for a chunk its index in the country
	};

	struct AskBudget {
		std::size_t grounds = 1;
		std::size_t obstacles = 32;
		std::size_t removals = 128;
		bool		holdGrounds = false;

		static AskBudget unlimited() { return {.grounds = SIZE_MAX, .obstacles = SIZE_MAX, .removals = SIZE_MAX}; }
	};

	class AskQueue {
	  public:
		AskQueue(const CountryMap& map, const Play& play);

		// Asks for all of it. Chunks aren't this one's.
		void ask(const TickRequests& requests);
		void askBefore(std::uint32_t ground); // of long ago, never held back

		// `detailed` answers what is detailed ground already: a mesh with nothing else for ground.
		geometry::globe::PatchEdits gather(const geometry::globe::PatchableMesh& detailed, const AskBudget& budget);
		// Ids for the outlines gathered, in order, and what that brought in. Those found to be in already come too.
		std::vector<Landing> landed(const geometry::globe::PatchReport& report);

		// The asks whose discs the last `gather` put in.
		const std::vector<std::uint32_t>& groundsGathered() const { return coming; }
		std::size_t						  obstaclesGathered() const { return obstaclesComing; }

		// Chunk water. Detailed ground keeps what it needs for good; sparse ground only asks for it.
		void addSparseWater(std::int32_t chunk, geometry::globe::PatchEdits& edits);
		void dropSparseWater(std::int32_t chunk, geometry::globe::PatchEdits& edits);

		bool isComing(const geometry::globe::Place& place) const; // ground there
		bool hasWork() const { return !waiting.empty() || !felled.empty() || !structuresAsked.empty() || !covered.empty(); }

		// All the walls and openings there are, for whoever knows them all.
		const std::unordered_set<std::uint64_t>& walls() const { return wallTags; }
		const std::unordered_set<std::uint64_t>& openings() const { return openingTags; }

		// The ground asks that are in the mesh as outlines of their own.
		const std::vector<std::uint32_t>& groundsIn() const { return in; }

		// Every outline and door it has in the mesh now, chunk water included.
		void appendAllIn(geometry::globe::PatchEdits& edits) const;

	  private:
		struct Waiting {
			std::uint32_t ground;
			std::uint64_t comparedWith = 0; // the mesh's epoch when it was last found not to be ground already
		};
		struct Mover {
			std::uint32_t asked = 0;
			bool		  isUrgent = true;
			struct Served {
				geometry::globe::Place centre{0, 0, 0};
				std::uint32_t		   number = 0;
			};
			std::optional<Served> served;
		};
		struct Water {
			std::vector<geometry::nav::RingId> rings;
			bool							   forDetailed = false;
			bool							   forSparse = false;
		};
		struct Hut {
			std::int32_t					   stage = -1;
			std::vector<geometry::nav::RingId> rings;
			std::vector<geometry::nav::DoorId> doors;
		};
		struct HutWall {
			std::int32_t hut;
			std::size_t	 index;
		};
		using Obstacle = const nav::globe::Obstacle*;

		void noteServed(const GroundAsk& ask);
		bool serve(const GroundAsk& ask, std::size_t& obstacleBudget, geometry::globe::PatchEdits& edits);
		void gatherStructures(geometry::globe::PatchEdits& edits);
		void addWater(std::int32_t chunk, geometry::globe::PatchEdits& edits);

		const CountryMap& map;
		const Play&		  play;

		std::vector<Mover>		   movers;
		std::deque<Waiting>		   waiting;
		std::vector<std::uint32_t> structuresAsked;
		std::vector<Obstacle>	   felled; // still in the mesh

		std::unordered_map<Obstacle, geometry::nav::RingId> obstacles;
		std::unordered_set<Obstacle>						gone; // for good
		std::map<std::int32_t, Water>						water;
		std::vector<Hut>									huts;
		std::unordered_set<std::uint64_t>					wallTags;
		std::unordered_set<std::uint64_t>					openingTags;

		// What each outline of the gathered patch is, until it has landed.
		std::vector<std::variant<Obstacle, std::int32_t, std::uint32_t, HutWall>> outlines; // solid, water, ground, wall
		std::vector<HutWall>			doors;
		std::vector<std::uint32_t>		coming;
		std::vector<std::uint32_t>		structuresComing;
		std::size_t						obstaclesComing = 0;
		std::vector<std::uint32_t>		covered;
		std::vector<std::uint32_t>		in;
	};

} // namespace prototype
