#pragma once

#include "Budgets.h"
#include "Play.h"

#include <globe/PatchableMesh.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// What goes into the detailed ground when, by NavFeed's rules and a budget, for any variant to use. It stands in for NavFeed,
// which doesn't say which ask came in when, and it knows the recorded country instead of a ChunkLoader. The two are held to
// the same edits by Checks.h's compareWithNavFeed.
//
// Each `gather` gives a batch with a token, and any number of them may be out at once: for patches of several areas side by
// side, or for a version begun while the last one is still being made. `landed` takes the token back, in any order that keeps
// a batch behind those it rests on.

namespace prototype {

	enum class AskKind : std::uint8_t { Ground, Structure, ChunkIn, ChunkOut };

	// Something asked that can now be read in the mesh, or was found to be there already. A ground nobody needs any more has
	// `isDropped`.
	struct Landing {
		AskKind		  kind = AskKind::Ground;
		std::uint32_t id = 0; // of the ask, and for a chunk its index in the country
		bool		  isDropped = false;
	};

	using OutlineId = std::uint32_t; // an outline or a door, once and never again
	using Token = std::uint32_t;

	// One change to the detailed ground, in the queue's own ids. What it points at lives as long as the play and the country.
	struct Batch {
		struct Add {
			OutlineId						   id = 0;
			const geometry::globe::NavOutline* outline = nullptr;
		};
		struct DoorAdd {
			OutlineId						   id = 0;
			const geometry::globe::DoorPortal* door = nullptr;
		};

		Token token = 0; // 0 for an empty one, which isn't to be landed

		// The batches still out that this one takes for granted: a tree on its ground that another brings, or a wall it takes
		// out again. It has to land after them, or with them.
		std::vector<Token> restsOn;

		std::vector<Add>		   adds;
		std::vector<OutlineId>	   removes;
		std::vector<DoorAdd>	   doorAdds;
		std::vector<OutlineId>	   doorRemoves;
		std::vector<std::uint32_t> grounds;
		std::vector<std::uint32_t> structures;
		Counted					   counted;

		// Those found to be detailed ground already, and those left behind by who asked. They aren't in the batch, and are done
		// with now.
		std::vector<Landing> done;

		bool isEmpty() const { return adds.empty() && removes.empty() && doorAdds.empty() && doorRemoves.empty() && structures.empty(); }
	};

	struct GatherArgs {
		static constexpr std::int64_t kAll = std::numeric_limits<std::int64_t>::max();

		std::int64_t grounds = kAll;
		std::int64_t solids = kAll;
		std::int64_t removals = kAll;
		// Ground that can wait does (NavFeedBudget::holdGrounds). For a mesh whose searches start again when ground lands.
		bool holdGrounds = false;

		// Whether an ask's disc is detailed ground already, in the newest state the caller can read. `coverVersion` changes
		// whenever that may have, and each waiting ask is tried once for each.
		std::function<bool(const GroundAsk&)> isCovered;
		std::uint64_t						  coverVersion = 0;

		// Whether what is at a place may go in this batch, for a variant that changes areas side by side: the middle of an ask's
		// ground or of a building, or where a felled tree stood. Anything, without it. What is left is for another batch.
		std::function<bool(const geometry::globe::Place&)> mayTake;
	};

	class AskQueue {
	  public:
		AskQueue(const CountryMap& map, const Play& play);

		// Asks for all of it. Chunks of sparse ground aren't this one's.
		void ask(const Requests& requests);
		void askBefore(std::uint32_t ground); // of long ago, never held back

		Batch gather(const GatherArgs& args);
		// What that brought in. Throws for one that rests on a batch still out.
		std::vector<Landing> landed(Token token);
		std::size_t			 batchesOut() const { return flights.size(); }

		// Chunk water, for a mesh with both kinds of ground. Detailed ground keeps what it needs for good; sparse ground only asks
		// for it. On a batch that was empty they give it a token.
		void addSparseWater(std::int32_t chunk, Batch& batch);
		void dropSparseWater(std::int32_t chunk, Batch& batch);

