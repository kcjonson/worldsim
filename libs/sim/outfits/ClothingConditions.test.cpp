// The conditions' definitions, and reading which of them are so for somebody: the shipped ones against the shipped
// vocabulary, and a danger the game doesn't have, added the way it would be.

#include "ChooseClothes.h"
#include "ClothingConditions.h"

#include <ecs/ShippedConfig.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <ecs/components/Task.h>
#include <ecs/systems/TimeSystem.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>
#include <vector>

using namespace outfits;

namespace {

	class ClothingConditionsTest : public ::testing::Test {
	  protected:
		void SetUp() override { colonist = world.createEntity(); }

		ClothingConditionsLoad loadText(const std::string& body, const conditions::ConditionVocabulary& vocabulary) const {
			std::ofstream(folder.path() / "mod.xml") << "<ClothingConditions>" << body << "</ClothingConditions>";
			return loadClothingConditions(folder.path(), vocabulary, kEffects);
		}

		const std::vector<std::string> kEffects{"warmth", "radiation"}; // That garments have.

		test_support::TempFolder folder{"clothing-conditions"};
		ecs::World				 world;
		ecs::EntityID			 colonist = ecs::kInvalidEntity;
	};

	TEST_F(ClothingConditionsTest, TheShippedOnesReadTheWorkTheClockAndSleep) {
		const auto&					 vocabulary = ecs::testing::shippedVocabulary();
		const ClothingConditionsLoad load = loadClothingConditions(ecs::testing::repoConfig() / "outfits" / "conditions", vocabulary, kEffects);
		EXPECT_EQ(load.errors, std::vector<std::string>{});
		EXPECT_EQ(load.warnings, std::vector<std::string>{});
		ASSERT_EQ(load.conditions.all.size(), 4U);
		const ClothingCondition* always = load.conditions.find("always");
		const ClothingCondition* sleep = load.conditions.find("sleep");
		ASSERT_TRUE(always != nullptr && sleep != nullptr);
		EXPECT_TRUE(always->always());
		EXPECT_FALSE(sleep->always());

		const std::vector<assets::WorkRow>& rows = ecs::testing::shippedEntries().workRows;
		const auto							felling = std::ranges::find(rows, "fell_trees", &assets::WorkRow::id);
		ASSERT_NE(felling, rows.end());
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		ecs::Task& task = world.addComponent<ecs::Task>(colonist, ecs::Task{});

		const size_t sleepIndex = static_cast<size_t>(sleep - load.conditions.all.data());
		Moment		 moment = readMoment({.definitions = load.conditions, .vocabulary = vocabulary, .world = world, .colonist = colonist, .rows = rows});
		EXPECT_FALSE(moment.holds[sleepIndex]);
		EXPECT_TRUE(moment.work.empty());
		EXPECT_NEAR(moment.hour.value_or(0.0), 6.0, 1.0e-6);
		EXPECT_TRUE(moment.amounts.empty());

		task.chain.depth = 1;
		task.chain.row = {static_cast<uint32_t>(felling - rows.begin())};
		task.boundForSleep = true;
		moment = readMoment({.definitions = load.conditions, .vocabulary = vocabulary, .world = world, .colonist = colonist, .rows = rows});
		EXPECT_TRUE(moment.holds[sleepIndex]);
		EXPECT_EQ(moment.work, (std::vector<std::string>{"fell_trees", "gathering"}));
	}

