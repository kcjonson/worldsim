#pragma once

#include "ChunkGround.h"
#include "ChunksNear.h"
#include "GroundChunks.h"

#include "world/chunk/ChunkJobs.h"
#include "world/chunk/HoldKind.h"

#include <globe/Place.h>

#include <glm/vec2.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

// Keeps the ground made round whoever asks for it (docs/technical/world-coordinates.md section 9).
//
// Everyone who needs ground has a hold: movers, buildings, and the camera alike. It is asked for by place, and which chunks
// that takes is the loader's affair. A chunk is made while anything holds it, on workers, and dropped when nothing does.
// All of this is called from one thread, and made chunks are handed over in `update`, on that thread.

namespace world::globe {

	// Ground round an outline: a place, the two ends of a line, or the corners of a shape, as chunksNear takes it.
	struct GroundAsk {
		HoldKind							kind = HoldKind::Mover;
		std::vector<geometry::globe::Place> outline;

		// Everything within `takeMeters` is held, and a chunk already held stays so until it is `keepMeters` away. The room
		// between is what lets a mover pace a border without a chunk being made again and again.
		double takeMeters = 0.0;
		double keepMeters = 0.0;

		// How fast the outline moves over the ground, x east and y south at its middle. The ground it gets to in kSecondsAhead
		// is held as well. One that stops keeps of that what is within `keepMeters`. One that has just turned round, and has
		// gone no further since than in kSecondsSwaying, keeps all it had ahead before, so one that sways back and forth has
		// nothing made again.
		glm::dvec2				metersPerSecond{0.0};
		static constexpr double kSecondsAhead = 2.0;
		static constexpr double kSecondsSwaying = 1.0;

		// Which of those chunks it wants, or all of them when empty. Each `move` asks again about the ones that were turned
		// down, and takes one the moment it is wanted.
		std::function<bool(ChunkName)> wants;

		// Holds the neighbours of the ones it takes too, however far those reach and whether it wants them or not.
		bool withNeighbours = false;

		// None of it shows yet, so it goes after what a view shows, and by how far it is from `rankMeters` on.
		bool   canWait = false;
		double rankMeters = 0.0;
	};

	class ChunkLoader {
	  public:
		using HoldId = std::int32_t;

		// Called on several workers at once. What it makes can be more than a ChunkGround, and `ground` hands out the same.
		using MakeGround = std::function<std::shared_ptr<const ChunkGround>(ChunkName)>;

		ChunkLoader(std::shared_ptr<const GroundChunks> chunks, MakeGround make, std::size_t workers = ChunkJobs::defaultWorkerCount());

		template <std::invocable<ChunkName> Make>
			requires std::same_as<std::invoke_result_t<Make, ChunkName>, ChunkGround>
		ChunkLoader(std::shared_ptr<const GroundChunks> chunks, Make make, std::size_t workers = ChunkJobs::defaultWorkerCount())
			: ChunkLoader(
				  std::move(chunks),
				  MakeGround([make = std::move(make)](ChunkName name) { return std::make_shared<const ChunkGround>(make(name)); }),
				  workers
			  ) {}

		const GroundChunks& chunks() const { return *allChunks; }

		HoldId hold(GroundAsk ask);
		// Takes the ground at the new place before it gives up any at the old. Cheap to call each tick.
		void move(HoldId id, GroundAsk ask);
		void release(HoldId id);

		// What these chunks are made of has changed: they are made again, by what `make` finds from now on, and one that failed
		// for good is tried afresh. Those that aren't held are left out.
		//
		// What `ground` has of two neighbours always fits. So a chunk made again waits for each neighbour that still has old
		// ground to be replaced, and through it for that one's own: all that hang together change in one update. New ground
		// waits for such neighbours too. Nothing waits for a chunk further off. One that can't be made keeps its old ground, and
		// is waited for until it has failed for good.
		void remake(std::span<const ChunkName> names);

		// What happened since the last update, the dropped ones first.
		struct News {
			std::vector<ChunkName> dropped; // of those that were made
			std::vector<ChunkName> made;
			std::vector<ChunkName> remade;
			std::vector<ChunkName> failed;	 // for good: tried kAttempts times
			std::vector<ChunkName> regarded; // made ones that a kind of holder took or gave up, some more than once
		};
		// Once a frame: takes in what the workers finished and gives them more. What a view shows, and all that anything else
		// asks for, goes before what is round a view or ahead of it. Then the nearest goes first: inside an outline to its
		// middle, and outside to the outline. One that waits moves up, but what is only ahead of a view never passes what is
		// in one.
		News update();

		// Waits until everything held is made or has failed for good. The next update tells of it.
		void finish();

		// Null until it is made.
		std::shared_ptr<const ChunkGround> ground(ChunkName name) const;

