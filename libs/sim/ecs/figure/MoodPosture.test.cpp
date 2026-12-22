// The stance a mood gives a figure (skeleton-figures.md, section 4.10): the first matching row of the table, and
// what the sim settles each tick.

#include "MoodPosture.h"

#include "ecs/components/Posture.h"

#include <assets/figure/FigureDef.h>

#include <gtest/gtest.h>

namespace ecs {

	namespace {

		assets::FigureDef humanTable() {
			assets::FigureDef figure;
			for (const char* name : {"content", "tired", "upset", "hurt", "joyful"}) {
				figure.postures.push_back({.name = name, .expression = name, .drives = {}});
			}
			figure.postureRules = {
				{.asleep = true, .episode = std::nullopt, .band = "", .posture = ""},
				{.asleep = std::nullopt, .episode = true, .band = "", .posture = "upset"},
				{.asleep = std::nullopt, .episode = std::nullopt, .band = "Collapsing", .posture = "hurt"},
				{.asleep = std::nullopt, .episode = std::nullopt, .band = "Very low", .posture = "tired"},
				{.asleep = std::nullopt, .episode = std::nullopt, .band = "Low", .posture = "tired"},
				{.asleep = std::nullopt, .episode = std::nullopt, .band = "Content", .posture = "content"},
			};
			return figure;
		}

		const char* named(const assets::PostureDef* posture) {
			return posture != nullptr ? posture->name.c_str() : "none";
		}

	} // namespace

	TEST(MoodPosture, TheFirstMatchingRowWins) {
		const assets::FigureDef figure = humanTable();
		EXPECT_STREQ(named(postureFor(figure, {.band = "Content"})), "content");
		EXPECT_STREQ(named(postureFor(figure, {.band = "Low"})), "tired");
		EXPECT_STREQ(named(postureFor(figure, {.band = "Very low"})), "tired");
		EXPECT_STREQ(named(postureFor(figure, {.band = "Collapsing"})), "hurt");
		EXPECT_STREQ(named(postureFor(figure, {.episode = true, .band = "Collapsing"})), "upset") << "an episode comes before his band";
		EXPECT_STREQ(named(postureFor(figure, {.asleep = true, .episode = true, .band = "Low"})), "none") << "the sleep clip has its own face";
		EXPECT_STREQ(named(postureFor(figure, {})), "none") << "no band, no band's row";
		EXPECT_STREQ(named(postureFor(assets::FigureDef{}, {.band = "Content"})), "none");
	}

	// What the sim settles each tick: a forced posture outranks the table, and one the figure no longer has (a reload took
	// it) is let go.
	TEST(MoodPosture, ATicksPostureIsSettled) {
		const assets::FigureDef figure = humanTable();
		Posture					posture;
		settlePosture(figure, {.band = "Low"}, posture);
		EXPECT_EQ(posture.name, "tired");
		settlePosture(figure, {.asleep = true, .band = "Low"}, posture);
		EXPECT_TRUE(posture.name.empty());

		posture.forced = "joyful";
		settlePosture(figure, {.asleep = true, .band = "Low"}, posture);
		EXPECT_EQ(posture.name, "joyful");

		assets::FigureDef reloaded = humanTable();
		std::erase_if(reloaded.postures, [](const assets::PostureDef& gone) { return gone.name == "joyful"; });
		settlePosture(reloaded, {.band = "Collapsing"}, posture);
		EXPECT_FALSE(posture.forced.has_value());
		EXPECT_EQ(posture.name, "hurt");
	}

} // namespace ecs
