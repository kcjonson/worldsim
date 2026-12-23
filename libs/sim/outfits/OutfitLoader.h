#pragma once

// Reads the outfits a colony starts with, and how far anyone goes for clothes, from assets/config/outfits
// (docs/technical/outfits.md, "The file").

#include "Outfit.h"

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace outfits {

	/// The names an outfit may use, to catch a wrong one when it is read. A kind is any word: no garment need have it.
	struct OutfitNames {
		std::span<const std::string> garments;	   ///< every garment's defName
		std::span<const std::string> materials;	   ///< every item's defName
		std::span<const std::string> colors;	   ///< the name of every item's <color>
		std::span<const std::string> activityRows; ///< the ids of the work table's rows
	};

	struct OutfitsLoad {
		std::vector<Outfit>		 outfits; ///< in the order they are read, their ids not given yet; new colonists follow the first
		Choosing				 choosing;
		std::vector<std::string> errors; ///< with any, the rest is empty
	};

	/// Every file in `folder` and below, the folder's own first.
	[[nodiscard]] OutfitsLoad loadOutfits(const std::filesystem::path& folder, const OutfitNames& names);

} // namespace outfits
