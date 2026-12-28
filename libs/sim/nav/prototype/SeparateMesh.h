#pragma once

#include "AskQueue.h"
#include "JoinedRoutes.h"
#include "KindMesh.h"
#include "KindRoutes.h"
#include "MeshVariant.h"
#include "Seam.h"
#include "Solids.h"
#include "Worker.h"

#include <globe/PatchableMesh.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

// Variant three: two meshes changed in place, the detailed one as InPlaceMesh has it with no sparse ground, and another of
// active chunks' ground and water. Colonists' routes are KindRoutes' on the detailed mesh and know of nothing else. Animals'
// are JoinedRoutes' over both.
//
// Each mesh has patches of its own, with a worker and a due step each, so a wave of chunks holds up neither colonists nor
// the player's question. There is one worker for routes and one turn of the search at a time. A turn that has animals in it
// reads both meshes, and so begins only when neither is being changed. For there to be such steps, a patch of the sparse mesh
// begins only where one of the detailed mesh could.

namespace prototype {

	struct SeparateOptions {
		double within = 1.1; // JoinedArgs::within
		// Colonists have three quarters of a turn before any animal has his. Else they wait among each other, as in the variants
		// with one queue.
		bool isColonistsFirst = false;
	};

	class SeparateMesh final : public MeshVariant {
	  public:
		explicit SeparateMesh(const VariantArgs& args, const SeparateOptions& options = {});
		~SeparateMesh() override;

		void					   prepare() override;
		void					   beginStep(Step step, const Requests& requests) override;
		void					   askRoute(const RouteRequest& route) override;
		void					   takeAnswers(std::vector<RouteReply>& answers) override;
		void					   endStep() override;
		bool					   isOpenGround(const geometry::globe::Place& place) override;
		bool					   isIdle() const override;
		void					   settle() override;
		std::vector<Landing>	   takeLandings() override { return std::exchange(landings, {}); }
		std::vector<PatchRecord>   takePatches() override { return std::exchange(patches, {}); }
		std::vector<SliceRecord>   takeSlices() override { return std::exchange(slices, {}); }
		AskQueue::CoverTests	   coverTests() const override { return asks.coverTests(); }
		MeshFacts				   facts() const override;
		MeshFacts				   factsMadeFresh() const override;
		std::vector<std::uint32_t> groundsIn() const override { return asks.groundsIn(); }
		std::string				   validate() const override;
		MeshSize				   size() const override;
		std::int64_t			   bytesForOld() const override { return 0; }
		std::uint64_t			   version() const override { return landedVersion; }
		std::optional<FoundWay>	   searchAgain(std::uint64_t version, const RouteRequest& route, SearchWay way) const override;
		Walk					   walkOf(const RouteReply& answer, const RouteRequest& route, std::uint64_t version) const override;
		Walk walkPast(const RouteReply& answer, const RouteRequest& route, std::uint64_t version, const Outlines& solids) const override;
		std::optional<Outlines> solidsKept() const override { return detailed.solids.all(); }

	  private:
		struct ChunkEvent {
			std::int32_t chunk;
			bool		 isIn;
		};
		// A change to one of the meshes, gathered on the caller's thread and made on that mesh's worker.
		struct Patch {
			Batch								   batch;  // of the detailed mesh's
			std::vector<ChunkEvent>				   events; // of the sparse mesh's
			geometry::globe::PatchEdits			   edits;
			PatchRecord							   record;
			geometry::globe::PatchReport		   patched;
			geometry::globe::PatchReport		   widths;
			std::vector<geometry::globe::SpaceBox> solidsChanged;
			bool								   isJoined = false; // made, and its reports taken
			std::uint64_t						   version = 0;		 // with it in, once joined

			bool isEmpty() const { return edits.isEmpty() && batch.token == 0 && events.empty(); }
		};
		// One mesh's patches.
		struct Side {
			std::optional<Patch> gathered;
			std::optional<Patch> patch; // being made, or waiting to be due

			bool isBeingMade() const { return patch && !patch->isJoined; }
		};

