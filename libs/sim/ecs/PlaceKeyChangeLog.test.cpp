#include "PlaceKeyChangeLog.h"

#include <gtest/gtest.h>

#include <vector>

namespace ecs::test {

	namespace {

		PlaceKey keyAt(std::int64_t column) {
			return {.column = column, .row = 0, .defNameId = 1};
		}

		std::vector<PlaceKey> changesSince(const PlaceKeyChangeLog& log, std::uint64_t seen, bool& reached) {
			std::vector<PlaceKey> keys;
			reached = log.forEachChangeSince(seen, [&](const PlaceKey& key) { keys.push_back(key); });
			return keys;
		}

	} // namespace

	// Unkept, a log only counts; kept, it names the keys changed since, oldest first, until more changes than it holds or
	// a change of the whole set leave a reader to look at everything.
	TEST(PlaceKeyChangeLogTest, NamesTheChangesSinceAReaderLooked) {
		PlaceKeyChangeLog log;
		bool			  reached = false;
		log.record(keyAt(1));
		EXPECT_EQ(log.version(), 1U);
		EXPECT_TRUE(changesSince(log, 0, reached).empty());
		EXPECT_FALSE(reached) << "not kept: only counted";

		log.keep();
		const std::uint64_t seen = log.version();
		log.record(keyAt(2));
		log.record(keyAt(3));
		EXPECT_EQ(changesSince(log, seen, reached), (std::vector<PlaceKey>{keyAt(2), keyAt(3)}));
		EXPECT_TRUE(reached);
		EXPECT_FALSE(log.forEachChangeSince(0, [](const PlaceKey&) {})) << "from before it was kept";

		const std::uint64_t beforeOverrun = log.version();
		for (std::size_t change = 0; change <= PlaceKeyChangeLog::kCapacity; ++change) {
			log.record(keyAt(static_cast<std::int64_t>(change)));
		}
		EXPECT_FALSE(log.forEachChangeSince(beforeOverrun, [](const PlaceKey&) {})) << "more changes than it holds";
		changesSince(log, log.version() - PlaceKeyChangeLog::kCapacity, reached);
		EXPECT_TRUE(reached) << "exactly as many as it holds";

		const std::uint64_t beforeAll = log.version();
		log.recordAll();
		EXPECT_GT(log.version(), beforeAll);
		EXPECT_FALSE(log.forEachChangeSince(beforeAll, [](const PlaceKey&) {}));
		const std::uint64_t afterAll = log.version();
		log.record(keyAt(9));
		EXPECT_EQ(changesSince(log, afterAll, reached), std::vector<PlaceKey>{keyAt(9)});
	}

} // namespace ecs::test
