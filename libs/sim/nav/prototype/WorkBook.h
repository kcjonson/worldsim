#pragma once

#include "MeshVariant.h"

#include <cstdint>
#include <string>
#include <vector>

// Whether a variant kept to the budgets, from its own records of all its patches and all its turns of the search, whatever
// area or thread they were for.

namespace prototype {

	struct WorkSums {
		// The most that began in one step, all patches together, without urgent ground, which goes in at any cost.
		Counted mostBegun;
		// How much was under way at the most, as a share of what may be: the budgets of `span` steps, and for the search of
		// `searchTurn`. Each step takes one step's budgets off it.
		double mostUnderWay = 0.0;
		double mostSearchUnderWay = 0.0;
		// Patches that were given longer than Budgets::stepsFor. That is allowed, and only makes ground later.
		std::int64_t givenLonger = 0;

		std::int64_t			 faultCount = 0;
		std::vector<std::string> faults; // the first few
	};

	// A fault is more under way than may be, or something due sooner than its work allows, or handed out before it was due
	// (`landedAt`).
	WorkSums sumWork(const Budgets& budgets, const std::vector<PatchRecord>& patches, const std::vector<SliceRecord>& slices);

} // namespace prototype
