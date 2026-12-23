// The stance a mood gives a figure (skeleton-figures.md, section 4.10): the first matching row of the table, and
// what the sim settles each tick.

#include "MoodPosture.h"

#include "ecs/ThoughtTesting.test.h"
#include "ecs/components/Posture.h"
#include "ecs/components/Thoughts.h"
#include "ecs/systems/TimeSystem.h"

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
				{.feeling = "delighted", .withinGameMinutes = 30.0F, .posture = "joyful"},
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

	// A row's feeling holds for its minutes from the moment a thought that felt it lands, and again from a repeat of one
	// still held; the rows before it still win.
	TEST(MoodPosture, AFeelingIsHeldForItsRowsMinutes) {
		const testing::TestThoughtTypes types(R"(<thought id="learned" label="Learned" importance="normal"><feeling is="delighted" mood="+2" hours="6"/></thought>)");
		ASSERT_TRUE(types.errors.empty()) << ::testing::PrintToString(types.errors);
		const FeelingId			delighted = *types.types.findFeeling("delighted");
		const FeelingId			other = delighted == 0 ? 1 : 0;
		const assets::FigureDef figure = humanTable();
		const std::vector<std::optional<FeelingId>> feelings = rowFeelings(figure, types.types);
		constexpr double		kMinute = kSimulationSecondsPerGameMinute;
		Thoughts				thoughts;
		const auto				posture = [&](double atMinute, bool episode = false, std::string_view band = "Low") {
			   return named(postureFor(
				   figure, {.episode = episode, .band = band, .thoughts = &thoughts, .rowFeelings = feelings, .now = atMinute * kMinute}
			   ));
		};
		EXPECT_STREQ(posture(100.0), "tired");
		thoughts.record.push_back(
			{.id = 1, .feeling = delighted, .moodEffect = MoodEffect::timed(2.0F, 6.0F), .arrivedAt = 100.0 * kMinute, .lastRepeatedAt = 100.0 * kMinute}
		);
		thoughts.heldIds.push_back(1);
		thoughts.record.push_back({.id = 2, .feeling = other, .arrivedAt = 101.0 * kMinute, .lastRepeatedAt = 101.0 * kMinute});
		EXPECT_STREQ(posture(101.0), "joyful") << "a later thought does not end it";
		EXPECT_STREQ(posture(129.9), "joyful");
		EXPECT_STREQ(posture(130.1), "tired");
		EXPECT_STREQ(posture(101.0, true), "upset");
		EXPECT_STREQ(posture(101.0, false, "Collapsing"), "hurt");
		thoughts.record[0].lastRepeatedAt = 200.0 * kMinute;
		EXPECT_STREQ(posture(205.0), "joyful");
		EXPECT_STREQ(posture(231.0), "tired");

		EXPECT_TRUE(postureFeelingProblems("Human", figure, types.types).empty());
		assets::FigureDef misspelt = humanTable();
		misspelt.postureRules[3].feeling = "delihgted";
		EXPECT_EQ(
			postureFeelingProblems("Human", misspelt, types.types),
			std::vector<std::string>{"[Human] <postures>: <when feeling=\"delihgted\"> names no feeling, so it never matches"}
		);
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
