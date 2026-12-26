#pragma once

// The engine services a meal is served through, asked by whoever sizes, offers, or takes food (the decision's meal
// resize, the query evaluator, the actions that take toward a meal): the meal amount, what a pile or storage container
// has left for one taker and whether others hold it, and making room in the pack for a meal. See
// /docs/technical/task-claims.md (Need chains).

#include "DropResourceCallback.h"

#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Inventory;
	struct NeedsComponent;
	struct Task;

	/// The meal amount: the units of `item` that make up `shortfall` points of a need at the item's nutrition (x 100), at
	/// least one.
	[[nodiscard]] uint32_t mealUnits(const assets::AssetRegistry& registry, uint32_t item, float shortfall);

	/// The points the need in `slot` is short of `upTo`, the bound of the eating its chain does: what a meal is sized to.
	/// None short for a creature without the need (kNoNeedSlot).
	[[nodiscard]] float mealShortfall(const NeedsComponent& needs, uint8_t slot, float upTo);

	/// What a pile or a storage container has for one taker.
	struct SourceAvailability {
		/// What is left once the holders that take it from this taker have theirs.
		uint32_t left = 0;
		/// The free-before-held line: what nobody claims is short of what the taker wants of `left`, so it comes after
		/// a source nobody holds.
		bool held = false;
	};

	/// `live` is its count, none for a remembered pile the world can't find, which reads as `wanted` while no holder
	/// claims it, so the taker goes to look; `taken` is what the holders that take it claim, `claimed` what every holder
	/// claims, and `wanted` what the taker wants.
	[[nodiscard]] inline SourceAvailability
	sourceAvailability(std::optional<uint32_t> live, uint32_t taken, uint32_t claimed, uint32_t wanted) {
		const uint32_t have = live.value_or(taken > 0 ? 0U : wanted);
		const uint32_t left = have > taken ? have - taken : 0U;
		const uint32_t unclaimed = live.has_value() ? (have > claimed ? have - claimed : 0U) : (claimed > 0 ? 0U : wanted);
		return {.left = left, .held = unclaimed < std::min(wanted, left)};
	}

	/// A creature standing at `position` about to take `meal` units of `food` from a bush, pile, or storage container makes room for
	/// them, freeing only what limits it and no more than the meal needs. A slot: the pack's last stack that is neither
	/// a tool, food, nor somebody's goes whole, or failing that a tool or a thing somebody owns moves to the belt or a free
	/// hand. Weight: just enough units of such goods, pack (last stack first) then hands, or failing that a garment of its own
	/// moves to the belt. Goods the task's suspended record carries go only once nothing else can. What goes is put away by the
	/// store-or-drop rule, dropping through `drop`. Its own things never go, and a tool the record carries does only where no
	/// hand is free for it.
	void makeRoomToEat(
		World&						world,
		Inventory&					inventory,
		const Task&					task,
		const std::string&			food,
		uint32_t					meal,
		world::WorldPoint			position,
		const DropResourceCallback& drop
	);

} // namespace ecs
