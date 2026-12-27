#pragma once

#include "AskQueue.h"
#include "KindMesh.h"
#include "MeshVariant.h"
#include "VersionReads.h"
#include "VersionRoutes.h"
#include "Worker.h"

#include <globe/PatchableMesh.h>
#include <globe/SpaceGrid.h>

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Stage 2 of variant two, not ready and no entry of Runner.cpp's list: its hand-off says what it still needs. It is built, so
// that it goes on fitting the mesh, and nothing makes one. Stage 1 is VersionMesh.h.
//
// One mesh with both kinds of ground, kept in versions and changed by area. Nobody who reads it waits. A patch is made on a
// fork of the newest version, and lands at its due step as the next.
//
// An area is some of the chunks, by their number, and has its own ids to give out (KindMesh::fork). At most one patch is out
// in each, and at most kMostPatches in all. They are gathered one after another, and that is their order wherever it matters.
//
// A patch begins once every earlier one is in that
//   - brings something it rests on (Batch::restsOn), or
//   - changes ground so near its own that the widths one stores could hang on what the other changes.
// The rest are made side by side. In the step before some are due, a thread joins them one after another to the newest version,
// in their order. The first is that version's next as it is. For any other, its changes are made again on the version before
// it (KindMesh::takeOver). Where the two have changed the same thing after all, the patch is made anew on that version.
// Triangles, long edges, and labels don't end where an area does, so that can happen between any two.
//
// All of it goes by steps and counted work, and by what is in the patches. Which thread is done first changes nothing.

namespace prototype {

	class AreaMesh final : public MeshVariant {
	  public:
		AreaMesh(const VariantArgs& args, bool isColonistsFirst);
		~AreaMesh() override;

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
		std::vector<SliceRecord>   takeSlices() override { return routes.takeSlices(); }
		AskQueue::CoverTests	   coverTests() const override { return asks.coverTests(); }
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
		static constexpr std::int32_t kAreas = 8;
		static constexpr std::size_t  kMostPatches = 4;

		struct ChunkEvent {
			std::int32_t chunk;
			bool		 isIn;
		};
		// What patches make their versions in, one at a time in each.
		struct Maker {
			std::shared_ptr<geometry::globe::KindWorkspace> workspace = std::make_shared<geometry::globe::KindWorkspace>();
			bool											isTaken = false;
			Worker											worker;
		};
		struct Patch {
			Batch								   batch;
			std::vector<ChunkEvent>				   events; // each arrival's border follows the batch's outlines, in order
			std::vector<geometry::globe::SpaceBox> boxes;  // round all it changes
			std::vector<const Patch*>			   after;  // the earlier ones it waits for
			PatchRecord							   record;
			Maker*								   maker = nullptr;
			// Once it has begun:
			bool									   hasBegun = false;
			MeshVersion								   base;
			geometry::globe::PatchEdits				   edits;
			std::shared_ptr<geometry::globe::KindMesh> mesh;
			geometry::globe::PatchReport			   report;
		};
		// The budgets of one kind of work, as WorkBook.h adds them up.
		struct Load {
			std::int64_t each = 0;
			std::int64_t under = 0;

			void		 pass(Step steps) { under = std::max<std::int64_t>(0, under - each * static_cast<std::int64_t>(steps)); }
			std::int64_t left(Step span) const { return std::max<std::int64_t>(0, each * static_cast<std::int64_t>(span) - under); }
		};

		std::int32_t		areaOf(const geometry::globe::Place& place) const { return areaOf(map.chunkAt(place)); }
		static std::int32_t areaOf(std::int32_t chunk) { return chunk < 0 ? 0 : chunk % kAreas; }

		void noteChunks(const Requests& requests);
		// Gathers a batch for each area that has none out, while there are makers.
		void gather(bool isWithinBudgets);
		void gatherFor(std::int32_t area, GatherArgs budget, std::int64_t chunkBudget);
		void noteBoxes(Patch& patch);
		// Begins every patch that needs to wait for no other.
		void beginPatches();
		// On a maker's thread.
		static void make(Patch& patch);
		static void makeOn(Patch& patch, const MeshVersion& base, const std::shared_ptr<geometry::globe::KindWorkspace>& workspace);
		// On the joiner's: turns those in `due` into the versions after the newest, in order.
		void join();
		void land(Patch& patch);
		void landDue();
		void landAll();
		void release(MeshVersion version) { releasing.push_back(std::move(version)); }

		bool		isChunkComing(const geometry::globe::Place& place) const;
		MeshVersion versionNamed(std::uint64_t version) const;

		const CountryMap& map;
		const Play&		  play;
		WaitClock&		  waits;
		Budgets			  budgets;
		Kept			  keeps;

		Step													 now = 0;
		AskQueue												 asks;
		RingBook												 rings;
		std::unordered_map<OutlineId, geometry::globe::SpaceBox> boxOf; // of all that is in or on its way
		ChunkBorders											 borders;
		std::deque<ChunkEvent>									 chunkEvents; // waiting
		std::int64_t											 outlinesIn = 0;

		Load grounds;
		Load solids;
		Load removals;
		Load chunks;

		std::array<Maker, kMostPatches>		makers;
		std::vector<std::unique_ptr<Patch>> out; // in their order
		MeshVersion							newest;

		std::vector<Patch*>								due; // the joiner's, until it is waited for
		std::shared_ptr<geometry::globe::KindWorkspace> joinWorkspace = std::make_shared<geometry::globe::KindWorkspace>();
		std::vector<MeshVersion>						joinedAway; // what the joiner has done with
		Worker											joiner;

		std::vector<MeshVersion> releasing; // for the sweeper, as letting go of the last reader's pages takes a while
		Worker					 sweeper;

		Openings				 openings;
		VersionRoutes			 routes;
		std::vector<MeshVersion> named; // by the answers just handed out, for the checks

		std::vector<Landing>	 landings;
		std::vector<PatchRecord> patches;

		// The bench has no column for these, so they are printed at the end.
		struct Counts {
			std::int64_t held = 0;		// patches that waited for earlier ones
			std::int64_t joined = 0;	// whose changes were made again on a later version
			std::int64_t madeAgain = 0; // from the beginning
		} counts;
	};

} // namespace prototype
