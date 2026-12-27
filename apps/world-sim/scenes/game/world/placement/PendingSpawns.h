#pragma once

// Drops and crates asked for from inside a system's view loop (a held tool stowed to free the hands, what a fell leaves
// uncarried, furniture off a station), kept until the tick's deferred edits. Making their entities at once would grow the
// component pools under the live view.

#include <ecs/EntityID.h>
#include <ecs/Goods.h>
#include <ecs/components/ResourceStack.h>
#include <world/coordinates/WorldPoint.h>

#include <string>
#include <utility>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	class PendingSpawns {
	  public:
		/// Crafted furniture, set down as a crate by the station at `station`.
		void addCrate(std::string defName, world::WorldPoint station) {
			spawns.push_back({.crate = std::move(defName), .goods = {}, .at = station, .fallback = station});
		}

		/// Goods to land loose, as DropResourceCallback says, searching in `order`; `keepsOffParts` as dropPiles has it.
		void addDrop(
			ecs::Goods goods, world::WorldPoint at, world::WorldPoint fallback, ecs::DropOrder order = ecs::DropOrder::WideFirst,
			bool keepsOffParts = false
		) {
			spawns.push_back(
				{.crate = {}, .goods = std::move(goods), .at = at, .fallback = fallback, .order = order, .keepsOffParts = keepsOffParts}
			);
		}

		/// Hand over everything queued, oldest first: crate(defName, station) and drop(goods, at, fallback, order,
		/// keepsOffParts).
		template <typename Crate, typename Drop>
		void land(Crate&& crate, Drop&& drop) {
			for (Spawn& spawn : std::exchange(spawns, {})) {
				if (!spawn.crate.empty()) {
					crate(spawn.crate, spawn.at);
				} else {
					drop(std::move(spawn.goods), spawn.at, spawn.fallback, spawn.order, spawn.keepsOffParts);
				}
			}
		}

		/// The unique items queued, which are in no place yet.
		[[nodiscard]] std::vector<ecs::EntityID> uniqueItems() const {
			std::vector<ecs::EntityID> queued;
			for (const Spawn& spawn : spawns) {
				queued.insert(queued.end(), spawn.goods.uniqueItems().begin(), spawn.goods.uniqueItems().end());
			}
			return queued;
		}

		/// The scene is ending, so what is queued never lands: its goods are spent.
		void discard(ecs::World& world) {
			for (Spawn& spawn : std::exchange(spawns, {})) {
				ecs::spend(world, std::move(spawn.goods));
			}
		}

	  private:
		struct Spawn {
			std::string		  crate; ///< empty for a loose drop
			ecs::Goods		  goods;
			world::WorldPoint at;
			world::WorldPoint fallback; ///< where a drop's goods came from
			ecs::DropOrder	  order = ecs::DropOrder::WideFirst;
			bool			  keepsOffParts = false;
		};
		std::vector<Spawn> spawns;
	};

} // namespace world_sim