	// Scenario 16: a definition, a term that senses it, and garments with a number for it. No rule knows its name.
	TEST_F(ClothingConditionsTest, ANewDangerIsADefinitionAndATerm) {
		assets::ConditionConfig config;
		config.terms = {
			{.name = "irradiated", .result = conditions::ValueType::Truth, .resultSymbols = {}, .parameters = {}},
			{.name = "radiation_dose", .result = conditions::ValueType::Number, .resultSymbols = {}, .parameters = {}},
		};
		conditions::ConditionVocabulary vocabulary;
		ASSERT_TRUE(vocabulary.declare(config).empty());
		ASSERT_FALSE(vocabulary.provide("irradiated", conditions::ValueType::Truth, {}, [](const auto&) { return conditions::TermValue::fromTruth(true); }));
		ASSERT_FALSE(vocabulary.provide("radiation_dose", conditions::ValueType::Number, {}, [](const auto&) { return conditions::TermValue::fromNumber(20.0); }));
		vocabulary.freeze();
		const ClothingConditionsLoad load = loadText(
			R"(<condition id="radiation" label="Exposed to radiation" group="Dangers" when="irradiated"><atLeast effect="radiation" amount="radiation_dose"/></condition>)",
			vocabulary
		);
		ASSERT_EQ(load.errors, std::vector<std::string>{});
		const Moment moment = readMoment({.definitions = load.conditions, .vocabulary = vocabulary, .world = world, .colonist = colonist, .rows = {}});
		ASSERT_EQ(moment.amounts.size(), 1U);
		EXPECT_EQ(moment.amounts[0].definition, 0U);
		EXPECT_FALSE(load.conditions.all[0].amount->staysOn);
		EXPECT_FLOAT_EQ(moment.amounts[0].amount, 20.0F);

		assets::GarmentDef coat;
		coat.wornIn = {assets::ClothingSlot::Outerwear};
		assets::GarmentDef suit = coat;
		suit.effects = {{.name = "radiation", .value = 25.0F}};
		const std::vector<Candidate> around = {
			{.item = 11, .defName = "Coat", .garment = &coat, .owner = colonist, .worn = true},
			{.item = 12, .defName = "Suit", .garment = &suit, .distance = 30.0F},
		};
		const OutfitWeightsLoad weights = loadOutfitWeights(ecs::testing::repoConfig() / "outfits" / "weights.xml");
		ASSERT_EQ(weights.errors, std::vector<std::string>{});
		const ColonyOutfits colony(load.conditions);
		const ClothesChoice choice =
			chooseClothes({.colony = colony, .colonist = colonist, .moment = moment, .candidates = around, .weights = weights.weights});
		ASSERT_EQ(choice.wear.size(), 1U);
		EXPECT_EQ(choice.wear[0].candidate, 1U);
		EXPECT_EQ(choice.wear[0].putOnFor.definition, "radiation");
	}

	TEST_F(ClothingConditionsTest, AMistakeIsNamedAndLeftOut) {
		const auto& vocabulary = ecs::testing::shippedVocabulary();
		for (const auto& [text, message] : std::initializer_list<std::pair<const char*, const char*>>{
				 {R"(<condition id="a" label="A"/>)", "needs an 'id', a 'label', and a 'group'"},
				 {R"(<condition id="a" label="A" group="G" when="no_such_term"/>)", "'when'"},
				 {R"(<condition id="a" label="A" group="G" when="distance(self) > 1"/>)", "which nobody asks about clothes with"},
				 {R"(<condition id="a" label="A" group="G" asks="weather"/>)", "'asks' is work or hours"},
				 {R"(<condition id="a" label="A" group="G" rank="1"/>)", "unknown attribute 'rank'"},
				 {R"(<condition id="a" label="A" group="G"><atLeast effect="warmth" amount="mood"/></condition>)", "so it needs a 'when'"},
				 {R"(<condition id="a" label="A" group="G" when="asleep" asks="work"><atLeast effect="warmth" amount="mood"/></condition>)", "so it can't have an 'asks'"},
				 {R"(<condition id="a" label="A" group="G" when="asleep"><atLeast effect="warmth" amount="mood"/><atMost effect="warmth" amount="mood"/></condition>)", "has two amounts"},
				 {R"(<condition id="a" label="A" group="G" when="asleep"><atLeast effect="warmth" amount="mood" staysOn="flase"/></condition>)", "true or false, not \"flase\""},
				 {R"(<condition id="a" label="A" group="G" when="asleep"><atLeast amount="mood"/></condition>)", "needs an 'effect'"},
				 {R"(<condition id="a" label="A" group="G" when="asleep"><atMost effect="warmth" amount="asleep"/></condition>)", "'amount'"},
			 }) {
			const ClothingConditionsLoad load = loadText(text, vocabulary);
			EXPECT_TRUE(load.conditions.all.empty()) << text;
			ASSERT_EQ(load.errors.size(), 1U) << text;
			EXPECT_NE(load.errors[0].find(message), std::string::npos) << load.errors[0];
		}
		std::ofstream(folder.path() / "another.xml") << R"(<ClothingConditions><condition id="a" label="A" group="G"/></ClothingConditions>)";
		const ClothingConditionsLoad twice = loadText(R"(<condition id="a" label="A" group="G"/>)", vocabulary);
		ASSERT_EQ(twice.errors.size(), 1U);
		EXPECT_NE(twice.errors[0].find("another.xml"), std::string::npos) << twice.errors[0];
		EXPECT_NE(twice.errors[0].find("mod.xml"), std::string::npos) << twice.errors[0];
	}

