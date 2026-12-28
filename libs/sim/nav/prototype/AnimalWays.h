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
// 5. None goes through a gap narrower than its walker (WalkCheck.h), but for one that `merged`'s way for the same request goes
//    through too, between the same two things: today's search asks for no width in the triangles a way begins and ends in, whatever
//    mesh it is on. Those are counted apart and each is printed.
//
// `merged` can go where a walker doesn't fit, as its search tests no width in the triangles a way begins and ends in. Then 3 has
// nothing to hold a way against but the shortest there is by the recorded country alone, and such ways are few and told of whole.

namespace prototype {

	using SearchWays = std::function<std::optional<FoundWay>(const RouteRequest&, SearchWay)>; // on one mesh

	class AnimalWays {
	  public:
		AnimalWays(const CountryMap& map, const Play& play, double within);

		// What there is by the recorded country and no mesh.
		struct Country {
			const KnownSolids&			  solids;
			std::uint64_t				  version = 0;
			const std::set<std::int32_t>& activeChunks;
		};

		// 1, 2, and 4, of an answer and those to the same request of the variant that is let off with nothing and of `merged`,
		// which is searched again where they differ.
		void
		add(const RouteRequest& route,
			const RouteReply&	answer,
			const RouteReply&	exact,
			const RouteReply&	merged,
			bool				isTight,
			const SearchWays&	onMerged,
			const Country&		country);

		struct Meshes {
			SearchWays											 exact;
			SearchWays											 merged;
			SearchWays											 detailed;
			std::function<Walk(const RouteRequest&, const FoundWay&)> walk; // of a way of `exact`'s, past all that is solid
		};

		struct Ground {
			const geometry::globe::PatchableMesh& detailed; // made by the check
			const std::vector<std::uint32_t>&	  grounds;	// in it
			Country								  country;
		};
		// All but 4, on the ground as it now is, for the last of the requests added since the last time, and for short ways over the
		// edge of detailed ground: few animals go over it. And that the best ways touch nothing solid, and that there is one wherever
		// `merged` has one, whether or not it can be held to a bound.
		void judge(Tick tick, const Meshes& on, const Ground& ground);

		// 5, of a way and of `merged`'s for the same request, if it has one.
		void addGaps(const RouteRequest& route, const FoundWay& way, const Walk& walk, const Walk* mergedWalk);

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

		// Where a walker doesn't fit, and how near he comes there.
		struct Pinch {
			glm::dvec2 spot;
			double	   meters = 0.0;
		};
		using Ring = std::vector<glm::dvec2>;

		// Whether there was a way to hold against its bound.
		bool judgeOne(const RouteRequest& route, const Meshes& on, const Ground& ground);
		// Whether 1 and 2 hold for a best way, and it touches nothing solid. Where an end is nearer to something solid than any animal
		// of the play is asked for, 2 has another measure: one mesh's way goes wide of that by up to some 30 cm, so a shorter one is
		// held to the shortest there is by the recorded country alone. That doesn't go for a
		// way without room between something solid and water, which the shortest by the country doesn't know of. And a way all over
		// detailed ground may be what the game's search finds on a mesh of nothing else: it pulls a way in along the sides of
		// triangles, and `merged` has other triangles there.
		void compareOne(
			const RouteRequest&			   route,
			const std::optional<FoundWay>& exact,
			const std::optional<FoundWay>& merged,
			const Meshes&				   on,
			const Ground&				   ground
		);
		// Of a way that is longer than its bound, where one mesh's goes through a pinch: whether it is as short as can be.
		void judgeTight(const RouteRequest& route, const FoundWay& exact, const FoundWay& merged, double bound, const Pinch& pinch, const Ground& ground);
		std::vector<Ring> ringsNear(const std::vector<geometry::globe::Place>& places, const Country& country) const;
		// All that is solid some way round both.
		std::vector<Ring> ringsRound(const FoundWay& one, const FoundWay& other, const Ground& ground) const;
		// No more than kLeastClearMeters.
		double metersToSolid(const geometry::globe::Place& place, const Ground& ground) const;
		// What stepping straight off a solid may add to a way at an end that is nearer to one than the radius.
		double stepOffMeters(const geometry::globe::Place& end, const Ground& ground) const;
		// A way's length on one mesh, held to it at a spot on each leg that has one well clear of all that is solid, and not at its
		// bends: those are nearer to a corner than the radius by as much as the triangles there make them, and a mesh with other
		// triangles goes out of its way to such a spot.
		std::optional<double>
		walkedOn(const SearchWays& mesh, const RouteRequest& route, const std::vector<geometry::globe::Place>& way, const Country& country) const;
		// All that is solid where a way no longer than `most` could go.
		std::vector<Ring> ringsWithin(const RouteRequest& route, double most, const Country& country) const;
		// The shortest way for a walker, by the recorded country and no mesh, or none if that is longer than `most`. Within his width
		// of an end he may be as near to a solid as he is there. Water counts only where his middle would be in it.
		std::optional<double>
		shortestApart(const RouteRequest& route, const std::vector<Ring>& rings, double most, const Country& country) const;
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
		std::optional<Pinch>
		pinchOn(const RouteRequest& route, const std::vector<geometry::globe::Place>& way, const Ground& ground) const;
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
		std::string excusedList; // each of them
		double		ratios = 0.0;
		double		mostRatio = 0.0;
		Faults		missing;
		Faults		shorter;
		Faults		longer;

		std::size_t judged = 0;
		std::size_t notJudged = 0;
		std::size_t tooTight = 0;
		std::string tightList;
		std::size_t overInactive = 0;
		double		mostOver = 0.0; // of its bound, in metres
		Faults		detours;

		std::size_t compared = 0; // with `merged`'s, of those that judge asks for
		std::size_t comparedExcused = 0;
		std::size_t comparedApart = 0;
		std::size_t comparedDetailed = 0;
		std::string comparedList; // each of these three
		Faults		wrong;

		std::size_t gapsAsked = 0; // ways
		std::size_t gaps = 0;
		std::size_t gapsOfBoth = 0;
		std::size_t gapsOfMerged = 0; // that ours don't go through
		std::string gapsList;
	};

	std::string textOf(const Gap& gap, const CountryMap& map);

	// Whether a walker has his width everywhere along a way between what is solid on one side of him and water on the other, but for
	// within his width of its ends, where a variant asks only about gaps (Room.h).
	bool hasRoomByWater(
		const std::vector<glm::dvec2>& way, const std::vector<std::vector<glm::dvec2>>& rings, const std::function<bool(const glm::dvec2&)>& isWater
	);

	// That a variant keeps the solids there are and no others, by count and rings.
	CheckResult compareSolids(const std::string& when, const MeshVariant::Outlines& kept, const KnownSolids::Outlines& known);

} // namespace prototype
