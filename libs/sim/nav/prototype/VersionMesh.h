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
//   - Chunks go in groups of one step's budget, first asked first: along with a batch of those as many as don't make it take
//     longer, and alone as many as may be under way.
//   - A patch of chunks alone gives way: what is asked while it is out goes into a patch of its own, made on the same version.
//     Its groups are then as if they had never gone, but for what they cost.
//   - A group that ground asked for rests on goes with it whatever it costs. Where that is more than may be under way, the
//     batch waits for room, which is for less time than the chunks' own patch would take.
//
// None is put off for ever. A step's budget is free again whenever a patch begins, so each with something asked takes a group
// that waits, if any does. No group is made while one waits, and a patch has `span` of them at most, so no more than that wait
// at once, and each lands with one of the next `span` patches that land. A patch that gives way doesn't land, and isn't counted.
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
		// Chunks that go together. No chunk is in two groups that are waiting or out.
		struct ChunkGroup {
			Batch						batch; // their water
			std::vector<ChunkEvent>		events;
			geometry::globe::PatchEdits edits; // the water, and then each arriving chunk's border

			std::int64_t size() const { return static_cast<std::int64_t>(events.size()); }
		};
		struct Patch {
			std::optional<Batch>		asked; // none in one of chunks alone
			std::vector<ChunkGroup>		groups;
			geometry::globe::PatchEdits edits; // what was asked, and then each group's
			PatchRecord					record;
			Maker*						maker = nullptr;
			MeshVersion					base;

			std::shared_ptr<geometry::globe::KindMesh> mesh;
			geometry::globe::PatchReport			   report;
		};

		void	   noteChunks(const Requests& requests);
		GatherArgs askedWith(GatherArgs budget) const;
		void	   gatherAsked(const GatherArgs& budget);
		void	   gather();
		void	   gatherAll();
		// Whether what was asked can't go into the mesh before the group.
		bool restsOn(const Batch& batch, const ChunkGroup& group) const;
		// The next chunks waiting, `most` of them. Fewer or none before one that is in a group already.
		ChunkGroup makeGroup(std::int64_t most, const std::vector<ChunkGroup>& others);
		// Of the chunks' budget, at this step.
		std::int64_t chunksUnderWay() const;
		// Puts the patch that is out aside, and its groups before those that wait.
		void giveWay();
		// Fills in the rest of a patch that has its groups, with what was asked.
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
		std::deque<ChunkEvent> chunkEvents; // waiting, in no group yet

		std::vector<ChunkGroup> groups;			 // waiting, first asked first
		std::optional<Batch>	asked;			 // waiting for room for what it rests on
		std::int64_t			chunksBegun = 0; // and not worked off by `chunksBegunAt`, as WorkBook.h adds it up
		Step					chunksBegunAt = 0;
		std::int64_t			outlinesIn = 0;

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
		HoldCounts				 holds;
		CopyCounts				 copies;
	};

} // namespace prototype
