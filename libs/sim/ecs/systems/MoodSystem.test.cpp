#include "MoodSystem.h"

#include "../ColonyMembership.h"
#include "../ShippedConfig.test.h"
#include "../ThoughtTesting.test.h"
#include "../World.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"

#include <assets/ConfigValidator.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecs::test {

	namespace {
		// `wetness` is answered by nothing, so a `while` on it holds until the thought is ended.
		constexpr std::string_view kThoughtTypes = R"(
  <thought id="slept_on_ground" label="Slept on ground" importance="normal"><feeling is="annoyed" mood="-10" hours="24"/></thought>
  <thought id="slept_badly" label="Slept badly" importance="normal"><feeling is="annoyed" mood="-12" hours="24"/></thought>
  <thought id="vented" label="Vented" importance="normal"><feeling is="delighted" mood="+4" hours="12"/></thought>
  <thought id="vented_long" label="Vented long" importance="normal"><feeling is="delighted" mood="+8" hours="12"/></thought>
  <thought id="cheered" label="Cheered" importance="normal"><feeling is="delighted" mood="+30" while="wetness > 0" cause="the cause"/></thought>
  <thought id="elated" label="Elated" importance="normal"><feeling is="delighted" mood="+60" while="wetness > 0" cause="the cause"/></thought>
  <thought id="reeks_5" label="Reeks 5" importance="normal"><feeling is="annoyed" mood="-5" while="wetness > 0" cause="the cause"/></thought>
  <thought id="reeks_12" label="Reeks 12" importance="normal"><feeling is="annoyed" mood="-12" while="wetness > 0" cause="the cause"/></thought>
  <thought id="reeks_20" label="Reeks 20" importance="normal"><feeling is="annoyed" mood="-20" while="wetness > 0" cause="the cause"/></thought>
  <thought id="reeks_30" label="Reeks 30" importance="normal"><feeling is="annoyed" mood="-30" while="wetness > 0" cause="the cause"/></thought>
)";

		/// A cost for each of the shipped human's needs, by need type.
		using CostByNeed = std::array<float, kNeedTypeCount>;

		/// The listed needs at their costs and every other need at 0.
		CostByNeed costsOf(std::initializer_list<std::pair<NeedType, float>> costs) {
			CostByNeed all{};
			for (const auto& [need, cost] : costs) {
				all[static_cast<size_t>(need)] = cost;
			}
			return all;
		}

		CostByNeed shippedCosts() {
			const NeedsComponent needs = ecs::testing::shippedNeeds();
			CostByNeed			 costs{};
			for (size_t i = 0; i < kNeedTypeCount; ++i) {
				costs[i] = needs.get(static_cast<NeedType>(i)).moodCost;
			}
			return costs;
		}

		/// The need type's slot in the shipped human's need list, which a mood cause names.
		uint8_t humanSlot(NeedType need) {
			return static_cast<uint8_t>(*ecs::testing::shippedNeeds().slotOf(need));
		}

		constexpr const char* kTestConfig = R"(<?xml version="1.0"?>
<Mood>
  <Easing pointsPerGameHour="5"/>
  <NeedPenalty comfortable="70" warning="30" penaltyAtWarning="0.3"/>
  <Bands quietGameHours="6">
    <Band name="Content" from="55"/>
    <Band name="Low" from="30"/>
    <Band name="Very low" from="12"/>
    <Band name="Collapsing" from="0"/>
  </Bands>
  <Episodes>
    <Roll below="45" span="40" exponent="2" maxChance="0.3"/>
    <Start withinGameHours="1"/>
    <Shift most="10"/>
    <Relief ends="bottled_up"><Small mood="3" gameHours="6"/><Medium mood="8" gameHours="12"/><Large mood="15" gameHours="24"/></Relief>
    <Affinity start="1" rise="0.15" most="3" driftPerGameHour="0.002" traitShift="0.5" baselineMost="1.5" tendencyAt="2"/>
    <Refusal text="Not now"/>
  </Episodes>
</Mood>)";

		constexpr const char* kOtherConfig = R"(<?xml version="1.0"?>
