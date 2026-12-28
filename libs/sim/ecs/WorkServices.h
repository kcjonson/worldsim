#pragma once

// The engine services colony work is decided through, asked by whoever offers work toward a root goal (the work
// entries' options and their chains): the `for_goal` and `carried` amounts, where a leg of a gathering ranks, and the
// destination reach test. See /docs/technical/queries-and-chains.md (Engine services) and
// /docs/technical/task-claims.md (Availability, Batching).

#include "EntityID.h"

#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Inventory;
	struct GoodsBound;
	struct Task;

	/// `amount` net of `cargo`, the goods the colonist already carries toward the root: what a root still wants of him
	/// once his own goods are counted on their way, or the room a storage container has beside them.
	[[nodiscard]] constexpr uint32_t netOfOwnCargo(uint32_t amount, uint32_t cargo) {
		return amount > cargo ? amount - cargo : 0U;
	}

	/// What bounds the `for_goal` amount, each already net of what others' claims take. An unbounded term is left at its
	/// default.
	struct ForGoalBounds {
		/// The amount still wanted: the root's available need, or a storage container's ask, which the caller nets of
		/// his own cargo (netOfOwnCargo) where its rule does.
		uint32_t need = 0;
		/// What the source has left for him: a pile's or a storage container's share, or the most a cut gives.
		uint32_t source = std::numeric_limits<uint32_t>::max();
		/// What the destination still takes: a storage container's room net of others' inbound.
		uint32_t destination = std::numeric_limits<uint32_t>::max();
		/// What one take lifts now (pickupUnitsThatFit).
		uint32_t carry = std::numeric_limits<uint32_t>::max();
	};

	/// The `for_goal` amount: the smallest of its bounds.
	[[nodiscard]] constexpr uint32_t forGoalAmount(const ForGoalBounds& bounds) {
		return std::min(std::min(bounds.need, bounds.source), std::min(bounds.destination, bounds.carry));
	}

	/// The goods the colonist carries of `item` that he may deliver toward `root`: all he holds of anything he does not
	/// carry as his own; of his food and tools, only what his task or suspended record carries toward that root
	/// (cargoToward).
	[[nodiscard]] uint32_t
	carriedToward(const World& world, const Task& task, const Inventory& inventory, const assets::AssetRegistry& registry, uint64_t root, uint32_t item);

	/// The `carried` amount a carry-in delivers: his `cargo` toward the root (carriedToward), no more than the root
	/// still wants net of others' in-flight (`available`), and, toward a storage container, no more than
	/// `containerRoom()`, its room net of others' inbound, asked only while some is wanted.
	template <typename ContainerRoom>
	[[nodiscard]] uint32_t carriedAmount(uint32_t cargo, uint32_t available, bool toContainer, ContainerRoom&& containerRoom) {
		const uint32_t quantity = std::min(cargo, available);
		return toContainer && quantity > 0 ? std::min(quantity, containerRoom()) : quantity;
	}

	/// Has the colonist chosen to walk his goods of `item` to `root`, on the running chain (Task::deliveryChosen) or with the rest
	/// of the load it is part of? He has from the take where he pulled them for it (Task::pulledFrom), a need he left them for or
	/// not.
	[[nodiscard]] bool deliveringTo(const Task& task, uint64_t root, uint32_t item);

	/// Where the goods of `item` he holds for storage are bound, whatever became of the work that brought them: his running
	/// chain's, his record's, or noted as abandoned. None for goods that were for a craft or a build site.
	[[nodiscard]] std::optional<GoodsBound> boundForStorage(const Task& task, uint32_t item);

	/// The storage container those are bound for (GoodsBound::boundFor), if any.
	[[nodiscard]] EntityID containerBoundFor(const Task& task, uint32_t item);

	/// `task` runs a work chain on its delivery of goods: a carry-in, or past its take of them (a pile pickup, a cut, a
	/// pull's withdraw). Kept by a decision, it is the delivery he has chosen (Task::deliveryChosen).
	[[nodiscard]] bool onWorkDelivery(const Task& task);

	/// The entity a task's goods go to: a chain's destination; 0 for any other task.
	[[nodiscard]] uint64_t deliveryDestination(const Task& task);

	/// Is the colonist gathering for `root` and `item`: does his task or suspended record carry goods toward it, while he
	/// has not chosen to walk them in? Once he has, he is delivering them, not gathering.
	[[nodiscard]] bool gathersFor(const Task& task, uint64_t root, uint32_t item);

	/// The legs of a gathering (task-claims.md, Batching). A fetch out of storage toward anything but another
	/// storage container is a Pile.
	enum class GatheringLeg : uint8_t { Cut, Pile, CarryIn };

	/// Where an option stands in a gathering, within its rung (EvaluatedOption::gatheringRank).
	constexpr int8_t kGatheringRankHaulsHisTool = -2;  // a haul of the tool a cut open to him would fetch
	constexpr int8_t kGatheringRankDearerSource = -1;  // a cut or a pile some other way to the goods beats
	constexpr int8_t kGatheringRankTopUp = 1;		   // the source he adds to his goods from before walking them in
	constexpr int8_t kGatheringRankBringsIn = 1;	   // the carry-in in its place, once he adds no more
	constexpr int8_t kGatheringRankChosenDelivery = 2; // the carry-in the colonist has chosen to walk

	/// What a leg's rank depends on.
	struct GatheringStanding {
		/// A cut or a pile: the one the colonist, gathering for its root and item (gathersFor), tops his trip up from.
		bool topsUp = false;
		/// A cut or a pile: another costs him less, or walking in first and coming back does. Not a cut he would set out for
		/// whose row he puts before every cheaper one's: the score decides between those. The source a trip into storage
		/// ends without, for other work, too.
		bool dearer = false;
		/// A carry-in: the delivery he has chosen to walk, to this destination.
		bool deliveryChosen = false;
		/// A carry-in into storage: he adds no more to what he gathers, with nothing worth adding or other work before it.
		bool addsNoMore = false;
	};

	/// The gathering rank of a leg: the chosen carry-in first, then the source that tops his trip up or the
	/// carry-in once none does, then anything no leg of a trip, the cheapest source of a fresh trip, and a carry-in not chosen
	/// yet, then every dearer source.
	[[nodiscard]] constexpr int8_t gatheringRank(GatheringLeg leg, const GatheringStanding& standing) {
		if (leg == GatheringLeg::CarryIn) {
			return standing.deliveryChosen ? kGatheringRankChosenDelivery : standing.addsNoMore ? kGatheringRankBringsIn : int8_t{0};
		}
		return standing.topsUp ? kGatheringRankTopUp : standing.dearer ? kGatheringRankDearerSource : int8_t{0};
	}

	/// The destination reach test, at selection: whether the place a work option's goods go (a storage container, a build
	/// site, a crafting station) may be walked to once its first target, `source`, is reached. A destination at the source
	/// is not tested again; any other is tested by `reachable` (no route found no known way to it, and he is connected to
	/// where a route to it ends).
	template <typename Reachable>
	[[nodiscard]] bool destinationReachable(world::WorldPoint destination, std::optional<world::WorldPoint> source, Reachable&& reachable) {
		return source == destination || reachable(destination);
	}

} // namespace ecs