	TEST_F(ClothingConditionsTest, AnAmountNoGarmentHelpsWithIsAWarning) {
		const ClothingConditionsLoad load = loadText(
			R"(<condition id="a" label="A" group="G" when="asleep"><atLeast effect="warmht" amount="mood"/></condition>)", ecs::testing::shippedVocabulary()
		);
		EXPECT_EQ(load.errors, std::vector<std::string>{});
		EXPECT_EQ(load.conditions.all.size(), 1U);
		ASSERT_EQ(load.warnings.size(), 1U);
		EXPECT_NE(load.warnings[0].find("\"warmht\""), std::string::npos) << load.warnings[0];
	}

	TEST_F(ClothingConditionsTest, EveryWeightIsInTheFile) {
		std::ofstream(folder.path() / "weights.xml") << "<OutfitWeights><farthest>-1</farthest><bare slot=\"Socks\">1</bare><reach>1</reach></OutfitWeights>";
		const OutfitWeightsLoad load = loadOutfitWeights(folder.path() / "weights.xml");
		EXPECT_EQ(load.errors.size(), 15U) << "one is below 0, twelve are missing, a slot is no slot, and an element is unknown";
	}

	TEST_F(ClothingConditionsTest, AWeightThatWouldBreakARuleIsRefused) {
		std::ifstream	  file(ecs::testing::repoConfig() / "outfits" / "weights.xml");
		const std::string shipped{std::istreambuf_iterator<char>(file), {}};
		for (const auto& [from, to, message] : std::initializer_list<std::array<const char*, 3>>{
				 {"<noLongerAskedFor>450<", "<noLongerAskedFor>390<", "<noLongerAskedFor> must be more"},
				 {"<forAnotherTime>140<", "<forAnotherTime>150<", "<forAnotherTime> must be less"},
				 {"<forAnotherTime>140<", "<forAnotherTime>125<", "<forAnotherTime> twice over must be more"},
				 {"<anyShort>350<", "<anyShort>250<", "<anyShort> must be more"},
				 {"<askedByCondition>10300<", "<askedByCondition>10230<", "<askedByCondition> must be more"},
				 {"<askedOfThem>29500<", "<askedOfThem>10300<", "<askedOfThem> must be more"},
				 {"<eachExtreme>4000<", "<eachExtreme>90<", "<eachExtreme> must be more"},
				 {"<bare slot=\"Tops\">1500<", "<bare slot=\"Tops\">1225<", "a <bare> must be more"},
				 {"<bare slot=\"Tops\">1500</bare>", "", "<bare slot=\"Tops\"> must be there"},
				 {"<bare slot=\"Tops\">", "<bare slot=\"Top\">", "no clothing slot \"Top\""},
				 {"<eachPast>4<", "<eachPast>91<", "<eachPast> must be no more"},
				 {"<eachShort>90<", "<eachShort>0<", "<eachShort> must be more"},
				 {"<askedOfThem>29500<", "<askedOfThem>1e12<", "from 0 to 100000"},
				 {"<margin>", "<margin>0.1</margin><margin>", "<margin> is there twice"},
				 {"<bare slot=\"Tops\">", "<bare slot=\"Bottoms\">", "<bare> is there twice"},
			 }) {
			std::string changed = shipped;
			ASSERT_NE(changed.find(from), std::string::npos) << from;
			changed.replace(changed.find(from), std::string(from).size(), to);
			std::ofstream(folder.path() / "weights.xml", std::ios::binary) << changed;
			const OutfitWeightsLoad load = loadOutfitWeights(folder.path() / "weights.xml");
			ASSERT_EQ(load.errors.size(), 1U) << to;
			EXPECT_NE(load.errors[0].find(message), std::string::npos) << load.errors[0];
		}
	}

} // namespace
