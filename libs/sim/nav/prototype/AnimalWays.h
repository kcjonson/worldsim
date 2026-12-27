#pragma once

#include "Checks.h"
#include "CountryMap.h"
#include "KnownSolids.h"
#include "MeshVariant.h"
#include "Play.h"

#include <globe/PatchableMesh.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

// Whether animals' ways are right where they are put together over two meshes (VariantEntry::waysWithin), held against
// `merged`, which has one mesh for them. Such ways are longer than its own by design, so how much longer has to be worked out:
//
// 1. There is a way where `merged` has one, and none where it has none.
// 2. None is shorter than its: that would go through something.
// 3. The best of them are no longer than `merged`'s way made to go over the edge of detailed ground at places this check finds
//    for itself, by the rule for gates and from the recorded country: one for each 4 m of the edge.
// 4. The others are no longer than the best ones by more than they are let off with.

namespace prototype {

	using SearchWays = std::function<std::optional<FoundWay>(const RouteRequest&, SearchWay)>; // on one mesh

	class AnimalWays {
	  public:
		AnimalWays(const CountryMap& map, const Play& play, double within);

		// 1, 2, and 4, of an answer and those to the same request of the variant that is let off with nothing and of `merged`,
		// which is searched again where they differ.
		void
		add(const RouteRequest& route,
			const RouteReply&	answer,
			const RouteReply&	exact,
			const RouteReply&	merged,
			bool				isTight,
			const SearchWays&	onMerged);

		struct Meshes {
			SearchWays exact;
			SearchWays merged;
			SearchWays detailed;
		};

		struct Ground {
			const geometry::globe::PatchableMesh& detailed; // made by the check
			const std::vector<std::uint32_t>&	  grounds;	// in it
			const KnownSolids&					  solids;
			std::uint64_t						  version = 0;
			const std::set<std::int32_t>&		  activeChunks;
		};
		// 3, on the ground as it now is, for the last of the requests added since the last time, and for short ways over the edge
		// of detailed ground: few animals go over it.
		void judge(Tick tick, const Meshes& on, const Ground& ground);

		std::vector<CheckResult> results() const;

	  private:
		// Those that failed, and the first few of them.
		struct Faults {
			std::size_t count = 0;
			std::string list;

			void		add(const std::string& what);
			CheckResult result(std::string name, const std::string& detail) const;
		};
		// Where a way goes over the edge of detailed ground, and whether it begins on it.
		struct Crossings {
			bool					isInside = false;
			std::vector<glm::dvec2> spots;
		};

		void				  judgeOne(const RouteRequest& route, const Meshes& on, const Ground& ground);
		std::string			  nameOf(const RouteRequest& route) const;
		Crossings			  crossingsOf(const std::vector<geometry::globe::Place>& way, const Ground& ground) const;
		std::optional<double> lengthByGates(
			const RouteRequest&						   route,
			const std::vector<geometry::globe::Place>& way,
			const Meshes&							   on,
			const Ground&							   ground,
			int										   splits
		) const;
		// Whether a way of one mesh's goes, off detailed ground, where its walker doesn't fit. Its search tests no width in the
		// triangles a way begins and ends in, and those can be metres long.
		bool hasTooLittleRoom(const RouteRequest& route, const std::vector<geometry::globe::Place>& way, const Ground& ground) const;
		std::optional<geometry::globe::Place> gateNearest(const glm::dvec2& crossing, const Ground& ground) const;
		bool								  isClear(const geometry::globe::Place& place, const Ground& ground) const;
		bool								  isOverInactive(const std::vector<geometry::globe::Place>& way, const Ground& ground) const;

		const CountryMap& map;
		const Play&		  play;
		double			  within;

		std::vector<std::uint32_t> lately; // the routes added since the last time they were judged
		std::mt19937			   random{13};

		std::size_t asked = 0;
		std::size_t routed = 0;
		std::size_t excused = 0;
		double		ratios = 0.0;
		double		mostRatio = 0.0;
		Faults		missing;
		Faults		shorter;
		Faults		longer;

		std::size_t judged = 0;
		std::size_t notJudged = 0;
		std::size_t tooTight = 0; // of those that couldn't be judged
		std::size_t overInactive = 0;
		double		mostOver = 0.0; // of its bound, in metres
		Faults		detours;
	};

	// That a variant keeps the solids there are and no others, by count and rings.
	CheckResult compareSolids(const std::string& when, const MeshVariant::Outlines& kept, const KnownSolids::Outlines& known);

} // namespace prototype