<Mood>
  <Easing pointsPerGameHour="10"/>
  <NeedPenalty comfortable="80" warning="40" penaltyAtWarning="0.5"/>
  <Bands quietGameHours="6">
    <Band name="Bottom" from="0"/>
    <Band name="High" from="80"/>
    <Band name="Middling" from="40"/>
  </Bands>
  <Episodes>
    <Roll below="45" span="40" exponent="2" maxChance="0.3"/>
    <Start withinGameHours="1"/>
    <Shift most="10"/>
    <Relief ends="bottled_up"><Small mood="3" gameHours="6"/><Medium mood="8" gameHours="12"/><Large mood="15" gameHours="24"/></Relief>
    <Affinity start="1" rise="0.15" most="3" driftPerGameHour="0.002" traitShift="0.5" baselineMost="1.5" tendencyAt="2"/>
    <Refusal text="Not now"/>
  </Episodes>
</Mood>)";

		std::filesystem::path shippedMoodConfig() {
			return test_support::repoRoot() / "assets" / "world" / "creatures" / "Human" / "mood.xml";
		}
	} // namespace

	class MoodSystemTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ASSERT_TRUE(loadConfig(kTestConfig));
			for (const std::string& error : thoughtTypes.errors) {
				ADD_FAILURE() << error;
			}
			time = &world.registerSystem<TimeSystem>();
			thoughts = &world.registerSystem<ThoughtSystem>(thoughtTypes.types, 1U);
			world.registerSystem<MoodSystem>(config);
			colonist = spawnColonist();
			world.update(0.0F);
		}

		void TearDown() override { assets::ConfigValidator::clearErrors(); }

		bool loadConfig(const std::string& xml) {
			const std::filesystem::path path = temporary.path() / ("mood-" + std::to_string(tempFiles.size()) + ".xml");
			std::ofstream(path) << xml;
			tempFiles.push_back(path);
			return config.loadFromFile(path.parent_path(), path.filename());
		}

		/// A colonist with the shipped needs, costed at spawnCosts.
		EntityID spawnColonist() {
			const EntityID entity = world.createEntity();
			world.addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
			setCosts(entity, spawnCosts);
			return entity;
		}

		void setCosts(EntityID who, const CostByNeed& costs) {
			NeedsComponent& needs = *world.getComponent<NeedsComponent>(who);
			for (size_t i = 0; i < kNeedTypeCount; ++i) {
				needs.get(static_cast<NeedType>(i)).moodCost = costs[i];
			}
		}

		/// The shipped mood.xml, and the shipped need costs for the colonist and every later one.
		void useShippedTuning() {
			ASSERT_TRUE(config.loadFromFile(shippedMoodConfig().parent_path(), shippedMoodConfig().filename()));
			spawnCosts = shippedCosts();
			setCosts(colonist, spawnCosts);
		}

		ThoughtHandle give(std::string_view type) { return thoughts->create({.colonist = colonist, .eventType = thoughtTypes.type(type)}); }

		void setNeed(EntityID who, NeedType need, float value) { world.getComponent<NeedsComponent>(who)->get(need).value = value; }

		void advanceGameHours(float hours) {
			time->skipTime(hours * kSimulationSecondsPerGameHour);
			world.update(0.0F);
		}

		[[nodiscard]] const Mood& moodOf(EntityID who) const { return *world.getComponent<Mood>(who); }

		[[nodiscard]] static std::vector<std::string> validationMessages() {
			std::vector<std::string> messages;
			for (const assets::ValidationError& error : assets::ConfigValidator::getErrors()) {
				messages.push_back(error.message);
			}
			return messages;
		}

		/// The validator's messages for a config built from kTestConfig with one part swapped out.
		std::vector<std::string> validationMessagesWith(const std::string& original, const std::string& replacement) {
			std::string	 xml = kTestConfig;
			const size_t at = xml.find(original);
			EXPECT_NE(at, std::string::npos) << original;
			xml.replace(at, original.size(), replacement);
			loadConfig(xml);
			assets::ConfigValidator::clearErrors();
			EXPECT_FALSE(assets::ConfigValidator::validateMood(config));
			return validationMessages();
		}

		[[nodiscard]] static float sumOfContributions(const Mood& mood) {
			float sum = 0.0F;
			for (const float contribution : mood.needContributions) {
				sum += contribution;
			}
			for (const MoodThoughtContribution& contribution : mood.thoughtContributions) {
				sum += contribution.amount;
			}
			return sum;
		}

		testing::TestThoughtTypes		   thoughtTypes{kThoughtTypes};
		assets::MoodConfig				   config;
		// Hunger and thirst cost 50 each and every other need 0, so an empty need is -50 and a need at
		// 50 is -7.5 (penalty (70 - 50) / (70 - 30) x 0.3 = 0.15 of its cost).
		CostByNeed						   spawnCosts = costsOf({{NeedType::Hunger, 50.0F}, {NeedType::Thirst, 50.0F}});
		test_support::TempFolder		   temporary{"mood-config"};
		std::vector<std::filesystem::path> tempFiles;
		World							   world;
		TimeSystem*						   time = nullptr;
		ThoughtSystem*					   thoughts = nullptr;
		EntityID						   colonist = kInvalidEntity;
	};

	TEST_F(MoodSystemTest, ShippedConfigIsValidAndEveryShippedNeedCostsMood) {
		assets::MoodConfig shipped;
		ASSERT_TRUE(shipped.loadFromFile(shippedMoodConfig().parent_path(), shippedMoodConfig().filename()));
		assets::ConfigValidator::clearErrors();
		EXPECT_TRUE(assets::ConfigValidator::validateMood(shipped));
		const CostByNeed costs = shippedCosts();
		for (size_t i = 0; i < kNeedTypeCount; ++i) {
			EXPECT_GT(costs[i], 0.0F) << needIdOf(static_cast<NeedType>(i));
		}
	}

	TEST_F(MoodSystemTest, ShippedTuningGivesTheNeedsScore) {
		useShippedTuning();
		setNeed(colonist, NeedType::Hunger, 50.0F);
		setNeed(colonist, NeedType::Thirst, 20.0F);
		setNeed(colonist, NeedType::Energy, 70.0F);
		setNeed(colonist, NeedType::Bladder, 100.0F);
		setNeed(colonist, NeedType::Digestion, 0.0F);
		setNeed(colonist, NeedType::Hygiene, 30.0F);
		setNeed(colonist, NeedType::Recreation, 90.0F);
		setNeed(colonist, NeedType::Temperature, 10.0F);
		world.update(0.0F);
		// Penalties: hunger 0.15, thirst 0.3 + 0.7 x 10/30, digestion 1, hygiene 0.3, temperature
		// 0.3 + 0.7 x 20/30, the rest 0. Costs 25 hunger, 25 thirst, 10 digestion, 15 hygiene, 60
		// temperature: 3.75 + 13.3333 + 10 + 4.5 + 46 = 77.5833 off.
		EXPECT_NEAR(moodOf(colonist).target, 22.4167F, 0.001F);
	}

	TEST_F(MoodSystemTest, EachNeedAtItsWorstAloneTakesOffItsCost) {
		useShippedTuning();
		setNeed(colonist, NeedType::Temperature, 0.0F);
		world.update(0.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).needContributions[static_cast<size_t>(NeedType::Temperature)], -60.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 40.0F);

		setNeed(colonist, NeedType::Temperature, 100.0F);
		setNeed(colonist, NeedType::Hunger, 0.0F);
		world.update(0.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 75.0F);
	}

	// A met need gives no credit against an unmet one, and costing a need out moves no other need's cost.
	TEST_F(MoodSystemTest, AMetNeedGivesNoCreditAgainstAnUnmetOne) {
		useShippedTuning();
		const EntityID parched = spawnColonist();
		setNeed(colonist, NeedType::Hunger, 20.0F);
		setNeed(parched, NeedType::Hunger, 20.0F);
		setNeed(parched, NeedType::Thirst, 10.0F);
		world.update(0.0F);
		const auto hunger = static_cast<size_t>(NeedType::Hunger);
		const auto thirst = static_cast<size_t>(NeedType::Thirst);
		// Hunger at 20: penalty 0.3 + 0.7 x 10/30, of a cost of 25.
		const float hungerAt20 = -25.0F * (0.3F + (0.7F * 10.0F / 30.0F));
		EXPECT_FLOAT_EQ(moodOf(colonist).needContributions[hunger], hungerAt20);
		EXPECT_FLOAT_EQ(moodOf(parched).needContributions[hunger], hungerAt20) << "the same hunger costs the same, whatever thirst is";
		EXPECT_FLOAT_EQ(moodOf(colonist).target - moodOf(parched).target, -moodOf(parched).needContributions[thirst]);

		for (const EntityID who : {colonist, parched}) {
			world.getComponent<NeedsComponent>(who)->get(NeedType::Temperature).moodCost = 0.0F;
		}
		world.update(0.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).needContributions[hunger], hungerAt20) << "a need costed out moves no other need's cost";
		EXPECT_FLOAT_EQ(moodOf(parched).needContributions[thirst], -25.0F * (0.3F + (0.7F * 20.0F / 30.0F)));
	}

	TEST_F(MoodSystemTest, MildNeedsAddUp) {
		useShippedTuning();
		setNeed(colonist, NeedType::Hunger, 50.0F);
		setNeed(colonist, NeedType::Energy, 50.0F);
		setNeed(colonist, NeedType::Hygiene, 50.0F);
		world.update(0.0F);
		// Each at penalty 0.15 of its cost: 25, 20 and 15 x 0.15 = 3.75 + 3 + 2.25.
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 91.0F);
	}

	TEST_F(MoodSystemTest, NeedsScoreNeverGoesBelowZero) {
		useShippedTuning();
		for (size_t i = 0; i < kNeedTypeCount; ++i) {
			setNeed(colonist, static_cast<NeedType>(i), 0.0F);
		}
		world.update(0.0F);
		EXPECT_FLOAT_EQ(needsScore(moodOf(colonist).needContributions), 0.0F) << "the costs add to 180";
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 0.0F);

		give("vented");
		world.update(0.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 4.0F) << "a thought adds to a needs score of 0, not to -80";
	}

	TEST_F(MoodSystemTest, StartMoodGivesASpawnedColonistItsTargetAtOnce) {
		advanceGameHours(3.0F);
		const EntityID newcomer = spawnColonist();
		setNeed(newcomer, NeedType::Hunger, 0.0F);
		const Mood& mood = world.getSystem<MoodSystem>().startMood(newcomer);
		EXPECT_EQ(&mood, world.getComponent<Mood>(newcomer));
		EXPECT_FLOAT_EQ(mood.target, 50.0F);
		EXPECT_FLOAT_EQ(mood.value, 50.0F);
		EXPECT_EQ(mood.cause, (MoodCause{.kind = MoodCauseKind::Need, .needSlot = humanSlot(NeedType::Hunger)}));
		EXPECT_DOUBLE_EQ(mood.easedAt, time->simulationSeconds());
	}

	TEST_F(MoodSystemTest, TargetIsNeedsScorePlusHeldThoughts) {
		setNeed(colonist, NeedType::Hunger, 50.0F);
		give("slept_on_ground");
		give("vented");
		world.update(0.0F);

		const Mood& mood = moodOf(colonist);
		EXPECT_FLOAT_EQ(mood.needContributions[static_cast<size_t>(NeedType::Hunger)], -7.5F);
		EXPECT_FLOAT_EQ(mood.target, 100.0F - 7.5F - 10.0F + 4.0F);
		ASSERT_EQ(mood.thoughtContributions.size(), 2U);
		EXPECT_FLOAT_EQ(mood.thoughtContributions[0].amount, -10.0F);
		EXPECT_FLOAT_EQ(mood.thoughtContributions[1].amount, 4.0F);
	}

	TEST_F(MoodSystemTest, TargetClampsAtBothEnds) {
		give("cheered");
		world.update(0.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 100.0F);

		thoughts->endByCause(colonist, thoughtTypes.type("cheered"), ThoughtSubject::aboutNothing());
		setNeed(colonist, NeedType::Hunger, 0.0F);
		setNeed(colonist, NeedType::Thirst, 0.0F);
		give("reeks_5");
		world.update(0.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 0.0F);
	}

	TEST_F(MoodSystemTest, ContributorsSumToTargetBeforeClamping) {
		setNeed(colonist, NeedType::Hunger, 50.0F);
		setNeed(colonist, NeedType::Thirst, 20.0F);
		give("slept_on_ground");
		world.update(0.0F);
		EXPECT_FLOAT_EQ(kFullMood + sumOfContributions(moodOf(colonist)), moodOf(colonist).target);

		const ThoughtHandle lift = give("elated");
		ASSERT_NE(lift.thought, 0U);
		world.update(0.0F);
		const Mood& mood = moodOf(colonist);
		const float unclamped = kFullMood + sumOfContributions(mood);
		EXPECT_GT(unclamped, kFullMood);
		EXPECT_FLOAT_EQ(mood.target, kFullMood);
	}

	TEST_F(MoodSystemTest, NewColonistStartsAtTarget) {
		advanceGameHours(3.0F);
		const EntityID newcomer = spawnColonist();
		setNeed(newcomer, NeedType::Hunger, 0.0F);
		world.update(0.0F);
		EXPECT_FLOAT_EQ(moodOf(newcomer).target, 50.0F);
		EXPECT_FLOAT_EQ(moodOf(newcomer).value, 50.0F);
	}

	TEST_F(MoodSystemTest, EasesAtTheConfiguredRateAndNeverOvershoots) {
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 100.0F);
		const ThoughtHandle soaked = give("reeks_12");

		advanceGameHours(1.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 88.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 95.0F);
		advanceGameHours(1.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 90.0F);
		advanceGameHours(1.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 88.0F) << "stops at the target rather than passing it";
		advanceGameHours(5.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 88.0F);

		thoughts->end(soaked);
		advanceGameHours(0.5F);
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 90.5F) << "rises at the same rate";
		advanceGameHours(10.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 100.0F);
	}

	TEST_F(MoodSystemTest, NoMovementWithoutGameTime) {
		give("reeks_20");
		world.update(0.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).target, 80.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 100.0F);

		time->pause();
		for (int frame = 0; frame < 10; ++frame) {
			world.update(1.0F);
		}
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 100.0F) << "paused, no game time passes";

		time->setSpeed(GameSpeed::VeryFast);
		world.update(6.0F);
		EXPECT_FLOAT_EQ(moodOf(colonist).value, 95.0F) << "6 real seconds at 10x is one game hour";
	}

	TEST_F(MoodSystemTest, CauseIsTheLargestNegativeNeedOrThought) {
		world.update(0.0F);
		EXPECT_EQ(moodOf(colonist).cause.kind, MoodCauseKind::None);

		give("vented_long");
		world.update(0.0F);
		EXPECT_EQ(moodOf(colonist).cause.kind, MoodCauseKind::None) << "a positive thought is never the cause";

		setNeed(colonist, NeedType::Hunger, 50.0F);
		setNeed(colonist, NeedType::Thirst, 40.0F);
		world.update(0.0F);
		EXPECT_EQ(moodOf(colonist).cause, (MoodCause{.kind = MoodCauseKind::Need, .needSlot = humanSlot(NeedType::Thirst)}));

		const ThoughtHandle sleptOnGround = give("slept_badly");
		world.update(0.0F);
		EXPECT_EQ(moodOf(colonist).cause, (MoodCause{.kind = MoodCauseKind::Thought, .thought = sleptOnGround.thought}));

		setNeed(colonist, NeedType::Hunger, 0.0F);
		world.update(0.0F);
		EXPECT_EQ(moodOf(colonist).cause, (MoodCause{.kind = MoodCauseKind::Need, .needSlot = humanSlot(NeedType::Hunger)}));
	}

	TEST_F(MoodSystemTest, BandBoundaries) {
		EXPECT_EQ(config.bandFor(100.0F).name, "Content");
		EXPECT_EQ(config.bandFor(55.0F).name, "Content");
		EXPECT_EQ(config.bandFor(54.0F).name, "Low");
		EXPECT_EQ(config.bandFor(54.9F).name, "Low");
		EXPECT_EQ(config.bandFor(30.0F).name, "Low");
		EXPECT_EQ(config.bandFor(29.0F).name, "Very low");
		EXPECT_EQ(config.bandFor(12.0F).name, "Very low");
		EXPECT_EQ(config.bandFor(11.9F).name, "Collapsing");
		EXPECT_EQ(config.bandFor(11.0F).name, "Collapsing");
		EXPECT_EQ(config.bandFor(0.0F).name, "Collapsing");
	}

	// A colony member whose mood drops into a band that toasts is told of once a drop: staying in it or rising tells nothing,
	// a band without a toast tells nothing, and dropping in again tells again. A stranger's drop tells nothing.
	TEST_F(MoodSystemTest, ADropIntoABandThatToastsIsToldOnceADrop) {
		std::string		  xml = kTestConfig;
		const std::string plain = R"(<Band name="Very low" from="12"/>)";
		xml.replace(xml.find(plain), plain.size(), R"(<Band name="Very low" from="12" toast="warn"/>)");
		ASSERT_TRUE(loadConfig(xml));
		ASSERT_EQ(config.bands()[2].toast, assets::ToastLevel::Warn);
		ASSERT_EQ(config.bands()[3].toast, assets::ToastLevel::None) << "left out, none";
		std::vector<std::pair<EntityID, std::string>> told;
		world.getSystem<MoodSystem>().setBandDropCallback([&told](EntityID who, const assets::MoodBand& band) { told.emplace_back(who, band.name); });
		joinColony(world, colonist);
		const EntityID stranger = spawnColonist();
		world.update(0.0F);
		const std::vector<std::pair<EntityID, std::string>> once = {{colonist, "Very low"}};

		// Hunger costs 50 and the thought 30: a target of 20.
		setNeed(colonist, NeedType::Hunger, 0.0F);
		setNeed(stranger, NeedType::Hunger, 0.0F);
		const ThoughtHandle reeks = give("reeks_30");
		thoughts->create({.colonist = stranger, .eventType = thoughtTypes.type("reeks_30")});
		advanceGameHours(20.0F);
		EXPECT_EQ(config.bandFor(moodOf(colonist).value).name, "Very low");
		EXPECT_EQ(told, once);
		advanceGameHours(5.0F);
		EXPECT_EQ(told, once) << "staying in it tells nothing";

		thoughts->end(reeks);
		advanceGameHours(10.0F);
		EXPECT_EQ(config.bandFor(moodOf(colonist).value).name, "Low");
		EXPECT_EQ(told, once) << "rising tells nothing";
		give("reeks_30");
		advanceGameHours(10.0F);
		EXPECT_EQ(told.size(), 2U) << "dropping in again tells again";

		give("reeks_12");
		advanceGameHours(5.0F);
		EXPECT_EQ(config.bandFor(moodOf(colonist).value).name, "Collapsing");
		EXPECT_EQ(told.size(), 2U) << "a band with no toast tells nothing";
	}

	// One hovering at a band's edge is told once: for the config's quiet hours after a band toast he is told of no drop
	// back into the band announced, but a drop to a worse band is told at once; once the hours pass, a drop is told again.
	TEST_F(MoodSystemTest, ABandToastIsQuietWhileHeHoversAtItsEdge) {
		std::string xml = kTestConfig;
		for (const std::string band : {R"(<Band name="Very low" from="12")", R"(<Band name="Collapsing" from="0")"}) {
			xml.replace(xml.find(band), band.size(), band + R"( toast="warn")");
		}
		const std::string quietHours = R"(quietGameHours="6")";
		xml.replace(xml.find(quietHours), quietHours.size(), R"(quietGameHours="12")");
		ASSERT_TRUE(loadConfig(xml));
		ASSERT_FLOAT_EQ(config.bandQuietGameHours(), 12.0F);
		std::vector<std::string> told;
		world.getSystem<MoodSystem>().setBandDropCallback([&told](EntityID, const assets::MoodBand& band) { told.push_back(band.name); });
		joinColony(world, colonist);

		// Hunger costs 50 and the thought 30: a target of 20, Very low; without the thought 50, Low.
		setNeed(colonist, NeedType::Hunger, 0.0F);
		advanceGameHours(10.0F);
		ThoughtHandle reeks = give("reeks_30");
		advanceGameHours(6.0F);
		ASSERT_EQ(told, std::vector<std::string>{"Very low"});
		thoughts->end(reeks);
		advanceGameHours(3.0F);
		ASSERT_EQ(config.bandFor(moodOf(colonist).value).name, "Low") << "he rose back over the edge";
		reeks = give("reeks_30");
		advanceGameHours(2.0F);
		ASSERT_EQ(config.bandFor(moodOf(colonist).value).name, "Very low");
		EXPECT_EQ(told, std::vector<std::string>{"Very low"}) << "back in the band he was told of, within the quiet hours";

		const ThoughtHandle twelve = give("reeks_12");
		advanceGameHours(3.0F);
		ASSERT_EQ(config.bandFor(moodOf(colonist).value).name, "Collapsing");
		EXPECT_EQ(told, (std::vector<std::string>{"Very low", "Collapsing"})) << "a worse band is news at once, within the quiet hours";

		// Up to Low and down again, the quiet hours long past.
		thoughts->end(twelve);
		thoughts->end(reeks);
		advanceGameHours(10.0F);
		ASSERT_EQ(config.bandFor(moodOf(colonist).value).name, "Low");
		advanceGameHours(5.0F);
		give("reeks_30");
		advanceGameHours(10.0F);
		EXPECT_EQ(told, (std::vector<std::string>{"Very low", "Collapsing", "Very low"}));
	}

	// The mood cause as the player reads it: a need by its label, a thought by its type's label, and nothing when nothing
	// pulls his mood down.
	TEST_F(MoodSystemTest, TheMoodCauseReadsAsItsLabel) {
		const auto causeOf = [this] {
			return moodCauseLabel(moodOf(colonist), *world.getComponent<NeedsComponent>(colonist), world.getComponent<Thoughts>(colonist), thoughtTypes.types);
		};
		EXPECT_EQ(causeOf(), "") << "every need full and no thought";
		setNeed(colonist, NeedType::Hunger, 0.0F);
		give("reeks_30");
		world.update(0.0F);
		EXPECT_EQ(causeOf(), "Hunger") << "50 from hunger against 30 from the thought";
		setNeed(colonist, NeedType::Hunger, 100.0F);
		world.update(0.0F);
		EXPECT_EQ(causeOf(), "Reeks 30");
	}

	// A band's toast is one of the levels; anything else is a problem naming the band.
	TEST_F(MoodSystemTest, ABandsToastIsOneOfTheLevels) {
		std::string		  xml = kTestConfig;
		const std::string plain = R"(<Band name="Very low" from="12"/>)";
		xml.replace(xml.find(plain), plain.size(), R"(<Band name="Very low" from="12" toast="loud"/>)");
		EXPECT_FALSE(loadConfig(xml));
		ASSERT_EQ(config.problems().size(), 1U) << ::testing::PrintToString(config.problems());
		EXPECT_NE(config.problems().front().find("toast"), std::string::npos) << config.problems().front();

		xml = kTestConfig;
		xml.replace(xml.find(plain), plain.size(), R"(<Band name="Very low" from="12" toats="warn"/>)");
		EXPECT_FALSE(loadConfig(xml)) << "a band takes name, from, and toast only";
		ASSERT_EQ(config.problems().size(), 1U) << ::testing::PrintToString(config.problems());
		EXPECT_NE(config.problems().front().find("unknown attribute 'toats'"), std::string::npos) << config.problems().front();

		xml = kTestConfig;
		const std::string bands = R"(<Bands quietGameHours="6">)";
		xml.replace(xml.find(bands), bands.size(), "<Bands>");
		EXPECT_FALSE(loadConfig(xml)) << "the quiet hours are required";
		ASSERT_EQ(config.problems().size(), 1U) << ::testing::PrintToString(config.problems());
		EXPECT_NE(config.problems().front().find("quietGameHours"), std::string::npos) << config.problems().front();
	}

	TEST_F(MoodSystemTest, ConfigValuesAreReadNotConstants) {
		ASSERT_TRUE(loadConfig(kOtherConfig));
		assets::ConfigValidator::clearErrors();
		ASSERT_TRUE(assets::ConfigValidator::validateMood(config));
		setCosts(colonist, costsOf({{NeedType::Hunger, 25.0F}, {NeedType::Energy, 75.0F}}));

		EXPECT_EQ(config.bandFor(80.0F).name, "High");
		EXPECT_EQ(config.bandFor(79.0F).name, "Middling");
		EXPECT_EQ(config.bandFor(40.0F).name, "Middling");
		EXPECT_EQ(config.bandFor(39.0F).name, "Bottom");

		setNeed(colonist, NeedType::Energy, 60.0F);
		give("reeks_30");
		advanceGameHours(1.0F);
		const Mood& mood = moodOf(colonist);
		// Energy at 60 is halfway down the mild part of an 80 / 40 curve: penalty 0.25, cost 75.
		EXPECT_FLOAT_EQ(mood.needContributions[static_cast<size_t>(NeedType::Energy)], -18.75F);
		EXPECT_FLOAT_EQ(mood.needContributions[static_cast<size_t>(NeedType::Thirst)], 0.0F) << "thirst costs nothing here";
		EXPECT_FLOAT_EQ(mood.target, 100.0F - 18.75F - 30.0F);
		EXPECT_FLOAT_EQ(mood.value, 90.0F) << "10 points per game hour";
	}

	TEST_F(MoodSystemTest, ValidationRejectsABrokenConfig) {
		ASSERT_TRUE(loadConfig(R"(<?xml version="1.0"?>
<Mood>
  <Easing pointsPerGameHour="5"/>
  <NeedPenalty comfortable="30" warning="70" penaltyAtWarning="0.3"/>
  <Bands quietGameHours="6"><Band name="Content" from="55"/></Bands>
  <Episodes>
    <Roll below="45" span="40" exponent="2" maxChance="0.3"/>
    <Start withinGameHours="1"/>
    <Shift most="10"/>
    <Relief ends="bottled_up"><Small mood="3" gameHours="6"/><Medium mood="8" gameHours="12"/><Large mood="15" gameHours="24"/></Relief>
    <Affinity start="1" rise="0.15" most="3" driftPerGameHour="0.002" traitShift="0.5" baselineMost="1.5" tendencyAt="2"/>
    <Refusal text="Not now"/>
  </Episodes>
</Mood>)"));
		assets::ConfigValidator::clearErrors();
		EXPECT_FALSE(assets::ConfigValidator::validateMood(config));
		const std::vector<std::string> messages = validationMessages();
		ASSERT_EQ(messages.size(), 2U);
		EXPECT_EQ(
			messages,
			(std::vector<std::string>{
				"NeedPenalty needs 0 < warning < comfortable <= 100",
				"The lowest band must start at 0 or below so every mood has a band",
			})
		);
	}

	TEST_F(MoodSystemTest, ValidationRejectsAZeroOrNegativeEasingRate) {
		const std::string easing = R"(<Easing pointsPerGameHour="5"/>)";
		EXPECT_EQ(
			validationMessagesWith(easing, R"(<Easing pointsPerGameHour="0"/>)"),
			std::vector<std::string>{"Easing pointsPerGameHour must be a positive number"}
		);
		EXPECT_EQ(
			validationMessagesWith(easing, R"(<Easing pointsPerGameHour="-2"/>)"),
			std::vector<std::string>{"Easing pointsPerGameHour must be a positive number"}
		);
	}

	// A need's cost is on its own <Need> in the needs folder; mood.xml holds no list of needs.
	TEST_F(MoodSystemTest, ValidationRejectsAnUnknownElement) {
		for (const char* element : {"NeedCosts", "NeedWeights"}) {
			const std::string			   list = std::string("<") + element + R"(><Need name="Hunger" cost="25"/></)" + element + ">";
			const std::vector<std::string> messages = validationMessagesWith("<Bands ", list + "<Bands ");
			const std::string			   file = tempFiles.back().filename().generic_string();
			EXPECT_EQ(messages, std::vector<std::string>{file + ": unknown element <" + element + ">"});
		}
	}

	TEST_F(MoodSystemTest, ValidationRejectsBandsStartingAtTheSameMood) {
		EXPECT_EQ(
			validationMessagesWith(R"(<Band name="Very low" from="12"/>)", R"(<Band name="Very low" from="30"/>)"),
			std::vector<std::string>{"Bands 'Low' and 'Very low' start at the same mood"}
		);
	}

} // namespace ecs::test
