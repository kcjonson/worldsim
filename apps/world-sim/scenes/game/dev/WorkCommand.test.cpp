#include "scenes/game/dev/WorkCommand.h"

#include <gtest/gtest.h>

#include <string>

// Walls-with-height 10.3: the verb takes a share from 0 to under 1, and down left out, 0, or 1.
TEST(WorkCommand, AShareAndAnOrderAreTaken) {
	for (const char* down : {"", "0", "1"}) {
		const world_sim::WorkAnswer answer = world_sim::parseWorkCommand("0.25", down);
		EXPECT_TRUE(answer.refusal.empty()) << down;
		EXPECT_FLOAT_EQ(answer.done, 0.25F);
		EXPECT_EQ(answer.down, std::string(down) == "1") << down;
	}
	EXPECT_FLOAT_EQ(world_sim::parseWorkCommand("0", "").done, 0.0F);
}

TEST(WorkCommand, AnyOtherDownIsRefused) {
	for (const char* down : {"2", "true", "yes", "-1", "01", "1 ", "down"}) {
		const world_sim::WorkAnswer answer = world_sim::parseWorkCommand("0.25", down);
		EXPECT_EQ(answer.refusal, std::string("work: down='") + down + "' is not 0 or 1 (1 orders a blueprint taken down again)");
		EXPECT_FALSE(answer.down) << down;
	}
}

TEST(WorkCommand, AShareOutOfRangeIsRefused) {
	for (const char* done : {"", "1", "1.5", "-0.1", "half", "0.5x", "nan"}) {
		const world_sim::WorkAnswer answer = world_sim::parseWorkCommand(done, "1");
		EXPECT_EQ(answer.refusal, "work: done=<share> is from 0 to under 1 (complete builds a blueprint)") << done;
	}
}
