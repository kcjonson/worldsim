#pragma once

// Where the player last saw each hunted creature (colony-orders.md, How a mark looks): its sprite's top, which its hunt
// badge stands over. The top follows the creature as drawn while it is in sight and holds while it is not, so the badge tells
// nothing of where the creature has gone, or whether it is simulated at all; a mark on a creature never seen has no top, and
// no badge, until a colonist first sees it. A held badge is the player's own handle on his mark, so the order tools find the
// creature by it, simulated or not (OrderTool.h, orderCreature). Selection goes by the entity, so a click on it with no tool on
// selects the creature while it is simulated and nothing otherwise. Kept by the game scene, beside what draws the badges, not in the sim.

#include "scenes/game/world/PlayerSight.h"

#include <ecs/AnimalKey.h>
#include <ecs/EntityID.h>
#include <ecs/MarkRegistry.h>
#include <ecs/World.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPoint.h>
#include <world/rendering/DrawnMovers.h>
#include <world/rendering/TemplateBounds.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace world_sim {

	/// A hunted creature's badge top carried a frame on from `last`: its sprite's top while it lives, is drawn (has an
	/// Appearance), and stands in sight, and `last` otherwise. `movers` has where it is drawn; sprite boxes are read
	/// through `boxes`; `ground` is the camera's.
	[[nodiscard]] std::optional<world::WorldPoint> followSighting(
		std::optional<world::WorldPoint> last, const ecs::World& world, const worldview::DrawnMovers& movers, ecs::EntityID creature,
		const PlayerSight& sight, worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground
	);

	/// Where a badge draws on the screen: the camera and view it is drawn through, and logical px per ui px.
	struct BadgeScreen {
		const world::WorldCamera& camera;
		int						  viewportW = 0;
		int						  viewportH = 0;
		float					  pixelsPerMeter = 0.0F;
		float					  uiScale = 1.0F;
	};

	class HuntSightings {
	  public:
		/// Carries the top of every creature a mark is on a frame on (followSighting), sprite boxes read through `boxes`;
		/// a top goes with its mark. Out of sight it holds over where the creature truly stood when last in sight, which the
		/// picture may not have reached. The marks are walked only when their version moves; a frame walks the hunted
		/// creatures alone.
		void update(
			const ecs::World& world, const worldview::DrawnMovers& movers, const ecs::MarkRegistry& marks, const PlayerSight& sight,
			worldview::TemplateBoundsCache& boxes, const world::GroundTurn& ground
		);

		/// The top `creature`'s badge stands on; none while no mark is on it, or before the player first saw it.
		[[nodiscard]] std::optional<world::WorldPoint> lastSeen(const ecs::AnimalKey& creature) const;

		/// The marked creatures out of sight, simulated or not, whose held badge is under `at` (logical px), nearest first. A
		/// held badge merged into a cluster is found by its own place, not the cluster's (a drag over the cluster finds them
		/// all).
		[[nodiscard]] std::vector<ecs::AnimalKey> heldBadgesUnder(
			glm::vec2 at, const BadgeScreen& screen, const ecs::World& world, const worldview::DrawnMovers& movers, const PlayerSight& sight
		) const;

	  private:
		struct Top {
			std::optional<world::WorldPoint> badge;
			std::optional<world::WorldPoint> held; // the badge's once out of sight
		};
		std::map<ecs::AnimalKey, Top> tops;
		std::optional<uint64_t>		  marksVersion;
	};

} // namespace world_sim
