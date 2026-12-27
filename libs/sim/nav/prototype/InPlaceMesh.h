#pragma once

#include "AskQueue.h"
#include "KindMesh.h"
#include "KindRoutes.h"
#include "MeshVariant.h"
#include "Worker.h"

#include <globe/PatchableMesh.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

// Variant one: one mesh changed in place, by NavigationSystem's order of things. A patch waits for the turn of the search
// that began with it, no search begins while a patch is being made, and whoever asks the mesh anything waits for the patch.
//
// A patch is in the mesh as soon as it is made, but only what lands at its due step counts as there. Whoever asks for a route
// waits for the patch, and searches may go on from the next step, on the mesh with the patch in it.

namespace prototype {

	enum class SparseGround : std::uint8_t {
		None,  // detailed ground only, which is the game today
		Apart, // active chunks' ground with water, in the same mesh, with an edge between the kinds
		// The same with all of it one kind. Colonists walk on it too, so their answers are wrong; it is a floor under what the
		// edge costs.
		Merged,
	};

	// Which of the sparse chunks that wait go along with a patch of something else.
	enum class ChunksAlong : std::uint8_t {
		AsBudgeted, // as many as its steps' budgets have room for, and the patch takes as long as they do
		AddingNone, // no more than add no step to it, which is VersionMesh's rule. The rest wait, in order.
	};

	class InPlaceMesh final : public MeshVariant {
	  public:
		InPlaceMesh(const VariantArgs& args, SparseGround sparse, ChunksAlong along = ChunksAlong::AsBudgeted);
		~InPlaceMesh() override;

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
		std::string				   validate() const override { return mesh.validate(); }
		MeshSize				   size() const override;
		std::int64_t			   bytesForOld() const override { return 0; }
		std::uint64_t			   version() const override { return landedVersion; }
		std::optional<FoundWay>	   searchAgain(std::uint64_t version, const RouteRequest& route, SearchWay way) const override;
		Walk					   walkOf(const RouteReply& answer, const RouteRequest& route, std::uint64_t version) const override;

	  private:
		struct ChunkEvent {
			std::int32_t chunk;
			bool		 isIn;
		};
		// A change, gathered on the caller's thread and made on the worker.
		struct Patch {
			Batch						 batch;
			std::vector<ChunkEvent>		 events; // each arrival's border follows the batch's outlines, in order
			geometry::globe::PatchEdits	 edits;
			PatchRecord					 record;
			geometry::globe::PatchReport patched;
			geometry::globe::PatchReport widths;
			bool						 isJoined = false; // made, and its reports taken
			std::uint64_t				 version = 0;	   // the mesh with it, once joined
		};

		void  noteChunks(const Requests& requests);
		Patch gather(const GatherArgs& budget, std::int64_t chunkBudget);
		Patch gatherAll();
		void  make(Patch& change);
		void  join(Patch& change); // takes its reports
		void  land(Patch& change); // once joined
		void  makeAndLand(Patch change);
		// Waits until the patch is out of the mesh's way, whenever it is due.
		void						 joinPatch(WaitFor what);
		bool						 isSearchDue();
		void						 noteReports();
		void						 collectAnswers();
		bool						 isChunkComing(const geometry::globe::Place& place) const;
		geometry::nav::BeliefFilter	 beliefOf(Traveller who) const;
		void						 keepVersion();
		std::shared_ptr<const geometry::globe::KindMesh> versionNamed(std::uint64_t version) const;

		const CountryMap& map;
		const Play&		  play;
		WaitClock&		  waits;
		Budgets			  budgets;
		Kept			  keeps;
		SparseGround	  sparse;
		ChunksAlong		  along;

		geometry::globe::KindMesh mesh;
		AskQueue				  asks;
		RingBook				  rings;
		KindRoutes				  routes;

		std::deque<ChunkEvent>									chunkEvents;
		std::unordered_map<std::int32_t, geometry::nav::RingId> borders; // of the active chunks, by their index

		std::unordered_map<nav::RouteTicket, std::uint32_t> tickets; // the request of each
		std::vector<RouteReply>								ready;

		std::int64_t							  outlinesIn = 0;
		std::uint64_t							  landedVersion;
		Step									  now = 0;
		std::optional<Patch>					  gathered;
		std::optional<Patch>					  patch; // being made, or waiting to be due
		std::optional<SliceRecord>				  slice;
		std::vector<geometry::globe::PatchReport> reports; // the routes haven't been told of
		std::vector<Landing>					  landings;
		std::vector<PatchRecord>				  patches;
		std::vector<SliceRecord>				  slices;

		// For the checks.
		std::deque<std::shared_ptr<const geometry::globe::KindMesh>> versions;

		// Last, so that they end first. The patch worker's job waits for the other.
		Worker routeWorker;
		Worker patchWorker;
	};

} // namespace prototype
