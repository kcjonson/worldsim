#pragma once

#include <nav/MeshComponents.h>
#include <world/coordinates/WorldPoint.h>

#include "../EntityID.h"

#include <cstddef>
#include <cstdint>
#include <optional>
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
	/// joined to his, with no built wall between the two. A wall with no such place, being too short to have one clear of the
	/// wall it leaves, has its ends, stood close beside; failing those, a site is stood beside at its centre on whichever side of a wall there is
	/// room. Without a mesh, the nearest point alone. Empty for a site that takes no deliveries anywhere, and when he can
	/// stand at none.
	[[nodiscard]] std::vector<world::WorldPoint> deliveryStands(
		const World&						   world,
		const construction::ConstructionWorld* topology,
		const NavigationSystem*				   navigation,
		EntityID							   site,
		world::WorldPoint					   centre,
		const Deliverer&					   who,
		std::size_t							   most
	);

	/// The first of deliveryStands, for the asking at every decision: the point of the site nearest the asker is looked at
	/// first, and the rest only when he can't stand there. A site with none for whoever stands on some ground is kept as such
	/// until the mesh, the construction, or a lock changes, and is not gone over again meanwhile.
	class DeliveryReach {
	  public:
		[[nodiscard]] std::optional<world::WorldPoint> nearestStand(
			const World&						   world,
			const construction::ConstructionWorld* topology,
			const NavigationSystem&				   navigation,
			EntityID							   site,
			world::WorldPoint					   centre,
			const Deliverer&					   who
		);

		/// Times a site was gone over whole since construction. Tests read it.
		[[nodiscard]] std::uint64_t scans() const { return scanCount; }

	  private:
		struct ReadFrom {
			std::uint64_t						   meshEpoch = 0;
			const construction::ConstructionWorld* topology = nullptr;
			std::uint64_t						   topologyVersion = 0;
			std::uint64_t						   closedDoors = 0; // NavigationSystem::closedDoorsRevision

			bool operator==(const ReadFrom&) const = default;
		};
		struct Asked {
			EntityID					  site = kInvalidEntity;
			world::WorldPoint			  centre;
			geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
			float						  radiusMeters = 0.0F;

			bool operator==(const Asked&) const = default;
		};

		ReadFrom		   readFrom;
		std::vector<Asked> outOfReach;
		std::uint64_t	   scanCount = 0;
	};

} // namespace ecs
