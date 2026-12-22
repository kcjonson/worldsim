// The stance a mood gives a figure (skeleton-figures.md, section 4.10): the first matching row of the table, and a
// mood band that is held at its edge so the stance does not flip while mood hovers there.

#include "MoodPosture.h"

#include "ecs/components/Posture.h"

#include <assets/MoodConfig.h>
#include <assets/figure/FigureDef.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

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

	// The shipped bands: Content from 55, Low from 30, Very low from 12, Collapsing from 0.
	TEST(MoodPosture, ABandIsHeldAtItsEdge) {
		assets::MoodConfig config;
		ASSERT_TRUE(config.loadFromFile(test_support::repoRoot() / "assets" / "world" / "creatures" / "Human", "mood.xml"));
		ASSERT_EQ(config.bands().size(), 4U);
		EXPECT_EQ(steadyBand(config, 54.0F, std::nullopt), 1U) << "with nothing held, the band mood is in";
		// Mood wobbling a point either side of 55 keeps whichever band the posture went by.
		for (const float mood : {55.5F, 54.5F, 56.9F, 53.1F}) {
			EXPECT_EQ(steadyBand(config, mood, 0), 0U) << mood;
			EXPECT_EQ(steadyBand(config, mood, 1), 1U) << mood;
		}
		// Past the margin it follows.
		EXPECT_EQ(steadyBand(config, 52.9F, 0), 1U);
		EXPECT_EQ(steadyBand(config, 57.1F, 1), 0U);
		// A fall through a whole band is followed at once, to the band mood is in.
		EXPECT_EQ(steadyBand(config, 20.0F, 0), 2U);
		EXPECT_EQ(steadyBand(config, 5.0F, 0), 3U);
		EXPECT_EQ(steadyBand(config, 90.0F, 3), 0U);
		// At the ends of the scale the margin runs off it and the band there is kept.
		EXPECT_EQ(steadyBand(config, 99.5F, 0), 0U);
		EXPECT_EQ(steadyBand(config, 0.5F, 3), 3U);
	}

	// What the sim settles each tick: the band is held at its edge, a forced posture outranks the table, and one the
	// figure no longer has (a reload took it) is let go.
	TEST(MoodPosture, ATicksPostureIsSettled) {
		assets::MoodConfig config;
		ASSERT_TRUE(config.loadFromFile(test_support::repoRoot() / "assets" / "world" / "creatures" / "Human", "mood.xml"));
		const assets::FigureDef figure = humanTable();
		Posture					posture;
		settlePosture(figure, config, {.mood = 80.0F}, posture);
		EXPECT_EQ(posture.name, "content");
		settlePosture(figure, config, {.mood = 54.0F}, posture);
		EXPECT_EQ(posture.name, "content") << "held at the band's edge";
		settlePosture(figure, config, {.mood = 40.0F}, posture);
		EXPECT_EQ(posture.name, "tired");
		settlePosture(figure, config, {.episode = true, .mood = 40.0F}, posture);
		EXPECT_EQ(posture.name, "upset");
		settlePosture(figure, config, {.asleep = true, .episode = true, .mood = 40.0F}, posture);
		EXPECT_TRUE(posture.name.empty());

		posture.forced = "joyful";
		settlePosture(figure, config, {.asleep = true, .mood = 40.0F}, posture);
		EXPECT_EQ(posture.name, "joyful");
		settlePosture(figure, config, {.mood = 5.0F}, posture);
		EXPECT_EQ(posture.name, "joyful");
		EXPECT_EQ(posture.band, std::optional<std::size_t>(3)) << "the band is followed under a forced posture";

		assets::FigureDef reloaded = humanTable();
		std::erase_if(reloaded.postures, [](const assets::PostureDef& gone) { return gone.name == "joyful"; });
		settlePosture(reloaded, config, {.mood = 5.0F}, posture);
		EXPECT_FALSE(posture.forced.has_value());
		EXPECT_EQ(posture.name, "hurt");
	}

} // namespace ecs
