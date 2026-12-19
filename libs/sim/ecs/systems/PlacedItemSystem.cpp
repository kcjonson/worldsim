#include "PlacedItemSystem.h"

#include "NavigationSystem.h"
#include "PlayerVisibilitySystem.h"
#include "UseRoom.h"

#include "../World.h"

#include <assets/AssetRegistry.h>

#include <utility>
#include <algorithm>
#include <vector>

namespace ecs {

	namespace {
		// Whether the box from `lower` to `upper` (metres in `frame`) meets `box`.
		bool boxesMeet(const world::Frame& frame, glm::vec2 lower, glm::vec2 upper, const std::pair<world::WorldPoint, world::WorldPoint>& box) {
			const glm::vec2 first = frame.meters(box.first);
			const glm::vec2 second = first + world::offset(box.first, box.second);
			return lower.x <= second.x && upper.x >= first.x && lower.y <= second.y && upper.y >= first.y;
		}
	} // namespace

	void PlacedItemSystem::update(float /*deltaTime*/) {
		if (world == nullptr) {
			return;
		}
		// With no nav system nothing is walked, so nothing is installed, and there is no ground to stand on to test.
		NavigationSystem* navigation = world->tryGetSystem<NavigationSystem>();
		index.refresh(navigation != nullptr ? navigation->colliderEntities() : noObstacles, *world, assets::AssetRegistry::Get());
		if (navigation == nullptr) {
			return;
		}
		std::vector<std::pair<world::WorldPoint, world::WorldPoint>> touched = navigation->takeLandedPatchBoxes();
		touched.insert(touched.end(), index.changedBoxes().begin(), index.changedBoxes().end());
		const PlayerVisibilitySystem* visibility = PlayerVisibilitySystem::gate(*world);
		const std::uint64_t			  epoch = visibility != nullptr ? visibility->epoch() : 0;
		const bool					  seenMoved = epoch != seenEpoch;
		seenEpoch = epoch;
		if (touched.empty() && !seenMoved) {
			return;
		}

		// A box with some margin: a disc reaching into the use area from an obstacle just outside it counts.
		const glm::vec2								 reach{assets::kLargestColonistRadiusMeters, assets::kLargestColonistRadiusMeters};
		std::vector<const PlacedItemIndex::Entry*> due;
		index.forEach([&](const PlacedItemIndex::Entry& entry) {
			if (entry.world.useAreas.empty()) {
				return;
			}
			const glm::vec2 lower = entry.useLower - reach;
			const glm::vec2 upper = entry.useUpper + reach;
			const bool		near = std::ranges::any_of(touched, [&](const auto& box) { return boxesMeet(entry.frame, lower, upper, box); });
			if (near || !entry.judged || (seenMoved && entry.reachesUnexplored)) {
				due.push_back(&entry);
			}
		});
		for (const PlacedItemIndex::Entry* entry : due) {
			const EntityID	  entity = entry->entity;
			const bool		  pending = entry->pending;
			const std::string defName = entry->defName;
			UseVerdict		  verdict = judgeUse({.navigation = *navigation, .items = index, .visibility = visibility, .self = entity}, entry->world, entry->frame, entry->position, entry->turnRadians);
			++judgementCount;
			const UseState				  after = verdict.use;
			const std::optional<UseState> before = index.setUse(entity, pending, after, std::move(verdict.standing), verdict.reachesUnexplored);
			if (after == UseState::Blocked && before.has_value() && *before != UseState::Blocked && !pending && onBlocked) {
				onBlocked(entity, defName);
			}
		}
	}

	bool nowhereToStand(World& world, EntityID entity) {
		const PlacedItemSystem* system = world.tryGetSystem<PlacedItemSystem>();
		if (system == nullptr) {
			return false;
		}
		const PlacedItemIndex::Entry* entry = system->items().find(entity);
		return entry != nullptr && !entry->pending && entry->use == UseState::Blocked;
	}

} // namespace ecs
