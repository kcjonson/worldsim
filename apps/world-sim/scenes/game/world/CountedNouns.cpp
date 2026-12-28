#include "CountedNouns.h"

#include <algorithm>

namespace world_sim {

	namespace {
		// What a thing without a noun counts as; the config load refuses a harvestable without one.
		const assets::Noun kThings{.one = "thing", .other = "things"};
	} // namespace

	std::string countedByNoun(const std::vector<CountedNoun>& things) {
		std::vector<CountedNoun> counts;
		for (const CountedNoun& thing : things) {
			const assets::Noun* noun = thing.noun != nullptr && !thing.noun->empty() ? thing.noun : &kThings;
			const auto			counted = std::ranges::find_if(counts, [&](const CountedNoun& each) { return each.noun->one == noun->one; });
			if (counted != counts.end()) {
				counted->count += thing.count;
			} else {
				counts.push_back({.noun = noun, .count = thing.count});
			}
		}
		std::ranges::stable_sort(counts, std::ranges::greater{}, &CountedNoun::count);

		std::string text;
		for (const CountedNoun& each : counts) {
			text += (text.empty() ? "" : ", ") + std::to_string(each.count) + " " + each.noun->of(each.count);
		}
		return text;
	}

} // namespace world_sim
