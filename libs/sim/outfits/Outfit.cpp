#include "Outfit.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace outfits {

	namespace {

		struct Holds {
			const Circumstances& circumstances;

			bool operator()(const WhenAlways&) const { return true; }
			bool operator()(const WhenDoing& doing) const {
				return std::ranges::find(circumstances.activityRows, doing.row) != circumstances.activityRows.end();
			}
			bool operator()(const WhenSleeping&) const { return circumstances.sleeping; }
		};

	} // namespace

	std::span<const Spot> allSpots() {
		static const std::vector<Spot> spots = [] {
			std::vector<Spot> all;
			for (size_t place = 0; place < assets::kGarmentPlaceNames.size(); ++place) {
				const auto worn = static_cast<assets::GarmentPlace>(place);
				if (!assets::hasLayers(worn)) {
					all.push_back({.place = worn, .layer = std::nullopt});
					continue;
				}
				for (size_t layer = 0; layer < assets::kGarmentLayerNames.size(); ++layer) {
					all.push_back({.place = worn, .layer = static_cast<assets::GarmentLayer>(layer)});
				}
			}
			return all;
		}();
		return spots;
	}

	bool exists(const Spot& spot) {
		return std::ranges::binary_search(allSpots(), spot);
	}

	bool WearAnyOf::operator==(const WearAnyOf& other) const {
		return std::ranges::is_permutation(choices, other.choices);
	}

	bool covers(const assets::GarmentDef& garment, const Spot& spot) {
		return std::ranges::find(garment.places, spot.place) != garment.places.end() &&
			   (!assets::hasLayers(spot.place) || garment.layer == spot.layer);
	}

	bool holds(const Condition& condition, const Circumstances& circumstances) {
		return std::visit(Holds{circumstances}, condition);
	}

	const Entry* OutfitSet::entryFor(const Spot& spot) const {
		const auto found = std::ranges::find(entries, spot, &Entry::spot);
		return found != entries.end() ? &*found : nullptr;
	}

	void OutfitSet::put(Entry entry) {
		const auto at = std::ranges::lower_bound(entries, entry.spot, {}, &Entry::spot);
		if (at != entries.end() && at->spot == entry.spot) {
			*at = std::move(entry);
		} else {
			entries.insert(at, std::move(entry));
		}
	}

	void OutfitSet::clear(const Spot& spot) {
		std::erase_if(entries, [&](const Entry& entry) { return entry.spot == spot; });
	}

} // namespace outfits
