#pragma once

#include "AskQueue.h"
#include "KindMesh.h"
#include "MeshVariant.h"
#include "VersionCounts.h"
#include "VersionReads.h"
#include "VersionRoutes.h"
#include "Worker.h"

#include <globe/PatchableMesh.h>

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Variant two, stage 1: one mesh with both kinds of ground, kept in versions. Nobody who reads it waits. A patch is made on a
// fork of the newest version, and lands at its due step as the next. One is out at a time, gathered as InPlaceMesh does it.
// Patches side by side are stage 2's (AreaMesh.h), and nothing here is for them.
//
// Walls, trees felled, and detailed ground come before sparse chunks:
//
//   - Chunks go along with a batch of those, as many as don't make it take longer.
//   - Alone they go one step's budget at a time. Such a patch gives way: what is asked while it is out goes into a patch of its
//     own at once, made on the same version, and the chunks are made again in that one. They add no step to it, and as they
//     always go along they can't be put off for ever.
//
// The patch that gave way goes on to its end, on another thread, and counts as work until it was due. No other chunks go
// alone before that, so two threads are enough.

namespace prototype {

	class VersionMesh final : public MeshVariant {
	  public:
		VersionMesh(const VariantArgs& args, bool isColonistsFirst);
		~VersionMesh() override;

		void					 prepare() override;
		void					 beginStep(Step step, const Requests& requests) override;
		void					 askRoute(const RouteRequest& route) override { routes.ask(route, newest); }
		void					 takeAnswers(std::vector<RouteReply>& answers) override;
		void					 endStep() override;
		bool					 isOpenGround(const geometry::globe::Place& place) override { return isOpenGroundIn(*newest, place); }
		bool					 isIdle() const override;
		void					 settle() override;
		std::vector<Landing>	 takeLandings() override { return std::exchange(landings, {}); }
		std::vector<PatchRecord> takePatches() override { return std::exchange(patches, {}); }
		std::vector<SliceRecord> takeSlices() override { return routes.takeSlices(); }
		AskQueue::CoverTests	 coverTests() const override { return asks.coverTests(); }
		void					 takeVersionCounts(VersionCounts& counts) override;

		MeshFacts				   facts() const override { return factsOf(*newest); }
		MeshFacts				   factsMadeFresh() const override { return prototype::factsMadeFresh(map, asks, borders); }
		std::vector<std::uint32_t> groundsIn() const override { return asks.groundsIn(); }
		std::string				   validate() const override { return newest->validate(); }
		MeshSize				   size() const override { return sizeOf(*newest, outlinesIn); }
		std::int64_t			   bytesForOld() const override;
		std::uint64_t			   version() const override { return newest->epoch(); }
		std::optional<FoundWay>	   searchAgain(std::uint64_t version, const RouteRequest& route, SearchWay way) const override;
		Walk					   walkOf(const RouteReply& answer, const RouteRequest& route, std::uint64_t version) const override;

	  private:
		struct ChunkEvent {
			std::int32_t chunk;
			bool		 isIn;
		};
		struct Maker {
			std::shared_ptr<geometry::globe::KindWorkspace> workspace = std::make_shared<geometry::globe::KindWorkspace>();
			Worker											worker;
		};
		struct Patch {
			// Outlines in `edits` are the batches' in order, and then each arriving chunk's border.
			std::vector<Batch>			batches;
			std::vector<ChunkEvent>		events;
			bool						isChunksAlone = false;
			geometry::globe::PatchEdits edits;
			PatchRecord					record;
			Maker*						maker = nullptr;
			MeshVersion					base;

			std::shared_ptr<geometry::globe::KindMesh> mesh;
			geometry::globe::PatchReport			   report;
		};

		void	   noteChunks(const Requests& requests);
		GatherArgs askedWith(GatherArgs budget) const;
		void	   takeChunks(std::int64_t most, Batch& batch, Patch& next);
		void	   gather();
		void	   gatherAll();
		// Puts the chunks of the patch that is out into the next one, and that patch aside.
		void giveWayTo(Patch& next);
		// Fills in the rest of a patch that has its batches, events, and edits.
		void		begin(std::unique_ptr<Patch> next);
		static void make(Patch& making);
		void		waitFor(Patch& making);
		void		landDue();
		void		landAll();
		void		land(Patch& landing);
		// Keeps its record, and leaves its versions to the sweeper.
		void letGoOf(Patch& done);

		bool		isChunkComing(const geometry::globe::Place& place) const;
		MeshVersion versionNamed(std::uint64_t version) const;

		const CountryMap& map;
		const Play&		  play;
		WaitClock&		  waits;
		Budgets			  budgets;
		Kept			  keeps;

		Step				   now = 0;
		AskQueue			   asks;
		RingBook			   rings;
		ChunkBorders		   borders;
		std::deque<ChunkEvent> chunkEvents; // waiting
		std::int64_t		   outlinesIn = 0;

		MeshVersion				 newest;
		std::unique_ptr<Patch>	 patch;
		std::unique_ptr<Patch>	 gaveWay;
		std::array<Maker, 2>	 makers; // after the patches they make
		Openings				 openings;
		VersionRoutes			 routes;
		std::vector<MeshVersion> named; // by the answers just handed out, for the checks

		std::vector<MeshVersion> releasing; // for the sweeper, as letting go of the last reader's pages takes a while
		std::vector<MeshVersion> swept;		// the sweeper's
		std::vector<WorkTime>	 sweeps;
		Worker					 sweeper;

		std::vector<Landing>	 landings;
		std::vector<PatchRecord> patches;
		std::int64_t			 timesGivenWay = 0;
	};

} // namespace prototype