		struct DetailedGround {
			geometry::globe::KindMesh mesh;
			Solids					  solids;
		};
		// A state that the checks can still search. Each shares with the last one what has not changed.
		struct State {
			std::uint64_t									 version = 0;
			std::shared_ptr<const geometry::globe::KindMesh> sparse;
			std::shared_ptr<const DetailedGround>			 detailed;
		};

		void  noteChunks(const Requests& requests);
		Patch gatherDetailed(const GatherArgs& budget);
		Patch gatherSparse(std::int64_t chunkBudget);
		void  make(Layer layer, Patch& change);
		void  join(Layer layer, Patch& change);
		void  land(Patch& change);
		void  makeAndLand(Layer layer, Patch change);
		void  joinPatch(Layer layer, WaitFor what);
		void  startPatch(Layer layer);

		std::int64_t				workSoFar() const { return routes.workSoFar() + animals.workSoFar(); }
		bool						isSearchDue();
		void						startSlice();
		WorkTally					runSlice(const JoinedGround& on, std::size_t colonists, bool hasAnimals, std::int64_t most);
		void						noteReports();
		void						collectAnswers();
		std::uint64_t				newestWith(std::uint64_t detailedEpoch) const;
		bool						isChunkComing(const geometry::globe::Place& place) const;
		geometry::nav::BeliefFilter animalsBelief() const { return {.knownSegments = &asks.walls(), .knownOpenings = &asks.openings()}; }
		TwoMeshes					meshes() const { return {.sparse = sparse, .detailed = detailed.mesh, .solids = detailed.solids}; }
		JoinedGround ground() const { return {.version = newest, .meshes = meshes(), .seam = seam, .belief = animalsBelief()}; }

		void  keepState(Layer changed);
		State stateNamed(std::uint64_t version) const;

		const CountryMap& map;
		const Play&		  play;
		WaitClock&		  waits;
		Budgets			  budgets;
		Kept			  keeps;
		SeparateOptions	  options;

		DetailedGround			  detailed;
		geometry::globe::KindMesh sparse;
		Seam					  seam; // the route worker's
		AskQueue				  asks;
		RingBook				  rings;
		KindRoutes				  routes; // colonists'
		JoinedRoutes			  animals;

		std::deque<ChunkEvent>												 chunkEvents;
		std::unordered_map<std::int32_t, std::vector<geometry::nav::RingId>> chunkRings; // of the active chunks, by their index

		std::map<nav::RouteTicket, std::uint32_t> colonistTickets; // the request of each
		std::map<nav::RouteTicket, std::uint32_t> animalTickets;
		std::vector<RouteReply>					  ready;

		std::int64_t outlinesIn = 0;

		// One for each patch of either mesh, by the order they were joined in, which hangs on steps alone.
		std::uint64_t						   newest = 1;
		std::uint64_t						   landedVersion = 1;
		std::map<std::uint64_t, std::uint64_t> firstWith; // the first version with each of the detailed mesh's epochs

		Step									  now = 0;
		std::array<Side, 2>						  sides;
		std::optional<SliceRecord>				  slice;
		bool									  isSliceOnBoth = false;
		// By the turn under way, and by a patch, so that whichever of them didn't wait for the other is found out. Each sets its own and
		// then looks at the other's.
		std::array<std::atomic<bool>, 2>		  isRead{};
		std::array<std::atomic<bool>, 2>		  isChanged{};
		bool									  isAnimalsTurn = false; // the route worker's: who goes on where the last turn stopped
		std::vector<geometry::globe::PatchReport> reports;				 // the colonists' routes haven't been told of
		GroundChanges							  changes;				 // nor the animals' of these
		std::vector<Landing>					  landings;
		std::vector<PatchRecord>				  patches;
		std::vector<SliceRecord>				  slices;

		// For the checks.
		std::deque<State>									  states;
		mutable std::optional<std::pair<std::uint64_t, Seam>> freshSeam; // of the last version searched again

		// Last, so that they end first. A patch worker's job may wait for the route worker.
		Worker				  routeWorker;
		std::array<Worker, 2> patchWorkers;
	};

} // namespace prototype
