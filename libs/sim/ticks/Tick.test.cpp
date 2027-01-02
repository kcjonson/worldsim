#include "Tick.h"

#include <gtest/gtest.h>

// A float of seconds stands still from 2^20 on, twelve days of play.
TEST(ClockTest, EveryUpdateCountsOneHoweverLongItHasRun) {
	ticks::Clock clock;
	clock.advance(static_cast<double>(1U << 20U));
	const std::uint64_t start = clock.now();
	for (std::uint64_t update = 1; update <= 1000; ++update) {
		clock.advance(ticks::kSeconds);
		ASSERT_EQ(clock.passed(), 1U);
		ASSERT_EQ(clock.now(), start + update);
	}
}

TEST(ClockTest, AShorterUpdateCountsOnceThereIsOneInIt) {
	ticks::Clock clock;
	for (int update = 0; update < 100; ++update) {
		clock.advance(0.01);
	}
	EXPECT_EQ(clock.now(), ticks::updatesFor(1.0));
	clock.advance(0.0);
	EXPECT_EQ(clock.passed(), 0U);
}
