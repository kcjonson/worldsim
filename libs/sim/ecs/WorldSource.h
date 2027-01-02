#pragma once

// The world side of ActionSystem's take-source callback: what a completing harvest or pickup finds
// standing where its source was, and how it leaves it. World-gen flora live in the placement index;
// runtime-spawned harvestables (dev spawns, future saplings) are ECS entities with an Appearance.
// The game and the tests both wire this, so there is one definition of "the source is still there",
// and of how a loose pile enters and leaves the pile index a pickup finds it by.

#include "EntityID.h"
#include "Goods.h"
#include "PlaceKey.h"
#include "systems/ActionSystem.h"

#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace assets {
	class PlacementExecutor;
}

namespace ecs {

	class World;
	struct ResourceStack;

	/// When the source `defNameId` (interned, AssetRegistry::getDefNameId) at `at` is ready to give again while it regrows from a cut, or nullopt when
	/// it is ready at `now`, a time on the world's simulation clock (simulationSeconds). The one answer to "is this
	/// source ready": the decision asks it of the sources a colonist remembers, and takeWorldSource of the
	/// one it takes.
	[[nodiscard]] std::optional<double>
	worldSourceRegrowingUntil(assets::PlacementExecutor& placement, uint32_t defNameId, world::WorldPoint at, double now);

	/// Make `entity`, already spawned at `position` with the item's Appearance, a loose pile of `goods` and file it in
	/// the ActionSystem's pile index. The owner of a tool laid so knows where it lies.
	void makeLoosePile(World& world, EntityID entity, world::WorldPoint position, Goods goods);

	/// Up to `quantity` units off a loose pile of `defName`. The caller destroys a pile this leaves at zero.
	Goods liftFromPile(ResourceStack& pile, const std::string& defName, uint32_t quantity);

	/// Put `goods`, the pile's own item, on a loose pile; its stack size is the caller's to keep.
	void layOnPile(ResourceStack& pile, Goods goods);

	/// A pile of `defNameId` has landed at `position`, let go by whoever stands at `droppedFrom`: each colonist there knows
	/// of it at once. Sight looks at a colonist one update in three, and until it did, the goods he had just put down would
	/// be neither claimed nor known, and he would set out to cut the same again.
	void rememberLandedPile(World& world, uint32_t defNameId, world::WorldPoint position, world::WorldPoint droppedFrom);

	/// The thing is gone, and with it any work done on cutting it.
	void forgetCutWork(World& world, const PlaceKey& thing);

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

} // namespace ecs
