#pragma once

// The goods a colonist could fetch for colony work, read alike by the goal systems, the work options, and the dialogs, so
// what the player is told is in stock is what a colonist would go and get. See
// /docs/technical/crafting-provisioning-architecture.md (Provisioning model).

#include <queries/QueryEvaluator.h>

#include <cstdint>
#include <unordered_set>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;

	/// How many of the `held` units of `item` in `storageContainer` colony work may take: those beyond the minimum its own
	/// rules keep.
	[[nodiscard]] uint32_t
	unitsAboveMinimum(const World& world, const assets::AssetRegistry& registry, EntityID storageContainer, uint32_t item, uint32_t held);

	/// Every storage container and item a colonist could fetch for colony work now, each with the units it may give up: one the
	/// colony knows, set up, with room to stand at it, holding more than its own minimum of shared goods.
	[[nodiscard]] std::vector<queries::KnownStorageContainer> collectFetchableStores(World& world, const assets::AssetRegistry& registry);

	/// The items, by defNameId, some colony member remembers lying loose. One lying there that is somebody's is no source.
	[[nodiscard]] std::unordered_set<uint32_t> collectLooseSources(World& world);

	/// The owner of each `item` the colony knows of, lying loose, in a storage container, or on one of them, when every one
	/// is somebody's; empty when it knows of none or one is shared.
	[[nodiscard]] std::vector<EntityID> ownersOfEveryKnown(World& world, const assets::AssetRegistry& registry, uint32_t item);

	/// The items, by defNameId, a colonist could fetch for a destination that is no storage container: lying loose, or in a
	/// storage container whatever its priority. What a crafting station holds is that station's.
	[[nodiscard]] std::unordered_set<uint32_t> collectColonyStock(World& world, const assets::AssetRegistry& registry);

} // namespace ecs
