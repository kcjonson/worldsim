#pragma once

#include "AskQueue.h"
#include "Fence.h"
#include "MeshVariant.h"
#include "Worker.h"

#include <globe/PatchableMesh.h>
#include <nav/globe/RouteQueue.h>

#include <cstdint>
#include <deque>
#include <optional>
#include <unordered_map>
#include <vector>

// Variant one: the game's PatchableMesh as it is, changed in place, by NavigationSystem's order of things. A patch waits for
// the tick's route slice, and whoever asks the mesh anything waits for the patch.

namespace prototype {

	enum class SparseGround : std::uint8_t {
		None,	// detailed ground only, which is the game today
		Fenced, // active chunks' ground with water, in the same mesh, kept from colonists by a Fence
		// The same with no edge between the kinds. Colonists walk on all of it, so their answers are wrong; it is a floor under
		// what the fence costs.
		Merged,
	};

	class InPlaceMesh final : public MeshVariant {
	  public:
		InPlaceMesh(const VariantArgs& args, SparseGround sparse);
		~InPlaceMesh() override;

		void					   prepare() override;
		void					   beginTick(Tick tick, const TickRequests& requests) override;
		void					   askRoute(const RouteRequest& route) override;
		void					   takeAnswers(std::vector<RouteReply>& answers) override;
		void					   endTick() override;
		bool					   isOpenGround(const geometry::globe::Place& place) override;
		bool					   isIdle() const override;
		void					   settle() override;
		std::vector<Landing>	   takeLandings() override { return std::exchange(landings, {}); }
		std::vector<PatchRecord>   takePatches() override { return std::exchange(patches, {}); }
		MeshFacts				   facts() const override;
		MeshFacts				   factsMadeFresh() const override;
		std::vector<std::uint32_t> groundsIn() const override { return asks.groundsIn(); }
		std::string				   validate() const override { return mesh.validate(); }
		MeshSize				   size() const override;

		// The fence and its own mesh of the detailed ground, which PatchableMesh would need none of.
		const Fence* fenceBeside() const { return fence ? &*fence : nullptr; }

	  private:
		struct ChunkEvent {
			std::int32_t chunk;
			bool		 isIn;
		};
		// A tick's change, gathered on the caller's thread and made on the worker.
		struct Job {
			geometry::globe::PatchEdits				 edits;
			std::size_t								 asked = 0; // of its adds, those the ask queue put there
			std::vector<geometry::globe::NavOutline> discs;		// for the fence
			std::vector<ChunkEvent>					 events;	// each arrival's border follows the asked adds, in order
			PatchRecord								 record;
			geometry::globe::PatchReport			 patched;
			geometry::globe::PatchReport			 widths;

			bool isEmpty() const { return edits.isEmpty() && events.empty(); }
		};

		const geometry::globe::PatchableMesh& detailed() const { return fence ? fence->detailed() : mesh; }
		void								  noteChunks(const TickRequests& requests);
		Job									  gather(const AskBudget& budget, std::size_t chunkBudget);
		void								  make(Job& job); // on whichever thread
		void								  land(Job& job);
		void								  join();
		bool								  isComing(const geometry::globe::Place& place) const;
		void								  collectAnswers();

		const CountryMap& map;
		const Play&		  play;
		WaitClock&		  waits;
		SparseGround	  sparse;

		geometry::globe::PatchableMesh mesh;
		std::optional<Fence>		   fence;
		AskQueue					   asks;
		nav::globe::RouteQueue		   routes;

		std::deque<ChunkEvent>								   chunkEvents;
		std::unordered_map<std::int32_t, geometry::nav::RingId> borders; // of the active chunks, by their index

		std::unordered_map<nav::RouteTicket, std::uint32_t> tickets; // the request of each
		std::vector<RouteReply>								ready;

		std::int64_t								 outlinesIn = 0;
		Tick										 now = 0;
		std::optional<Job>							 gathered;
		std::optional<Job>							 running;
		std::vector<geometry::globe::PatchReport>	 routeReports;
		std::vector<Landing>						 landings;
		std::vector<PatchRecord>					 patches;

		// Last, so that they end first. The patch worker's job waits for the other.
		Worker routeWorker;
		Worker patchWorker;
	};

} // namespace prototype