		bool isComing(const geometry::globe::Place& place) const; // detailed ground there
		bool hasWork() const { return !waiting.empty() || !felled.empty() || !structuresAsked.empty(); }

		// All the walls and openings there are or will be in this play, for whoever knows them all. Those to come do no harm in a
		// belief, and a search asked for before a wall is up doesn't walk through it.
		const std::unordered_set<std::uint64_t>& walls() const { return wallTags; }
		const std::unordered_set<std::uint64_t>& openings() const { return openingTags; }

		// The ground asks that are in the mesh as outlines of their own.
		const std::vector<std::uint32_t>& groundsIn() const { return in; }

		// Whether those cover this one, worked out from their rings: for a mesh that can't tell them from an active chunk's
		// ground. Slower than asking a mesh that can, so its time is no part of a comparison.
		bool isCoveredByGrounds(const GroundAsk& ask) const;

		// Every outline and door it has in the mesh, chunk water included. Not while batches are out.
		void appendAllIn(geometry::globe::PatchEdits& edits) const;

		// How often `isCovered` was asked, and how long that took on the caller's thread. The game does the same.
		struct CoverTests {
			std::int64_t count = 0;
			double		 seconds = 0.0;
		};
		const CoverTests& coverTests() const { return tests; }

	  private:
		struct Waiting {
			std::uint32_t ground;
			std::uint64_t comparedWith; // the version it was last found not to be ground in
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
			std::vector<OutlineId> rings;
			bool				   forDetailed = false;
			bool				   forSparse = false;
		};
		struct Hut {
			std::int32_t		   stage = -1;
			std::vector<OutlineId> rings;
			std::vector<OutlineId> doors;
		};
		// A batch that is out.
		struct Flight {
			std::vector<OutlineId>	   ids;
			std::vector<std::uint32_t> grounds;
			std::vector<std::uint32_t> structures;
			std::vector<Token>		   restsOn;
		};
		using Obstacle = const nav::globe::Obstacle*;

		void	  noteServed(const GroundAsk& ask);
		bool	  isStranded(const GroundAsk& ask) const;
		bool	  serve(const GroundAsk& ask, std::int64_t& solidBudget, Batch& batch);
		void	  gatherStructures(const GatherArgs& args, Batch& batch);
		void	  addWater(std::int32_t chunk, Batch& batch);
		OutlineId add(const geometry::globe::NavOutline& outline, Batch& batch);
		void	  remove(OutlineId id, Batch& batch);
		void	  restOn(OutlineId id, Batch& batch) const;
		void	  open(Batch& batch); // gives it its token
		void	  close(const Batch& batch);

		const CountryMap& map;
		const Play&		  play;

		std::vector<Mover>		   movers;
		std::set<std::int32_t>	   heldByColonists; // chunks
		std::deque<Waiting>		   waiting;
		std::vector<std::uint32_t> structuresAsked;
		std::vector<Obstacle>	   felled; // still in the mesh

		OutlineId							nextId = 1;
		Token								nextToken = 1;
		std::map<Token, Flight>				flights;
		std::unordered_map<OutlineId, Token> flying; // which batch brings each

		std::unordered_map<Obstacle, OutlineId> obstacles;
		std::unordered_set<Obstacle>			gone; // for good
		std::map<std::int32_t, Water>			water;
		std::vector<Hut>						huts;
		std::unordered_set<std::uint64_t>		wallTags;
		std::unordered_set<std::uint64_t>		openingTags;
		std::vector<std::uint32_t>				in;
		CoverTests								tests;
	};

	// The ids of one mesh for the queue's.
	class RingBook {
	  public:
		// Puts a batch at the end of an empty `edits`.
		void appendEdits(const Batch& batch, geometry::globe::PatchEdits& edits);
		// Of the patch that held it. What else it added comes after the batch's. Throws if the mesh refused any.
		void landed(const Batch& batch, const geometry::globe::PatchReport& report);

	  private:
		std::unordered_map<OutlineId, geometry::nav::RingId> rings;
		std::unordered_map<OutlineId, geometry::nav::DoorId> doors;
	};

} // namespace prototype
