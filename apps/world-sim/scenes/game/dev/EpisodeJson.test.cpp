#include "scenes/game/dev/EpisodeJson.h"

#include <ecs/components/LowMood.h>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

// An episode in bursts reads its bursts landed of its count and each receiver with the bursts he heard, a run heard once;
// one not in bursts reads null and no receivers.
TEST(EpisodeJson, AnEpisodeInBurstsListsItsCountAndReceivers) {
	ecs::LowMoodEpisode episode{.bursts = 6};
	episode.hear(4);
	episode.hear(9);
	episode.landed = 1;
	++episode.run;
	episode.hear(4);
	episode.hear(4);
	episode.landed = 2;
	const std::string json = "{" + world_sim::episodeBurstsJson(episode) + "}";
	ASSERT_TRUE(nlohmann::json::accept(json)) << json;
	const auto read = nlohmann::json::parse(json);
	EXPECT_EQ(read.at("bursts").at("landed"), 2);
	EXPECT_EQ(read.at("bursts").at("count"), 6);
	ASSERT_EQ(read.at("receivers").size(), 2U);
	EXPECT_EQ(read.at("receivers").at(0).at("colonist"), 4);
	EXPECT_EQ(read.at("receivers").at(0).at("heard"), 2);
	EXPECT_EQ(read.at("receivers").at(1).at("heard"), 1);

	const std::string plain = "{" + world_sim::episodeBurstsJson(ecs::LowMoodEpisode{}) + "}";
	ASSERT_TRUE(nlohmann::json::accept(plain)) << plain;
	EXPECT_TRUE(nlohmann::json::parse(plain).at("bursts").is_null());
	EXPECT_TRUE(nlohmann::json::parse(plain).at("receivers").empty());
}
