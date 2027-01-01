#include "Plantings.h"

#include <algorithm>
#include <cassert>

namespace fields {

	const Planting* Plantings::get(PlantingId id) const {
		const auto found = std::ranges::lower_bound(records, id, {}, &Planting::id);
		return found != records.end() && found->id == id ? &*found : nullptr;
	}

	Planting& Plantings::find(PlantingId id) {
		const auto found = std::ranges::lower_bound(records, id, {}, &Planting::id);
		assert(found != records.end() && found->id == id && "there is no such planting");
		return *found;
	}

	PlantingId Plantings::joinOrBegin(const Sowing& sowing, const world::WorldPoint& place) {
		if (const auto found = std::ranges::find(records, sowing, &Planting::sowing); found != records.end()) {
			return found->id;
		}
		const PlantingId id = next++;
		records.push_back({.id = id, .sowing = sowing, .place = place});
		return id;
	}

	void Plantings::setGrowth(PlantingId id, const Growth& growth) {
		find(id).growth = growth;
	}

	void Plantings::setOwed(PlantingId id, std::int64_t millionths) {
		find(id).owed = millionths;
	}

	void Plantings::remove(PlantingId id) {
		const auto found = std::ranges::lower_bound(records, id, {}, &Planting::id);
		assert(found != records.end() && found->id == id && "there is no such planting");
		records.erase(found);
	}

} // namespace fields
