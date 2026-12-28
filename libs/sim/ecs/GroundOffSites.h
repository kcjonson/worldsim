#pragma once

// Where what is carried off a site being cleared is set down: the nearest edge of the site, or past the site beside it.

#include "GoalTaskRegistry.h"

#include <world/coordinates/WorldPoint.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace construction {
	class ConstructionWorld;
} // namespace construction

namespace ecs {

	class NavigationSystem;

	/// `sitesToAvoid` made ready once for all that is to be set down off them, while they and the floors stay as they are.
	class GroundOffSites {
	  public:
		GroundOffSites(
			std::span<const FootprintBounds>	   sitesToAvoid,
			const construction::ConstructionWorld& constructionWorld,
			float								   margin,
			bool								   offFloors
		);

		/// The ground nearest `from`, the margin past the outline of one of the sites, to set down what lies there: outside
		/// every site, the holes in one included, as a courtyard is shut in once its walls stand. With a nav mesh it is ground
		/// a mover can stand on, connected to `from`'s. With no built wall between where there is such ground, failing that
		/// past a wall. With `offFloors`, ground on a built floor comes after all of that. None when no edge has any.
		[[nodiscard]] std::optional<world::WorldPoint> nearest(const world::WorldPoint& from, const NavigationSystem* navigation) const;

	  private:
		struct Edge {
			geometry::Vec2i64 start;
			geometry::Vec2i64 end;
		};
		/// The margin past an edge.
		struct PastEdge {
			glm::dvec2						 push; // outward, in millimetres
			std::array<world::WorldPoint, 2> ends;
		};
		/// A few edges that follow one another, and the box round them in the outline's millimetres.
		struct Run {
			std::size_t		  first = 0;
			std::size_t		  end = 0;
			geometry::Vec2i64 lowest;
			geometry::Vec2i64 highest;
			// Every spot past these edges is within reachMeters of the middle. Only a site's runs have them.
			world::WorldPoint middle;
			double			  reachMeters = 0.0;
		};
		struct Outline {
			explicit Outline(FootprintBounds ground);

			FootprintBounds		  bounds;
			std::vector<Edge>	  edges; // the holes' too, none without length
			std::vector<Run>	  runs;
			std::vector<PastEdge> pastEdges; // a site's, one an edge
		};
		class SpotsNearestFirst;

		/// Whether FootprintBounds::nearestOutside leaves `at` where it is.
		[[nodiscard]] static bool isClearOf(const Outline& ground, const world::WorldPoint& at, float clearMeters);

		std::vector<Outline> sites;
		std::vector<Outline> floors;
		float				 margin = 0.0F;
	};

} // namespace ecs
