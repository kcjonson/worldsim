#pragma once

// Where what is carried off a site being cleared is set down: the nearest edge of the site, or past the site beside it.

#include "GoalTaskRegistry.h"

#include <world/coordinates/WorldPoint.h>

#include <optional>
#include <span>

namespace construction {
	class ConstructionWorld;
} // namespace construction

namespace ecs {

	class NavigationSystem;

	/// The ground nearest `from`, `margin` past the outline of one of `sites`, to set down what lies there: outside every
	/// site, the holes in one included, as a courtyard is shut in once its walls stand. With a nav mesh it is ground a mover
	/// can stand on, connected to `from`'s. With no built wall between where there is such ground, failing that past a wall.
	/// With `offFloors`, ground on a built floor comes after all of that. None when no edge has any.
	[[nodiscard]] std::optional<world::WorldPoint> groundOffSites(
		const world::WorldPoint&				 from,
		std::span<const FootprintBounds>		 sites,
		const construction::ConstructionWorld&	 constructionWorld,
		const NavigationSystem*					 navigation,
		float									 margin,
		bool									 offFloors
	);

} // namespace ecs
