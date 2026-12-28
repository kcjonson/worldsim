#pragma once

// Things as a count reads them: "3 trees, 2 rocks".

#include <assets/AssetDefinition.h>

#include <cstddef>
#include <string>
#include <vector>

namespace world_sim {

	struct CountedNoun {
		const assets::Noun* noun = nullptr; // null or empty counts as a "thing"
		std::size_t			count = 0;
	};

	/// Those sharing a noun together, the most first, a tie in the order they were met. Empty for none.
	[[nodiscard]] std::string countedByNoun(const std::vector<CountedNoun>& things);

} // namespace world_sim
