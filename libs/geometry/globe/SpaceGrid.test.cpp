#include "SpaceGrid.h"
#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <map>
#include <random>
#include <set>
#include <vector>

using namespace geometry::globe;
using namespace geometry::globe::testing;

// Boxes from a hand's width to a planet's, put in and taken out, against a plain list of them.
TEST(GlobeSpaceGrid, FindsWhatAPlainListDoes) {
	std::mt19937_64 random(21);
	const auto		boxNear = [&random](std::int64_t spread) {
		 const std::int64_t size = std::int64_t{100} << (random() % 34);
		 const glm::i64vec3 low{
			 wholeBetween(random, -spread, spread), wholeBetween(random, -spread, spread), wholeBetween(random, -spread, spread)
		 };
		 return SpaceBox{
			 low, low + glm::i64vec3(wholeBetween(random, 0, size), wholeBetween(random, 0, size), wholeBetween(random, 0, size))
		 };
	};
	for (const std::int64_t spread : {std::int64_t{3'000}, std::int64_t{2'000'000}, kLargestPlanetRadiusMillimeters}) {
		SpaceGrid						 grid;
		std::map<std::int32_t, SpaceBox> listed;
		for (int step = 0; step < 6'000; ++step) {
			const auto id = static_cast<std::int32_t>(random() % 700);
			if (listed.erase(id) > 0) {
				grid.erase(id);
			} else {
				const SpaceBox box = boxNear(spread);
				grid.insert(id, box);
				listed.emplace(id, box);
			}
			if (step % 5 == 0) {
				const SpaceBox			  asked = boxNear(spread);
				std::vector<std::int32_t> expected;
				for (const auto& [other, box] : listed) {
					if (box.meets(asked)) {
						expected.push_back(other);
					}
				}
				ASSERT_EQ(grid.idsIn(asked), expected) << spread << " " << step;

				// One spot, a corner of a box as often as not, or where faces of the cube meet.
				glm::i64vec3 spot = asked.low;
				if (step % 10 == 0 && !listed.empty()) {
					spot = step % 20 == 0 ? listed.begin()->second.low : listed.begin()->second.high;
				} else if (step % 15 == 0) {
					spot.y = -spot.x;
				}
				std::set<std::int32_t> holding;
				for (const auto& [other, box] : listed) {
					if (box.meets({spot, spot})) {
						holding.insert(other);
					}
				}
				std::set<std::int32_t> found;
				grid.anyAt(spot, [&found](std::int32_t other) {
					found.insert(other);
					return false;
				});
				ASSERT_EQ(found, holding) << spread << " " << step;
			}
		}
	}
}
