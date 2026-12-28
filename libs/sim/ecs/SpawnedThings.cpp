#include "SpawnedThings.h"

#include "ColliderEntityIndex.h"
#include "World.h"
#include "components/AgentRadius.h"
#include "components/Appearance.h"
#include "components/Location.h"
#include "components/Packaged.h"
#include "components/ResourceStack.h"

#include <assets/AssetRegistry.h>
#include <world/coordinates/WorldGrid.h>

namespace ecs {

	bool isSpawnedThing(const World& world, EntityID entity) {
		return world.hasComponent<Location>(entity) && world.hasComponent<Appearance>(entity) &&
			   !world.hasComponent<ResourceStack>(entity) && !world.hasComponent<AgentRadius>(entity) &&
			   !world.hasComponent<Packaged>(entity);
	}

	bool isSpawnedHarvestable(const World& world, EntityID entity, const assets::AssetRegistry& registry) {
		const Appearance* appearance = world.getComponent<Appearance>(entity);
		return appearance != nullptr && isSpawnedThing(world, entity) &&
			   registry.hasCapability(registry.getDefNameId(appearance->defName), assets::CapabilityType::Harvestable);
	}

	void forEachSpawnedThing(
		const World& world, const std::function<bool(EntityID entity, world::WorldPoint point, const Appearance& appearance)>& visit
	) {
		world.visitEach<Appearance>([&](EntityID entity, const Appearance& appearance) {
			if (!isSpawnedThing(world, entity)) {
				return true;
			}
			return visit(entity, world.getComponent<Location>(entity)->point, appearance);
		});
	}

	void SpawnedHarvestables::refresh(const World& world, const assets::AssetRegistry& registry) {
		// Only what can change who is in the list: an Appearance or Location coming or going (a destroy included), and a
		// crate packed or unpacked in place. A pile's stack, a mover's radius, and a turn are given in the call that makes
		// the entity, with its Appearance, and never taken off it while it lives, so they need no watch of their own; a
		// pile dropped or hauled away is already seen through its Appearance.
		const std::array<uint64_t, 3> now{
			world.revisionOf<Appearance>(),
			world.revisionOf<Location>(),
			world.revisionOf<Packaged>(),
		};
		if (scans > 0 && now == revisions) {
			return;
		}
		++scans;
		revisions = now;
		entries.clear();
		places.clear();
		forEachSpawnedThing(world, [&](EntityID entity, world::WorldPoint point, const Appearance& appearance) {
			const uint32_t defNameId = registry.getDefNameId(appearance.defName);
			if (!registry.hasCapability(defNameId, assets::CapabilityType::Harvestable)) {
				return true;
			}
			places.emplace(placeKey(point, defNameId), entries.size());
			entries.push_back(
				{.entity = entity,
				 .defNameId = defNameId,
				 .point = point,
				 .placed = spawnedPlacement(world, entity, point, appearance),
				 .box = geometry::globe::boxAt(world::WorldGrid::active().planet(), geometry::globe::directionOf(point.place()))}
			);
			return true;
		});
	}

	const SpawnedHarvestables::Entry* SpawnedHarvestables::find(const PlaceKey& target) const {
		const auto found = places.find(target);
		return found != places.end() ? &entries[found->second] : nullptr;
	}

	void SpawnedHarvestables::inBox(world::WorldPoint low, glm::dvec2 size, std::vector<const Entry*>& out) const {
		for (const Entry& entry : entries) {
			const glm::dvec2 from = world::offsetExact(low, entry.point);
			if (from.x >= 0.0 && from.y >= 0.0 && from.x <= size.x && from.y <= size.y) {
				out.push_back(&entry);
			}
		}
	}

} // namespace ecs
