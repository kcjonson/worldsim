#pragma once

// Whether a colonist can use an item from its use areas, and where he stands to (rotatable-placed-items 4.2, 12): the
// room test with its placement and afterwards inputs. The ground is the nav mesh's (walkable ground, water, built
// walls, installed obstacles); the item's own collider, the pending install targets, and installed items whose rings
// are not in the mesh yet come from PlacedItemIndex, which nav never reads; placement adds the ghost's collider and the
// blueprint walls. Ground the player has not seen, or not meshed, is never stood on.

#include "../EntityID.h"
#include "../PlaceKey.h"
#include "../PlacedItemIndex.h"
#include "../TargetIdentity.h"

#include <nav/MeshComponents.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <optional>
#include <vector>

namespace ecs {

	class NavigationSystem;
	class PlayerVisibilitySystem;
	class World;
	struct SourceReachMemo;

	struct UseVerdict {
		UseState			   use = UseState::Usable;
		assets::StandingRegion standing;
		/// Some use area ground is unseen or not meshed: the verdict may change as the player sees more.
		bool reachesUnexplored = false;
	};

	/// What judgeUse reads beyond the item.
	struct UseInputs {
		const NavigationSystem&			   navigation;
		const PlacedItemIndex&			   items;
		/// Null takes all ground as seen (the dev verbs, a revealed map).
		const PlayerVisibilitySystem*	   visibility = nullptr;
		/// Obstacles the index and the mesh don't hold: a ghost's collider, the walls at placement (rings in metres in the frame
		/// the item is judged in).
		std::vector<std::vector<glm::vec2>> extraObstacles;
		/// Left out of the obstacles, and the ground under its rings read as open: the item itself, an item being moved.
		EntityID self = kInvalidEntity;
		EntityID ignore = kInvalidEntity;
	};

	/// The use state and standing region of the item whose outlines are `outlines` (metres in `frame`), at `position` and
	/// `turnRadians`, the standing region in `frame` too: its use areas less what no one may stand on, its own collider included, eroded by
	/// kLargestColonistRadiusMeters. Usable for an item with no use area. Unexplored when there is no room on seen,
	/// meshed ground but would be with every unseen and unmeshed place taken as open; Blocked otherwise.
	[[nodiscard]] UseVerdict
	judgeUse(const UseInputs& inputs, const ItemOutlines& outlines, const world::Frame& frame, world::WorldPoint position, float turnRadians);

	/// Where a colonist at `from` stands to use an item whose standing region is `region` (in `frame`): the point of the region
	/// nearest `from` by straight line among its pieces on mesh faces labelled `label` (each piece is one stretch of
	/// open ground, so in one component), taken NavigationSystem::kStandMarginMeters in from its edge; kNoComponent takes
	/// any piece. nullopt when no piece has that label.
	[[nodiscard]] std::optional<world::WorldPoint> standPointIn(const NavigationSystem& navigation, const world::Frame& frame, const assets::StandingRegion& region,
															  world::WorldPoint from, geometry::nav::ComponentLabel label);

	/// Where a route from `from` (a mover of `radius` on component `his`) to `target` ends when he is joined to it, with
	/// no route search: for an item used from its use areas (`usedItem`, else null), its stand point in them on his
	/// component; for anything else on meshed ground, the stand point beside it (NavigationSystem::standPointsBeside: where
	/// his disc fits by floor against a wall, beside a placed obstacle, either side of a built wall) when that is on his
	/// component. nullopt: no known way, or nowhere to stand. The AI's and the query evaluator's one answer.
	[[nodiscard]] std::optional<world::WorldPoint> routeEndAt(const NavigationSystem& navigation, const PlacedItemIndex::Entry* usedItem,
															  world::WorldPoint from, geometry::nav::ComponentLabel his, float radius,
															  world::WorldPoint target);

	/// Whether one whose routes found what `memo` holds knows no way to what is filed under `target` (a route verdict's key): a
	/// route found none, or it is a thing or a storage container past all the ground he can get to, by more than he would stand
	/// from it. A creature moves, and a site, filed under its point alone, is worked from all round: a route alone tells there.
	[[nodiscard]] bool knowsNoWayTo(const SourceReachMemo& memo, const NavigationSystem* navigation, const PlaceKey& target);

	/// The same of a target at `at`. A storage container or a station named as an entity has its verdicts under its point alone,
	/// but is a thing in one place, so one past his ground is told of too.
	[[nodiscard]] bool knowsNoWayTo(const World& world, const SourceReachMemo& memo, const NavigationSystem* navigation, const TargetIdentity& target,
									world::WorldPoint at);

	/// Whether that says nothing yet of the way to `target`: he is joined to nothing himself, as inside a placed obstacle, or
	/// the ground to stand on there isn't meshed.
	[[nodiscard]] bool isRouteEndUnknown(
		const NavigationSystem& navigation, const PlacedItemIndex::Entry* usedItem, geometry::nav::ComponentLabel his, world::WorldPoint target
	);

} // namespace ecs
