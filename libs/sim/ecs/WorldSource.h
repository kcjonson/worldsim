#pragma once

// The world side of ActionSystem's take-source callback: what a completing harvest or pickup finds
// standing where its source was, and how it leaves it. World-gen flora live in the placement index;
// runtime-spawned harvestables (dev spawns, future saplings) are ECS entities with an Appearance.
// The game and the tests both wire this, so there is one definition of "the source is still there",
// and of how a loose pile enters and leaves the pile index a pickup finds it by.

#include "EntityID.h"
#include "PlaceKey.h"
#include "systems/ActionSystem.h"

#include <assets/placement/SpatialIndex.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
	class PlacementExecutor;
}

namespace ecs {

	class World;
	struct Appearance;

	/// When the source `defNameId` (interned, AssetRegistry::getDefNameId) at `at` is ready to give again while it regrows from a cut, or nullopt when
	/// it is ready at `now`, a time on the world's simulation clock (simulationSeconds). The one answer to "is this
	/// source ready": the decision asks it of the sources a colonist remembers, and takeWorldSource of the
	/// one it takes.
	[[nodiscard]] std::optional<double>
	worldSourceRegrowingUntil(assets::PlacementExecutor& placement, uint32_t defNameId, world::WorldPoint at, double now);

	/// Make `entity`, already spawned at `position` with the item's Appearance, a loose pile of
	/// `quantity` x `defNameId` and file it in the ActionSystem's pile index.
	void makeLoosePile(World& world, EntityID entity, uint32_t defNameId, world::WorldPoint position, uint32_t quantity);

	/// Destroy a world entity outside any view (the deferred removal drain, a dev kill), taking it out
	/// of the pile index first if it is a pile.
	void destroyWorldEntity(World& world, EntityID entity);

	/// Take the source `defName` at `at` from the world and report what it was just before: Gone if
	/// neither the placement index nor a live spawned entity holds it (a loose pile, a ResourceStack,
	/// never counts: piles are LoosePileIndex's), OnCooldown if it stands but is
	/// regrowing, Ready otherwise. Remove takes a placed source out of the index at once and queues a
	/// spawned one on `pendingRemoval` (the caller destroys it after the update, never inside a view),
	/// erasing its cooldown and resource pool either way; a spawned entity already queued there reads
	/// as Gone. Regrow starts its regrowth, `regrowthSeconds` on the simulation clock, unless one is
	/// running. Keep changes nothing.
	[[nodiscard]] ActionSystem::SourceState takeWorldSource(
		assets::PlacementExecutor& placement,
		World&					   world,
		std::vector<EntityID>&	   pendingRemoval,
		const std::string&		   defName,
		world::WorldPoint		   at,
		ActionSystem::SourceTake   take,
		float					   regrowthSeconds
	);

	/// Whether `entity`, drawn as `appearance`, is a spawned harvestable: an ECS thing on the ground whose def is
	/// harvestable (a dev spawn, a future sapling), never a loose pile, a mover, or a crate.
	[[nodiscard]] bool
	isSpawnedHarvestable(const World& world, EntityID entity, const Appearance& appearance, const assets::AssetRegistry& registry);

	/// A spawned harvestable as the placement executor would hold it (spawnedPlacement), with its entity.
	struct SpawnedHarvestable {
		EntityID			 entity = kInvalidEntity;
		assets::PlacedEntity placed;
	};

	/// Every spawned harvestable whose point lies in the box from `low`, `size` metres east and north, edges included,
	/// appended to `out` in pool order. A walk of the drawn entities: spawning makes a handful, never the placed thousands.
	void spawnedHarvestablesIn(
		const World& world, const assets::AssetRegistry& registry, world::WorldPoint low, glm::dvec2 size, std::vector<SpawnedHarvestable>& out
	);

	/// Whether a spawned harvestable stands at the place `target` names (its cell and def), as a mark or a memory keys it.
	[[nodiscard]] bool spawnedHarvestableAt(const World& world, const assets::AssetRegistry& registry, const PlaceKey& target);

} // namespace ecs
