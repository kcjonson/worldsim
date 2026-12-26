#include "OutfitNames.h"

#include <ecs/ThoughtTypes.h>

#include <algorithm>
#include <cctype>

namespace world_sim {

	namespace {

		std::string lowerCase(std::string_view text) {
			std::string lower(text);
			std::ranges::transform(lower, lower.begin(), [](unsigned char each) { return static_cast<char>(std::tolower(each)); });
			return lower;
		}

	} // namespace

	std::string outfitName(std::string_view typed) {
		const std::size_t first = typed.find_first_not_of(' ');
		return first == std::string_view::npos ? std::string{} : std::string(typed.substr(first, typed.find_last_not_of(' ') - first + 1));
	}

	bool canNameOutfit(const outfits::ColonyOutfits& colony, std::string_view typed, std::optional<outfits::OutfitId> renamed) {
		const std::string wanted = lowerCase(outfitName(typed));
		return !wanted.empty() && std::ranges::none_of(colony.outfits(), [&](const outfits::Outfit& each) {
			return each.id != renamed && lowerCase(each.name) == wanted;
		});
	}

	std::string freeOutfitName(const outfits::ColonyOutfits& colony, const std::string& name, const std::string& ending) {
		for (int number = 1;; ++number) {
			const std::string after = ending + (number > 1 ? " " + std::to_string(number) : "");
			std::string		  free = ecs::shortenSubjectName(name, kLongestOutfitName - after.size()) + after;
			if (canNameOutfit(colony, free)) {
				return free;
			}
		}
	}

	std::vector<const outfits::Outfit*> outfitsByName(const outfits::ColonyOutfits& colony) {
		std::vector<const outfits::Outfit*> sorted;
		for (const outfits::Outfit& each : colony.outfits()) {
			sorted.push_back(&each);
		}
		std::ranges::stable_sort(sorted, {}, [](const outfits::Outfit* each) { return lowerCase(each->name); });
		return sorted;
	}

} // namespace world_sim
