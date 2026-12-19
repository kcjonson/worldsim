#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include <world/coordinates/WorldPoint.h>

namespace ecs {

	/// Lays `quantity` loose units of `defName` on the ground at `at`. Every loose drop goes
	/// through one of these: the app lands them as ResourceStack piles, merged into same-def piles
	/// already at the spot, hauled away later. Piles go only on valid ground off every unbuilt
	/// footprint, searched outward from `at`; when none lies within the search, they land at
	/// `fallback` (where the goods came from), searched outward the same way first. A drop at
	/// the dropper's feet passes `at` as its fallback.
	using DropResourceCallback = std::function<void(const std::string& defName, world::WorldPoint at, uint32_t quantity, world::WorldPoint fallback)>;

} // namespace ecs
