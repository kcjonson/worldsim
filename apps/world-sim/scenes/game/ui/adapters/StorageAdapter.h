#pragma once

// What the info panel shows of a placed storage container (docs/design/ui/screens/storage-container.md, Panel).

#include "scenes/game/ui/components/InfoSlot.h"

#include <ecs/ClaimIndex.h>
#include <ecs/EntityID.h>

namespace assets {
	class AssetRegistry;
}

namespace ecs {
	class World;
}

namespace world_sim::adapters {

	[[nodiscard]] StorageFullness storageFullness(const ecs::World& world, ecs::EntityID container);

	/// The summary of the container the panel is on. What it holds and is short of is read on every call. What is on its way
	/// takes every colonist's claims, so it is counted 5 times a second, and at once when the rest of the summary changes: a
	/// delivery is never shown both in the container and on its way.
	class StorageSummaryModel {
	  public:
		/// How full `container` is, what is in it, and what it is short of, at `nowMs` on a clock that only goes forward.
		[[nodiscard]] StorageSlot
		refresh(ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID container, double nowMs);

	  private:
		ecs::ClaimIndex claims; // rebuilt at each count, kept so its storage stays warm
		ecs::EntityID	counted = ecs::kInvalidEntity;
		double			countedAtMs = 0.0;
		StorageSlot		uncounted; // the summary at the last count, before what is on its way went in
		StorageSlot		summary;
	};

} // namespace world_sim::adapters
