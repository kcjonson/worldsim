#pragma once

// What the colony's outfits may be called, and the order the player sees them in, wherever outfits are named or listed.

#include <outfits/ColonyOutfits.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace world_sim {

	inline constexpr std::size_t kLongestOutfitName = 28; // characters

	/// `typed` without the spaces around it.
	[[nodiscard]] std::string outfitName(std::string_view typed);

	/// Whether an outfit can be called `typed`: not nothing, and not what another one is, whatever the case. `renamed` may
	/// keep its own.
	[[nodiscard]] bool
	canNameOutfit(const outfits::ColonyOutfits& colony, std::string_view typed, std::optional<outfits::OutfitId> renamed = std::nullopt);

	/// `name` and `ending`, with a number after them when an outfit has that name. `name` is cut where all of it is too long.
	[[nodiscard]] std::string freeOutfitName(const outfits::ColonyOutfits& colony, const std::string& name, const std::string& ending = {});

	/// Good until the outfits change.
	[[nodiscard]] std::vector<const outfits::Outfit*> outfitsByName(const outfits::ColonyOutfits& colony);

} // namespace world_sim
