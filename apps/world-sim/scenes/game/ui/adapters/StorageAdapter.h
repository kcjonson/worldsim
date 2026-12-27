#pragma once

// What the info panel and the storage container dialog count in a placed storage container
// (docs/design/ui/screens/storage-container.md).

#include "scenes/game/ui/components/InfoSlot.h"

#include <assets/AssetDefinition.h>
#include <ecs/ClaimIndex.h>
#include <ecs/EntityID.h>
#include <ecs/components/Inventory.h>

#include <cstdint>
#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {
	class World;
}

namespace world_sim::adapters {

	[[nodiscard]] StorageFullness storageFullness(const ecs::World& world, ecs::EntityID container);

	/// What is on its way to a container. It takes every colonist's claims, so it is counted 5 times a second, and at once when
	/// what is in the container changes: a delivery is never shown both in the container and on its way. The counts fall on the
	/// clock's own fifths, so two of these refreshed in one frame agree.
	class StorageArrivals {
	  public:
		/// Called every frame, at `nowMs` on a clock that only goes forward. Nothing is counted, and nothing reads as on its
		/// way, while `isShown` is false: the caller has no place for it.
		void refresh(ecs::World& world, ecs::EntityID container, bool isShown, double nowMs);

		[[nodiscard]] std::uint32_t ofItem(const assets::AssetRegistry& registry, const std::string& defName) const;
		/// Everything under it together.
		[[nodiscard]] std::uint32_t ofCategory(const assets::AssetRegistry& registry, assets::ItemCategory category) const;

	  private:
		struct SeenStack {
			std::string	  defName;
			std::uint32_t quantity = 0;
		};

		ecs::ClaimIndex		   claims; // rebuilt at each count, kept so its storage stays warm
		std::uint64_t		   root = 0; // the container's storage goal; 0 for none, and nothing on its way
		ecs::EntityID		   counted = ecs::kInvalidEntity;
		std::int64_t		   countedFifth = -1;
		std::vector<SeenStack> seen;
	};

	/// The summary of the container the panel is on.
	class StorageSummaryModel {
	  public:
		/// How full `container` is, what is in it, and what it is short of, at `nowMs` on a clock that only goes forward.
		[[nodiscard]] StorageSlot
		refresh(ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID container, double nowMs);

	  private:
		StorageArrivals arrivals;
	};

} // namespace world_sim::adapters
