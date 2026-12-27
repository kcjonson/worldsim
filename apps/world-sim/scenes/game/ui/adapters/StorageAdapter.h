#pragma once

// What the info panel shows of a placed storage container (docs/design/ui/screens/storage-container.md, Panel).

#include "scenes/game/ui/components/InfoSlot.h"

#include <ecs/EntityID.h>

namespace assets {
	class AssetRegistry;
}

namespace ecs {
	class ClaimIndex;
	class World;
} // namespace ecs

namespace world_sim::adapters {

	/// How full `container` is, what is in it, and what it is short of. `claims` is rebuilt from the world when it is short of
	/// something, for what is on its way; the caller keeps it so its storage stays warm.
	[[nodiscard]] StorageSlot
	storageSummary(ecs::World& world, const assets::AssetRegistry& registry, ecs::ClaimIndex& claims, ecs::EntityID container);

} // namespace world_sim::adapters
