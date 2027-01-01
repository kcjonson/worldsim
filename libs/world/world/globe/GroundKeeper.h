#pragma once

#include "ChunkLoader.h"
#include "GroundAnswers.h"

#include "world/chunk/SurfaceFieldParams.h"

#include <globe/Place.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

// The ground of the world as the game knows it (docs/technical/world-coordinates.md section 9): made round whoever holds it,
// made again when it changes, and with its things placed.
//
// What it answers is as the last update left it, so nothing changes under a tick, and everyone who follows the changes has
// the same picture. Only `loader` is ahead of that.
//
// The simulation and the camera share chunks and don't see each other's. A chunk that only the camera has isn't there for
// GroundScope::Simulation, however long it has been made.

namespace world::globe {

	struct KeptGround : ChunkGround {
		KeptGround(const GroundChunks& chunks, ChunkGround made, const SurfaceFieldParams& field)
			: ChunkGround(std::move(made)),
			  answers(chunks, *this, field) {}
		KeptGround(const KeptGround&) = delete;
		KeptGround& operator=(const KeptGround&) = delete;

		GroundAnswers answers;
	};

	enum class GroundScope : std::uint8_t {
		Simulation, // held by anything but a view
		Movers,		// held by a mover, which for now is a colonist, whatever else holds it
		View,		// held by a view
		All,
	};

	enum class GroundChangeKind : std::uint8_t {
		Ready,	// there from now on
		Remade, // other ground than before, and no longer placed
		Placed,
		Dropped, // and its things with it
	};

	struct GroundChange {
		ChunkName		 name;
		GroundChangeKind kind = GroundChangeKind::Ready;

		bool operator==(const GroundChange&) const = default;
	};

	// What happened to the ground of one scope, for one reader.
	class GroundChanges {
	  public:
		// Since the last time, the oldest first.
		std::vector<GroundChange> take() { return std::exchange(changes, {}); }

	  private:
		friend class GroundKeeper;
		std::vector<GroundChange> changes;
	};

	struct GroundKeeperArgs {
		std::shared_ptr<const GroundChunks> chunks;

		// Called on several workers at once, and again for a chunk after `remake`.
		std::function<ChunkGround(ChunkName)> make;

		SurfaceFieldParams field;
		std::size_t		   workers = ChunkJobs::defaultWorkerCount();
	};

	class GroundKeeper {
	  public:
		using HoldId = ChunkLoader::HoldId;

		explicit GroundKeeper(GroundKeeperArgs args);

		const GroundChunks& chunks() const { return loading.chunks(); }

		// See ChunkLoader.
		HoldId hold(GroundAsk ask) { return loading.hold(std::move(ask)); }
		void   move(HoldId id, GroundAsk ask) { loading.move(id, std::move(ask)); }
		void   release(HoldId id) { loading.release(id); }

		// Once a tick, after everyone has asked.
		void update();
		// Waits until all that is held is made, and is an update.
		void finish();

		// The rivers and ponds inside an outline have changed, as chunksNear takes one, and `make` finds the new ones already. All
		// the ground they reach is made again on the workers, and neighbours change in one update. Until then it is what it was.
		void remake(std::span<const geometry::globe::Place> outline);

		// Null where there is none in that scope.
		std::shared_ptr<const KeptGround> ground(ChunkName name, GroundScope scope) const;
		std::shared_ptr<const KeptGround> groundAt(const geometry::globe::Place& place, GroundScope scope) const {
			return ground(chunks().chunkAt(place), scope);
		}

		// Those there in that scope, in the order of their names.
		std::vector<ChunkName> names(GroundScope scope) const;

		// 0 without any. Other ground has another version, and ground that was dropped and made again does too.
		std::uint64_t version(ChunkName name) const;

		// Its things are placed, by the ground of that version. False if it has other ground by now, and nothing happens.
		bool markPlaced(ChunkName name, std::uint64_t version);
		bool isPlaced(ChunkName name, GroundScope scope) const;

		// Begins with the chunks as they are. A reader that lets go of it is forgotten. The dropped come before the rest of an
		// update, and each lot is in the order of the chunks' names.
		std::shared_ptr<GroundChanges> subscribe(GroundScope scope);

		// Where one can stand to drink within so many metres, in whatever chunks that takes. Those not in scope have none.
		std::vector<geometry::globe::Place> shorePointsNear(const geometry::globe::Place& place, double meters, GroundScope scope) const;

		// 0 in water, and infinity when none in scope is within `searchMeters`.
		double metersToWater(const geometry::globe::Place& place, double searchMeters, GroundScope scope) const;

		// The chunks that can't be made, and why.
		const std::map<ChunkName, std::string>& failures() const { return loading.failures(); }

		std::size_t bytesHeld() const;

		const ChunkLoader& loader() const { return loading; }

		// The workers, for what else a chunk needs made.
		ChunkJobs& jobs() { return loading.jobs(); }

	  private:
		struct Known {
			std::shared_ptr<const KeptGround> ground;
			std::uint64_t					  version = 0;
			bool							  isPlaced = false;
			bool							  isSimulated = false;
			bool							  isNearMover = false;
			bool							  isViewed = false;

			bool isIn(GroundScope scope) const;
		};
		struct Reader {
			std::weak_ptr<GroundChanges> changes;
			GroundScope					 scope = GroundScope::All;
		};

		void		 learn(const ChunkLoader::News& news);
		const Known* find(ChunkName name, GroundScope scope) const;
		void		 tell(ChunkName name, const Known& before, const Known& now, bool isDropping);

		std::map<ChunkName, Known> known;
		std::vector<Reader>		   readers;
		ChunkLoader				   loading;
	};

} // namespace world::globe
