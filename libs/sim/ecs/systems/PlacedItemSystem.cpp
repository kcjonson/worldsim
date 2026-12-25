#include "PlacedItemSystem.h"

#include "NavigationSystem.h"
#include "PlayerVisibilitySystem.h"
#include "UseRoom.h"

#include "../World.h"

#include <assets/AssetRegistry.h>

#include <globe/SpaceGrid.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <array>
#include <vector>

namespace ecs {

	namespace {
		// Holds the ground of the box from `lower` to `upper`, metres in `frame`.
		geometry::globe::SpaceBox groundBox(const world::Frame& frame, glm::vec2 lower, glm::vec2 upper) {
			const std::array corners{
				frame.point(lower).place(), frame.point(glm::vec2{upper.x, lower.y}).place(), frame.point(upper).place(), frame.point(glm::vec2{lower.x, upper.y}).place()
			};
			return geometry::globe::boxRound(world::WorldGrid::active().planet(), corners);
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
		std::vector<geometry::globe::SpaceBox> touched = navigation->takeLandedPatchBoxes();
		for (const auto& [low, high] : index.changedBoxes()) {
			const world::Frame frame = world::Frame::at(low);
			touched.push_back(groundBox(frame, {0.0F, 0.0F}, frame.meters(high)));
		}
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
			const geometry::globe::SpaceBox around = groundBox(entry.frame, entry.useLower - reach, entry.useUpper + reach);
			const bool near = std::ranges::any_of(touched, [&](const geometry::globe::SpaceBox& box) { return box.meets(around); });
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
