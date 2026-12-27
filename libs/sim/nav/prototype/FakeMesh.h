#pragma once

#include "AskQueue.h"
#include "MeshVariant.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

// Only for the checks: a variant with no mesh, that does with the interface what versions and areas will. It changes two
// areas side by side, begins a batch while an older one of the same area is out, lands them at due steps out of order, and
// answers routes on the version that was newest when they were asked.

namespace prototype {

	class FakeMesh final : public MeshVariant {
	  public:
		explicit FakeMesh(const VariantArgs& args);

		// What it got to do.
		struct Seen {
			std::int64_t landed = 0;
			std::int64_t mostOut = 0;
			std::int64_t mostOutInArea = 0;
			std::int64_t mostAreas = 0;
			std::int64_t landedEarly = 0; // before one with an older token
			std::int64_t rested = 0;
			std::int64_t removals = 0;	  // felled trees, in any area
			std::int64_t strays = 0;	  // walls and trees in a batch of the area they aren't in
			std::int64_t oldAnswers = 0;
		};
		const Seen& seen() const { return sights; }

		void					   prepare() override;
		void					   beginStep(Step step, const Requests& requests) override;
		void					   askRoute(const RouteRequest& route) override;
		void					   takeAnswers(std::vector<RouteReply>& answers) override;
		void					   endStep() override {}
		bool					   isOpenGround(const geometry::globe::Place& /*place*/) override { return false; }
		bool					   isIdle() const override { return true; }
		void					   settle() override;
		std::vector<Landing>	   takeLandings() override { return std::exchange(landings, {}); }
		std::vector<PatchRecord>   takePatches() override { return std::exchange(patches, {}); }
		std::vector<SliceRecord>   takeSlices() override { return {}; }
		AskQueue::CoverTests	   coverTests() const override { return asks.coverTests(); }
		MeshFacts				   facts() const override { return {}; }
		MeshFacts				   factsMadeFresh() const override { return {}; }
		std::vector<std::uint32_t> groundsIn() const override { return asks.groundsIn(); }
		std::string				   validate() const override; // whether the outlines it has are those the queue says are in
		MeshSize				   size() const override { return {.outlines = static_cast<std::int64_t>(outlines.size())}; }
		std::int64_t			   bytesForOld() const override { return 1'000'000 * static_cast<std::int64_t>(out.size()); }
		std::uint64_t			   version() const override { return newest; }
		std::optional<FoundWay>	   searchAgain(std::uint64_t, const RouteRequest&, SearchWay) const override { return std::nullopt; }
		Walk					   walkOf(const RouteReply&, const RouteRequest&, std::uint64_t) const override { return {}; }

	  private:
		struct Out {
			Batch		batch;
			PatchRecord record;
		};
		struct Answer {
			std::uint32_t route = 0;
			Step		  dueAt = 0;
			std::uint64_t version = 0;
		};

		std::int32_t areaOf(const geometry::globe::Place& place) const;
		double		 metersToOther(const geometry::globe::Place& place) const;
		// Gives what it took of the budget.
		Counted		 begin(std::int32_t area, const GatherArgs& budget);
		void		 countStrays(std::int32_t area, const Batch& batch);
		void		 land(std::size_t at);

		const CountryMap& map;
		const Play&		  play;
		Budgets			  budgets;
		AskQueue		  asks;

		Step					 now = 0;
		std::uint64_t			 newest = 1;
		std::vector<Out>		 out; // oldest first
		std::vector<Answer>		 waiting;
		std::set<OutlineId>		 outlines; // those that have landed, doors too
		std::map<OutlineId, geometry::globe::Place> placeOf; // a corner of each outline it was ever given
		std::vector<Landing>	 landings;
		std::vector<PatchRecord> patches;
		Seen					 sights;
	};

} // namespace prototype
