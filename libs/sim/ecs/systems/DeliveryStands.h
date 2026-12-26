#pragma once

#include <nav/MeshComponents.h>
#include <world/coordinates/WorldPoint.h>

#include "../EntityID.h"

#include <cstddef>
#include <vector>

// Where a colonist stands to put materials on a build site (task-claims.md, Where a delivery is put down).

namespace construction {
	class ConstructionWorld;
}

namespace ecs {

	class NavigationSystem;
	class World;

	/// Whoever brings the goods.
	struct Deliverer {
		world::WorldPoint			  position;
		geometry::nav::ComponentLabel label = geometry::nav::kNoComponent; // of the ground he stands on
		float						  radiusMeters = 0.0F;
	};

	/// Whether materials for `site` may be put down anywhere in its area: a foundation or a wall still to be built. An opening
	/// takes its own at its one place.
	[[nodiscard]] bool takesDeliveriesAnywhere(const World& world, EntityID site);

	/// Up to `most` places `who` may put goods down for `site`, nearest him by straight line first and `centre`, the site's own
	/// place, last: just himself when he is on the foundation already, else the nearest point of its area, points round its
	/// edges and its holes' (along a wall, its line), and `centre`. Each is where he stands to reach it (routeEndAt), on ground
	/// joined to his, with no built wall between the two. Without a mesh, the nearest point alone. Empty for a site that
	/// takes no deliveries anywhere, and when he can stand at none.
	[[nodiscard]] std::vector<world::WorldPoint> deliveryStands(
		const World&						   world,
		const construction::ConstructionWorld* topology,
		const NavigationSystem*				   navigation,
		EntityID							   site,
		world::WorldPoint					   centre,
		const Deliverer&					   who,
		std::size_t							   most
	);

} // namespace ecs
