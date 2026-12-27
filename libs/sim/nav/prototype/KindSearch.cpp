#include "KindSearch.h"

#include "KindWidths.h"

#include <cstdint>

// nav/PathSearch.h asks these of a mesh by unqualified and by qualified name, so they have to be there before it is.
namespace geometry::nav::search {

	enum class Star : std::uint8_t;

	template <typename Belief>
	bool traversable(const globe::KindView& mesh, std::int32_t triangle, const Belief& belief);

	inline Star starOf(const globe::KindView& mesh, std::int32_t triangle, int corner);

} // namespace geometry::nav::search

#include <globe/PathSurface.h>
#include <globe/Spots.h>

#include <algorithm>
#include <array>
#include <limits>
#include <numbers>
#include <tuple>

namespace geometry::nav::search {

	template <typename Belief>
	bool traversable(const globe::KindView& mesh, std::int32_t triangle, const Belief& belief) {
		return (!knowsAll(belief) || mesh.isDetailed(triangle)) && traversable<globe::KindView, Belief>(mesh, triangle, belief);
	}

	inline Star starOf(const globe::KindView& mesh, std::int32_t triangle, int corner) {
		const Star star = starOf<globe::KindView>(mesh, triangle, corner);
		if (star == Star::Boundary || !mesh.mesh->hasKinds()) {
			return star;
		}
		// Where both kinds meet, whether it is a corner goes by who asks, as it does round walls.
		const std::uint32_t vertex = mesh.triangle(triangle).v[static_cast<std::size_t>(corner)];
		const auto			isOther = [&](std::int32_t each) { return mesh.isDetailed(each) != mesh.isDetailed(triangle); };
		return corridor::anyAroundVertex(mesh, triangle, vertex, isOther) ? Star::Walls : star;
	}

	// The game's, which reads the mesh only for its planet and to find a triangle.
	template <>
	struct PathSurface<globe::KindView> : PathSurface<globe::NavView> {
		using Base = PathSurface<globe::NavView>;

		PathSurface(const globe::KindView& mesh, const globe::Place& start)
			: Base(mesh.mesh->planetOnly().view(), start) {}

		const globe::KindView& reading(const globe::KindView& mesh) const { return mesh; }

		// Base::locate over the other mesh.
		static std::int32_t locate(const globe::KindView& mesh, const globe::Place& place);
	};

	std::int32_t PathSurface<globe::KindView>::locate(const globe::KindView& mesh, const globe::Place& place) {
		constexpr double   kRoundingMillimeters = 3.0 * std::numbers::sqrt2 / 2.0;
		const std::int32_t holding = mesh.locate(place);
		if (holding >= 0 && isFloorFace(mesh.triangle(holding))) {
			return holding;
		}
		using Corners = std::array<globe::Place, 3>;
		std::int32_t					  best = holding;
		std::tuple<bool, double, Corners> bestRank{
			true, holding >= 0 ? -1.0 : std::numeric_limits<double>::infinity(), {place, place, place}
		};
		const globe::Planet&	  planet = mesh.mesh->globe();
		const globe::PlainVector3 spot = spotOf(planet, place);
		const globe::SpaceBox	  round = boxAt(planet, directionOf(place)).grown(static_cast<std::int64_t>(kRoundingMillimeters) + 1);
		for (const std::int32_t triangle : mesh.mesh->trianglesNear(round)) {
			const NavTriangle& face = mesh.triangle(triangle);
			Corners			   corners{mesh.vertex(face.v[0]), mesh.vertex(face.v[1]), mesh.vertex(face.v[2])};
			double			   away = std::numeric_limits<double>::infinity();
			for (std::size_t edge = 0; edge < 3; ++edge) {
				const globe::SpotLine side{spotOf(planet, corners[edge]), spotOf(planet, corners[(edge + 1) % 3])};
				away = std::min(away, side.distanceTo(spot));
			}
			if (away > kRoundingMillimeters) {
				continue;
			}
			std::ranges::sort(corners);
			const std::tuple rank{!isFloorFace(face), away, corners};
			if (rank < bestRank) {
				best = triangle;
				bestRank = rank;
			}
		}
		return best;
	}

} // namespace geometry::nav::search

namespace geometry::nav {

	template class PathSearch<globe::KindView>;

} // namespace geometry::nav

namespace geometry::globe {

	PathResult pathThrough(
		const KindView&			 mesh,
		const Place&			 start,
		const Place&			 goal,
		std::int64_t			 agentRadiusMillimeters,
		const nav::BeliefFilter& belief,
		std::uint32_t			 goalSidePhase
	) {
		// Not pathOver, which asks the labels of all ground whoever it is for.
		nav::PathSearch<KindView> search({start, {goal}, agentRadiusMillimeters, nav::copyBelief(belief), nav::PathLimits{}.maxCost, goalSidePhase});
		search.step(mesh.resolved(), nav::kRunToEnd);
		return search.result();
	}

	std::int32_t standingTriangle(const KindView& mesh, const Place& place, const nav::BeliefFilter& belief) {
		return nav::search::standingOn(mesh.resolved(), place, belief);
	}

} // namespace geometry::globe
