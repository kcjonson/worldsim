#pragma once

// How much each thing counts when a colonist chooses clothes. What each one means is written beside its number, in
// assets/config/outfits/weights.xml.

#include "ColonyOutfits.h"

#include <filesystem>
#include <string>
#include <vector>

namespace outfits {

	struct OutfitWeights {
		float		  farthest = 0.0F;
		float		  notTheirs = 0.0F;
		float		  alreadyOn = 0.0F;
		float		  askedFor = 0.0F;
		float		  nextAsk = 0.0F;
		float		  forAnotherTime = 0.0F;
		float		  margin = 0.0F;
		float		  eachShort = 0.0F;
		float		  eachPast = 0.0F;
		BySlot<float> bare{};
	};

	struct OutfitWeightsLoad {
		OutfitWeights			 weights;
		std::vector<std::string> errors;
	};

	/// Every number but the slots' must be in the file, and all are 0 or more.
	[[nodiscard]] OutfitWeightsLoad loadOutfitWeights(const std::filesystem::path& file);

} // namespace outfits
