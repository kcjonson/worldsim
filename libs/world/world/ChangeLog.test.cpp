#include "ChangeLog.h"

#include <gtest/gtest.h>

#include <vector>

namespace world::test {

	namespace {

		using Log = ChangeLog<int, 8>;

		std::vector<int> changesSince(const Log& log, std::uint64_t seen, bool& reached) {
			std::vector<int> changes;
			reached = log.forEachChangeSince(seen, [&](int change) { changes.push_back(change); });
			return changes;
		}

	} // namespace

	// Unkept, a log only counts; kept, it names the changes since, oldest first, until more changes than it holds or a
	// change of the whole set leave a reader to look at everything.
	TEST(ChangeLogTest, NamesTheChangesSinceAReaderLooked) {
		Log	 log;
		bool reached = false;
		log.record(1);
		EXPECT_EQ(log.version(), 1U);
		EXPECT_TRUE(changesSince(log, 0, reached).empty());
		EXPECT_FALSE(reached) << "not kept: only counted";

		log.keep();
		const std::uint64_t seen = log.version();
		log.record(2);
		log.record(3);
		EXPECT_EQ(changesSince(log, seen, reached), (std::vector<int>{2, 3}));
		EXPECT_TRUE(reached);
		EXPECT_FALSE(log.forEachChangeSince(0, [](int) {})) << "from before it was kept";

		const std::uint64_t beforeOverrun = log.version();
		for (int change = 0; change <= static_cast<int>(Log::kCapacity); ++change) {
			log.record(100 + change);
		}
		EXPECT_FALSE(log.forEachChangeSince(beforeOverrun, [](int) {})) << "more changes than it holds";
		const std::vector<int> held = changesSince(log, log.version() - Log::kCapacity, reached);
		EXPECT_TRUE(reached) << "exactly as many as it holds";
		ASSERT_EQ(held.size(), Log::kCapacity);
		EXPECT_EQ(held.front(), 101) << "the oldest it holds first";
		EXPECT_EQ(held.back(), 100 + static_cast<int>(Log::kCapacity)) << "the newest last";

		const std::uint64_t beforeAll = log.version();
		log.recordAll();
		EXPECT_GT(log.version(), beforeAll);
		EXPECT_FALSE(log.forEachChangeSince(beforeAll, [](int) {}));
		const std::uint64_t afterAll = log.version();
		log.record(9);
		EXPECT_EQ(changesSince(log, afterAll, reached), std::vector<int>{9});
	}

	// An unbounded log holds what its readers have yet to read, and forgets what they all have.
	TEST(ChangeLogTest, AnUnboundedLogForgetsOnlyWhatEveryReaderRead) {
		ChangeLog<int, kChangeLogUnbounded> log;
		log.keep();
		for (int change = 0; change < 1000; ++change) {
			log.record(change);
		}
		bool			 reached = false;
		std::vector<int> all;
		reached = log.forEachChangeSince(0, [&](int change) { all.push_back(change); });
		EXPECT_TRUE(reached);
		EXPECT_EQ(all.size(), 1000U);

		log.forgetBefore(600);
		EXPECT_FALSE(log.forEachChangeSince(599, [](int) {}));
		std::vector<int> rest;
		EXPECT_TRUE(log.forEachChangeSince(600, [&](int change) { rest.push_back(change); }));
		ASSERT_EQ(rest.size(), 400U);
		EXPECT_EQ(rest.front(), 600);
	}

} // namespace world::test
