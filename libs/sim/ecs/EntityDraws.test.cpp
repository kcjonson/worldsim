#include "World.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <vector>

namespace ecs {

	TEST(EntityDraws, EachOfWhatTheyAreMadeFromGivesItsOwn) {
		World world(42);
		world.update(0.0F);
		const auto firstOf = [](foundation::Pcg32 draws) { return (uint64_t{draws.nextUInt32()} << 32) | draws.nextUInt32(); };

		const uint64_t drawn = firstOf(world.drawsFor(7, DrawPurpose::Decision));
		EXPECT_EQ(firstOf(world.drawsFor(7, DrawPurpose::Decision)), drawn) << "asked again with all the same";
		EXPECT_EQ(firstOf(entityDraws(42, 7, 1, DrawPurpose::Decision)), drawn);

		std::set<uint64_t> all{drawn};
		all.insert(firstOf(world.drawsFor(8, DrawPurpose::Decision)));
		all.insert(firstOf(world.drawsFor(7, DrawPurpose::Chain)));
		all.insert(firstOf(world.drawsFor(7, DrawPurpose::Decision, 1)));
		World other(43);
		other.update(0.0F);
		all.insert(firstOf(other.drawsFor(7, DrawPurpose::Decision)));
		world.update(0.0F);
		all.insert(firstOf(world.drawsFor(7, DrawPurpose::Decision)));
		EXPECT_EQ(all.size(), 6U);
	}

	// The first draws of generators that differ by one step of one of their parts fall evenly, alone and beside the step
	// before: 100 cells of (this one, the one before) hold about their share. Chi squared over 99 degrees of freedom passes
	// 180 less than once in a million fair runs.
	TEST(EntityDraws, NeighborsShareNoPattern) {
		constexpr int	 kSteps = 100000;
		constexpr int	 kSides = 10;
		constexpr double kMostChiSquared = 180.0;
		const std::vector<std::pair<const char*, std::function<foundation::Pcg32(uint64_t)>>> steps = {
			{"seed", [](uint64_t step) { return entityDraws(step, 5, 9, DrawPurpose::Decision); }},
			{"entity", [](uint64_t step) { return entityDraws(1, step, 9, DrawPurpose::Decision); }},
			{"update", [](uint64_t step) { return entityDraws(1, 5, step, DrawPurpose::Decision); }},
			{"index", [](uint64_t step) { return entityDraws(1, 5, 9, DrawPurpose::ThoughtLine, step); }},
			{"entity and update", [](uint64_t step) { return entityDraws(1, step, step, DrawPurpose::Decision); }},
		};
		for (const auto& [stepped, generatorAt] : steps) {
			std::array<int, kSides * kSides> cells{};
			auto							 before = static_cast<std::size_t>(generatorAt(0).nextFloat() * kSides);
			for (int step = 1; step <= kSteps; ++step) {
				const auto now = static_cast<std::size_t>(generatorAt(static_cast<uint64_t>(step)).nextFloat() * kSides);
				++cells[before * kSides + now];
				before = now;
			}
			const double expected = static_cast<double>(kSteps) / static_cast<double>(cells.size());
			double		 chiSquared = 0.0;
			for (const int count : cells) {
				chiSquared += (count - expected) * (count - expected) / expected;
			}
			EXPECT_LT(chiSquared, kMostChiSquared) << stepped;
		}
	}

} // namespace ecs
