#include "PagedKeyMap.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <random>

using geometry::globe::keyNear;
using geometry::globe::PagedKeyMap;

namespace {

	using Model = std::map<std::uint64_t, std::int32_t>;

	// Eight neighbourhoods of far more keys than their 64 slots, one of them the table's last, so that runs are long and
	// go on round its end.
	constexpr std::uint64_t kNeighbourhoods = 8;
	constexpr std::uint64_t kKeysInEach = 200;

	std::uint64_t keyAt(std::uint64_t which) {
		const std::uint64_t neighbourhood = which % kNeighbourhoods;
		return keyNear(neighbourhood == 0 ? 0xFFFFFFFFU : neighbourhood / 3, geometry::globe::mixOf(which, 1, 2));
	}

	void changeOne(PagedKeyMap& map, Model& model, std::mt19937& random, std::int32_t id) {
		const std::uint64_t key = keyAt(random() % (kNeighbourhoods * kKeysInEach));
		const auto			found = model.find(key);
		if (found == model.end()) {
			map.insert(key, id);
			model.emplace(key, id);
		} else if (random() % 3 == 0) {
			map.change(key, id);
			found->second = id;
		} else {
			map.erase(key);
			model.erase(found);
		}
	}

	void expectAlike(const PagedKeyMap& map, const Model& model) {
		for (std::uint64_t which = 0; which < kNeighbourhoods * kKeysInEach; ++which) {
			const auto found = model.find(keyAt(which));
			ASSERT_EQ(map.find(keyAt(which)), found == model.end() ? PagedKeyMap::kNone : found->second);
		}
	}

} // namespace

// Random changes against std::map, and to a copy taken every 50, so many of them while the table grows. Neither shows in the
// other.
TEST(PagedKeyMap, AgreesWithAMapAndSoDoItsCopies) {
	std::mt19937 random(3);
	for (int round = 0; round < 4; ++round) {
		PagedKeyMap map;
		Model		model;
		for (std::int32_t step = 0; step < 3000; step += 50) {
			PagedKeyMap copy(map);
			Model		copyModel(model);
			for (std::int32_t change = 0; change < 50; ++change) {
				changeOne(map, model, random, step + change);
				changeOne(copy, copyModel, random, 10'000 + step + change);
			}
			ASSERT_NO_FATAL_FAILURE(expectAlike(map, model)) << "step " << step;
			ASSERT_NO_FATAL_FAILURE(expectAlike(copy, copyModel)) << "step " << step;
			if (step % 200 == 0) {
				map = copy;
				model = copyModel;
			}
		}
	}
}
