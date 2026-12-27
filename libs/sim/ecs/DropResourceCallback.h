#pragma once

#include "Goods.h"

#include <functional>

#include <world/coordinates/WorldPoint.h>

namespace ecs {

	/// Lays `goods` loose on the ground at `at`. Every loose drop goes through one of these: the app lands them as
	/// ResourceStack piles, merged into same-def piles already at the spot, hauled away later. Piles go only on valid ground
	/// off every unbuilt footprint, but for one that `at` is on and that is still clearing or awaiting materials, or a part of a
	/// floor being taken up whose floor work has not opened: goods cut or let go of there lie there. What comes off a
	/// structure keeps off such a part. They stay on the side of every built wall that `at` or `fallback` (where the goods came
	/// from) is on, searched outward from `at` and then from `fallback`: clear of everything, else on top of what lies there,
	/// a sleeper last, and across a wall only where no spot holds the whole pile. With no ground in the search they land by
	/// `fallback`, clear of what lies there. A drop at the dropper's feet passes `at` as its fallback.
	using DropResourceCallback = std::function<void(Goods goods, world::WorldPoint at, world::WorldPoint fallback)>;

} // namespace ecs