		// Of the ground it has, and 0 without any. No two grounds this loader made have the same.
		std::uint64_t version(ChunkName name) const;

		bool isHeldBy(ChunkName name, HoldKind kind) const;
		bool isHeldByOtherThan(ChunkName name, HoldKind kind) const;

		// Ground that nobody reads any more, for a worker to free.
		void free(std::vector<std::shared_ptr<const ChunkGround>> grounds);

		// chunksNear, with the borders that the holds' own searches keep.
		std::vector<ChunkNear> near(std::span<const geometry::globe::Place> outline, double meters, const GroundAhead& ahead = {}) const {
			return chunksNear(borders, outline, meters, ahead);
		}

		// Round all of a chunk's ground.
		geometry::globe::SpaceBox boxOf(ChunkName name) const { return ChunkBorders::Reading(borders).of(name).box; }

		// The chunks with ground inside an outline that aren't made, whether anyone asked for them or not, the nearest to its
		// middle first.
		std::vector<ChunkName> unmadeIn(std::span<const geometry::globe::Place> outline) const;

		// A chunk whose making throws is tried again after 30 updates and then 60. After that it stays unmade until nobody
		// holds it. Each one that failed and is still held is here with what it last threw, those to be tried again too.
		static constexpr int					kAttempts = 3;
		static constexpr int					updatesToNextTry(int attempts) { return 30 << (attempts - 1); }
		const std::map<ChunkName, std::string>& failures() const { return failed; }

		std::size_t	 heldCount() const { return records.size() - orphans; }
		std::size_t	 madeCount() const { return madeNow; }
		std::size_t	 unmadeCount() const { return unmade.size(); } // or being made again, but for those that failed for good
		std::size_t	 bytesHeld() const;							   // by the ground of the made ones
		std::int64_t totalMade() const { return madeEver; }

		// What finding the holds' chunks has taken so far.
		std::int64_t looksSoFar() const { return looks; }
		std::int64_t bordersWorkedOut() const { return borders.workedOut(); }

		// The workers, for what else a chunk needs made.
		ChunkJobs& jobs() { return workers; }

	  private:
		struct Hold {
			GroundAsk							  ask;		  // as it was when its chunks were last looked for
			std::optional<geometry::globe::Place> turnedAt;	  // its first corner, when it last set off another way
			std::vector<ChunkName>				  chunks;	  // sorted
			std::vector<ChunkName>				  passedOver; // near enough, and not wanted
		};

		struct Holder {
			HoldId	 id = 0;
			HoldKind kind = HoldKind::Mover;
			bool	 canWait = false; // round a view or ahead of it, and not in it
			double	 rank = 0.0;	  // the lowest goes first
		};

		struct Record {
			std::vector<Holder>							 holders; // empty only while a job nobody wants runs to its end
			std::shared_ptr<const ChunkGround>			 ground;
			std::uint64_t								 version = 0;
			std::shared_ptr<const ChunkGround>			 next; // made, and waiting for its neighbours
			ChunkJob<std::shared_ptr<const ChunkGround>> job;
			bool										 isStale = false; // what the job makes is no good any more
			int											 attempts = 0;
			int											 updatesToWait = 0; // before the next try
			std::int64_t								 updatesWaited = 0; // in line
		};

		void lookAgain(HoldId id);
		void addNeighbours(Hold& hold, std::vector<ChunkNear>& near, double take);
		void giveUp(ChunkName name, HoldId id);
		void forget(std::map<ChunkName, Record>::iterator record);
		void takeFinished();
		void takeJob(ChunkName name, Record& record);
		void handOver();
		void startMore();

		std::shared_ptr<const GroundChunks> allChunks;
		MakeGround							make;
		mutable ChunkBorders				borders; // what a search of any kind has worked out
		std::int64_t						looks = 0;

		std::vector<std::optional<Hold>> holds; // by id
		std::vector<HoldId>				 freeHolds;
		std::map<ChunkName, Record>		 records;
		std::set<ChunkName>				 unmade;   // of the records, or to be made again, but for those that failed for good
		std::set<ChunkName>				 remaking; // of the made ones, those whose `ground` is old and that have no `next` yet
		std::vector<ChunkName>			 ready;	   // that have a `next`
		std::map<ChunkName, std::string> failed;
		std::size_t						 orphans = 0; // records with no holder
		std::size_t						 madeNow = 0;
		std::int64_t					 madeEver = 0;
		std::uint64_t					 versions = 0;
		News							 news;

		// Dropped, for a worker to free: 3 MB each, and a view that stops drops two hundred at once.
		std::vector<std::shared_ptr<const ChunkGround>> spent;

		// Last, so that no job outlives what it reads.
		ChunkJobs workers;
	};

} // namespace world::globe
