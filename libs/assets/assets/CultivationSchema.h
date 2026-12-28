#pragma once

// A plant's <cultivation>: what it takes to grow it in a field (docs/technical/crops.md, "The crop's definition").
// The loader and AssetValidator read it through this function, so they agree on what is valid. What needs the other
// definitions or the drawn stages is checked after them, by AssetRegistry::checkCrops.

#include "assets/AssetDefinition.h"
#include "assets/TreeDefSchema.h"

#include <optional>
#include <string_view>
#include <vector>

namespace pugi {
	class xml_node;
}

namespace assets {

	/// The age class a crop is harvested and measured at, and its last stage of growth.
	inline constexpr std::string_view kRipeClass = "Ripe";
	/// The age class of a crop nobody cut. It is no stage of growth.
	inline constexpr std::string_view kPastRipeClass = "PastRipe";

	/// The def's <cultivation>, its stages found among `ageClasses` (readAgeClasses), or nullopt when it has none. With
	/// any issue the whole block is refused, with the issues in `issues`. standWidthMeters is left at 0.
	std::optional<Cultivation> readCultivation(
		const pugi::xml_node& defNode, const std::vector<AgeClass>& ageClasses, std::vector<TreeDefIssue>& issues
	);

} // namespace assets
