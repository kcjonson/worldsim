#pragma once

// Where what is carried off a site being cleared is set down: the nearest edge of the site, or past the site beside it.

#include "GoalTaskRegistry.h"

#include <world/coordinates/WorldPoint.h>

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace construction {
	class ConstructionWorld;
} // namespace construction

namespace ecs {

	class NavigationSystem;

	/// `sites` made ready once for all that is to be set down off them, while they and the floors stay as they are.
	class GroundOffSites {
	  public:
		GroundOffSites(
			std::span<const FootprintBounds>	   sites,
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
			geometry::Vec2i64				 start;
			geometry::Vec2i64				 end;
			glm::dvec2						 push; // the margin, outward, in millimetres
			std::array<world::WorldPoint, 2> pastEnds;
		};
		struct Outline {
			FootprintBounds	  bounds;
			std::vector<Edge> edges;
		};

		std::vector<Outline>		 outlines;
		std::vector<FootprintBounds> floors;
		float						 margin = 0.0F;
	};

} // namespace ecs
