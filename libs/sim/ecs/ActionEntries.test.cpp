// resolveActionEntries: the shipped entries resolve to their pinned values, and each entry
// content the engine's rules refuse is refused with its exact text.

#include "ActionEntries.h"

#include "ShippedConfig.test.h"
#include "ThoughtTesting.test.h"
#include "systems/ShippedPriorityConfig.test.h"

#include <assets/EntryLoader.h>
#include <assets/ShippedEntries.test.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace ecs::test {

	namespace {
		/// The rungs the shipped behaviors name.
		std::vector<std::string> shippedRungs() {
			EXPECT_TRUE(loadShippedPriorityConfig());
			return assets::PriorityConfig::Get().rungs();
		}


		/// The shipped behaviors, actions, and facts copied under a fresh temp root, for a case to change one thing in.
		class ActionEntriesTest : public ::testing::Test {
		  protected:
			/// A test that tries several changes calls this again for each, and gets a fresh root each time.
			void SetUp() override {
				temporary.emplace("action-entries");
				root = temporary->path();
				const std::filesystem::path shipped = test_support::repoRoot() / "assets" / "config";
				for (const char* folder : {"behaviors", "actions", "facts"}) {
					std::filesystem::copy(shipped / folder, root / folder, std::filesystem::copy_options::recursive);
				}
				std::filesystem::create_directories(root / "work");
				std::filesystem::create_directories(root / "orders");
			}

			void write(const std::string& relative, const std::string& body) const {
				std::filesystem::create_directories((root / relative).parent_path());
				std::ofstream(root / relative) << body;
			}

			/// Replace the first `from` in the copied shipped file `relative` with `to`; fails the test when it is not there.
			void change(const std::string& relative, const std::string& from, const std::string& to) const {
				std::ifstream	  in(root / relative);
				std::string		  text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
				const std::size_t at = text.find(from);
				ASSERT_NE(at, std::string::npos) << relative << " holds no " << from;
				in.close();
				text.replace(at, from.size(), to);
				std::ofstream(root / relative) << text;
			}

			/// The library in the temp root; fails the test when it does not load.
			[[nodiscard]] assets::EntryLibrary loaded() const {
				assets::EntrySources sources{.configRoot = root, .rungs = shippedRungs()};
				sources.definitionId = [](std::string_view name) -> std::optional<uint32_t> {
					const auto found = assets::testing::shippedDefinitionNames().find(name);
					return found == assets::testing::shippedDefinitionNames().end() ? std::nullopt : std::optional<uint32_t>(found->second);
				};
				assets::EntryLoad load = assets::loadEntries(sources);
				EXPECT_TRUE(load.errors.empty()) << ::testing::PrintToString(load.errors);
				return std::move(load.library);
			}

			/// The resolver's load over the library in the temp root.
			[[nodiscard]] ActionEntriesLoad resolved() const { return resolveActionEntries(loaded()); }

			std::optional<test_support::TempFolder> temporary;
			std::filesystem::path					root;
		};

		/// One field-by-field expectation of an action's resolved values, its rows as `describe` writes them.
		struct Values {
			const char*				 name;
			assets::ActionDuration	 duration;
			float					 seconds;
			bool					 interruptable;
			bool					 freeHands;
			assets::Pays			 pays;
			const char*				 skill;
			ActionBound				 bound;
			const char*				 primary;
			std::vector<std::string> rows;
		};

		/// The label the shipped human gives the need its row names, by the need ids of the entries' library.
		[[nodiscard]] std::string labelOf(const std::vector<std::string>& needIds, assets::NeedId need) {
			const std::vector<NeedLevel>& human = testing::shippedNeedLevels().shared()->needs;
			return std::ranges::find(human, needIds[need.index], &NeedLevel::name)->label;
		}

		/// A row in words: its element, then what it carries.
		[[nodiscard]] std::string describe(const EffectRow& row, const std::vector<std::string>& needIds) {
			std::ostringstream text;
			if (const auto* restore = std::get_if<RestoreRow>(&row)) {
				text << "restore " << labelOf(needIds, restore->need) << " " << restore->amount << (restore->fromNutrition ? " nutrition" : "")
					 << (restore->bySleepQuality ? " sleep_quality" : "");
			} else if (const auto* consume = std::get_if<ConsumeRow>(&row)) {
				text << "consume " << assets::capabilityName(consume->capability) << " " << consume->count;
			} else if (std::holds_alternative<TakeRow>(row)) {
				text << "take";
			} else if (std::holds_alternative<PutRow>(row)) {
				text << "put";
			} else if (const auto* work = std::get_if<WorkRow>(&row)) {
				text << "work " << work->skill << (work->down ? " down" : " up");
			} else if (const auto* strip = std::get_if<StripRow>(&row)) {
				text << (strip->work == fields::StripWork::Sow	  ? "sow "
						 : strip->work == fields::StripWork::Reap ? "reap "
																  : "till ")
					 << strip->skill << " " << strip->squareMetersPerHour;
				if (strip->work == fields::StripWork::Till) {
					text << " or " << strip->stubbleSquareMetersPerHour;
				}
			} else if (std::holds_alternative<CraftRow>(row)) {
				text << "craft";
			} else if (const auto* spawn = std::get_if<SpawnRow>(&row)) {
				text << "spawn " << spawn->def << (spawn->intoHands ? " into hands" : "");
				if (spawn->unlessAt.has_value()) {
					text << " unless at " << assets::capabilityName(*spawn->unlessAt);
				}
			} else {
				text << "install";
			}
			return text.str();
		}

		[[nodiscard]] std::vector<std::string> describe(const ActionValues& values, const std::vector<std::string>& needIds) {
			std::vector<std::string> rows;
			for (const EffectRow& row : values.effects) {
				rows.push_back(describe(row, needIds));
			}
			return rows;
		}

		/// The id of the need the action serves, its primary row's; empty for an action with no primary row.
		[[nodiscard]] std::string primaryNeed(const ActionValues& values, const std::vector<std::string>& needIds) {
			return values.primaryRow == kNoRow ? std::string() : needIds[std::get<RestoreRow>(values.effects[values.primaryRow]).need.index];
		}

		/// One change to a shipped file and the one error it gives.
		struct Case {
			std::string file;
			std::string from;
			std::string to;
			std::string error;
		};

	} // namespace

	// The literals pin each shipped action's values: the one place a shipped value drifting from them shows.
	TEST_F(ActionEntriesTest, TheShippedEntriesResolveToTheirPinnedValues) {
		using enum assets::ActionDuration;
		using assets::Pays;
		constexpr const char*	  kNone = "";
		const std::vector<Values> expected = {
			{"pickup", Seconds, 30.0F, false, true, Pays::End, "", ActionBound::None, kNone, {"take"}},
			{"withdraw", Seconds, 30.0F, false, true, Pays::End, "", ActionBound::None, kNone, {"take"}},
			{"harvest", FromDurability, 0.0F, true, true, Pays::End, "Harvesting", ActionBound::None, kNone, {"take"}},
			{"craft", FromJob, 0.0F, true, true, Pays::End, "", ActionBound::None, kNone, {"craft"}},
			{"deposit", Seconds, 60.0F, false, false, Pays::End, "", ActionBound::None, kNone, {"put"}},
			{"till", OpenEnded, 0.0F, true, true, Pays::Along, "Farming", ActionBound::Strip, kNone, {"till Farming 2 or 8"}},
			{"sow", OpenEnded, 0.0F, true, false, Pays::Along, "Farming", ActionBound::Strip, kNone, {"sow Farming 60"}},
			{"reap", OpenEnded, 0.0F, true, true, Pays::Along, "Farming", ActionBound::Strip, kNone, {"reap Farming 40"}},
		};
		const ActionEntriesLoad load = resolved();
		EXPECT_TRUE(load.errors.empty()) << ::testing::PrintToString(load.errors);
		EXPECT_EQ(load.actions.of(loaded().findAction("craft")).entry, loaded().findAction("craft")) << "the craft's entry, held by its handle";
		for (const Values& want : expected) {
			SCOPED_TRACE(want.name);
			const ActionValues& got = load.actions.of(loaded().findAction(want.name));
			EXPECT_TRUE(got.entry.valid());
			EXPECT_EQ(got.duration, want.duration);
			EXPECT_FLOAT_EQ(got.seconds, want.seconds);
			EXPECT_EQ(got.interruptable, want.interruptable);
			EXPECT_EQ(got.freeHands, want.freeHands);
			EXPECT_EQ(got.pays, want.pays);
			EXPECT_FLOAT_EQ(got.curve, 1.0F);
			EXPECT_EQ(got.skill, want.skill);
			EXPECT_EQ(got.bound, want.bound);
			EXPECT_EQ(got.effects.size(), want.rows.size());
			EXPECT_EQ(describe(got, load.actions.needIds), want.rows);
			EXPECT_EQ(primaryNeed(got, load.actions.needIds), want.primary);
		}
		EXPECT_FLOAT_EQ(load.actions.groundSleepQuality, 0.5F);

		// human/eat is a chain's action, held by its handle, with its values.
		const ActionValues& eat = load.actions.of(loaded().findAction("human/eat"));
		EXPECT_EQ(eat.duration, OpenEnded);
		EXPECT_FLOAT_EQ(eat.seconds, 0.0F);
		EXPECT_FALSE(eat.interruptable);
		EXPECT_TRUE(eat.freeHands);
		EXPECT_EQ(eat.pays, Pays::Along) << "an open-ended eat pays each unit as it eats it";
		EXPECT_FLOAT_EQ(eat.curve, 1.0F);
		EXPECT_EQ(eat.skill, "");
		EXPECT_EQ(eat.bound, ActionBound::Consume);
		EXPECT_EQ(eat.boundRow, 0U);
		const auto& eaten = std::get<ConsumeRow>(eat.effects[0]);
		EXPECT_FLOAT_EQ(eaten.seconds, 120.0F) << "a unit every 2 game minutes";
		EXPECT_FLOAT_EQ(eaten.upTo, 95.0F) << "until hunger reaches 95";
		EXPECT_EQ(load.actions.needIds[eaten.need.index], "hunger");
		EXPECT_EQ(eat.effects.size(), 3U);
		EXPECT_EQ(
			describe(eat, load.actions.needIds),
			(std::vector<std::string>{"consume edible 1", "restore Hunger 100 nutrition", "restore Digestion -100 nutrition"})
		);
		EXPECT_EQ(primaryNeed(eat, load.actions.needIds), "hunger");
		EXPECT_EQ(eat.label, "Eat");

		// human/sleep is a chain's action, held by its handle, with its values.
		const ActionValues& sleep = load.actions.of(loaded().findAction("human/sleep"));
		EXPECT_EQ(sleep.duration, Seconds);
		EXPECT_FLOAT_EQ(sleep.seconds, 28800.0F);
		EXPECT_TRUE(sleep.interruptable);
		EXPECT_FALSE(sleep.freeHands);
		EXPECT_EQ(sleep.pays, Pays::Along);
		EXPECT_FLOAT_EQ(sleep.curve, 1.0F);
		EXPECT_EQ(sleep.skill, "");
		EXPECT_EQ(sleep.bound, ActionBound::None);
		EXPECT_EQ(sleep.effects.size(), 1U);
		EXPECT_EQ(describe(sleep, load.actions.needIds), std::vector<std::string>{"restore Energy 100 sleep_quality"});
		EXPECT_EQ(primaryNeed(sleep, load.actions.needIds), "energy");
		EXPECT_TRUE(sleep.asleep);
		EXPECT_EQ(sleep.motion, "sleep");
		EXPECT_EQ(sleep.label, "Sleep");

		// human/wash is a chain's action, held by its handle, with its values.
		const ActionValues& wash = load.actions.of(loaded().findAction("human/wash"));
		EXPECT_EQ(wash.duration, Seconds);
		EXPECT_FLOAT_EQ(wash.seconds, 1080.0F);
		EXPECT_FALSE(wash.interruptable);
		EXPECT_TRUE(wash.freeHands);
		EXPECT_EQ(wash.pays, Pays::End);
		EXPECT_FLOAT_EQ(wash.curve, 1.0F);
		EXPECT_EQ(wash.skill, "");
		EXPECT_EQ(wash.bound, ActionBound::None);
		EXPECT_EQ(wash.effects.size(), 1U);
		EXPECT_EQ(describe(wash, load.actions.needIds), std::vector<std::string>{"restore Hygiene 100"});
		EXPECT_EQ(primaryNeed(wash, load.actions.needIds), "hygiene");
		EXPECT_EQ(wash.label, "Wash");

		// common/drink is a chain's action, held by its handle, with its values.
		const ActionValues& drink = load.actions.of(loaded().findAction("common/drink"));
		EXPECT_EQ(drink.duration, Seconds);
		EXPECT_FLOAT_EQ(drink.seconds, 180.0F);
		EXPECT_FALSE(drink.interruptable);
		EXPECT_TRUE(drink.freeHands);
		EXPECT_EQ(drink.pays, Pays::End);
		EXPECT_FLOAT_EQ(drink.curve, 1.0F);
		EXPECT_EQ(drink.skill, "");
		EXPECT_EQ(drink.bound, ActionBound::None);
		EXPECT_EQ(drink.effects.size(), 2U);
		EXPECT_EQ(describe(drink, load.actions.needIds), (std::vector<std::string>{"restore Thirst 100", "restore Bladder -15"}));
		EXPECT_EQ(primaryNeed(drink, load.actions.needIds), "thirst");
		EXPECT_EQ(drink.label, "Drink");

		// The reliefs are chains' actions, held by their handles, each with its values.
		struct Relief {
			const char*				 id;
			float					 seconds;
			const char*				 primary;
			std::vector<std::string> rows;
		};
		for (const Relief& relief : {
				 Relief{"human/urinate", 120.0F, "bladder", {"restore Bladder 100"}},
				 Relief{"human/defecate", 240.0F, "digestion", {"restore Digestion 100", "spawn Misc_BioPile unless at toilet"}},
				 Relief{"human/relieve_both", 300.0F, "bladder", {"restore Bladder 100", "restore Digestion 100", "spawn Misc_BioPile unless at toilet"}},
			 }) {
			SCOPED_TRACE(relief.id);
			const ActionValues& values = load.actions.of(loaded().findAction(relief.id));
			EXPECT_EQ(values.duration, Seconds);
			EXPECT_FLOAT_EQ(values.seconds, relief.seconds);
			EXPECT_FALSE(values.interruptable);
			EXPECT_FALSE(values.freeHands);
			EXPECT_EQ(values.pays, Pays::End);
			EXPECT_FLOAT_EQ(values.curve, 1.0F);
			EXPECT_EQ(values.skill, "");
			EXPECT_EQ(values.bound, ActionBound::None);
			EXPECT_EQ(values.effects.size(), relief.rows.size());
			EXPECT_EQ(describe(values, load.actions.needIds), relief.rows);
			EXPECT_EQ(primaryNeed(values, load.actions.needIds), relief.primary);
			EXPECT_EQ(values.label, "Toilet");
		}

		// The placing chain's lift and install, held by their handles, with their values.
		struct Placing {
			const char*				 id;
			float					 seconds;
			std::vector<std::string> rows;
		};
		for (const Placing& placing : {Placing{"pickup_packaged", 90.0F, {"take"}}, Placing{"place_packaged", 120.0F, {"install"}}}) {
			SCOPED_TRACE(placing.id);
			const ActionValues& values = load.actions.of(loaded().findAction(placing.id));
			EXPECT_EQ(values.duration, Seconds);
			EXPECT_FLOAT_EQ(values.seconds, placing.seconds);
			EXPECT_FALSE(values.interruptable);
			EXPECT_TRUE(values.freeHands);
			EXPECT_EQ(values.pays, Pays::End);
			EXPECT_FLOAT_EQ(values.curve, 1.0F);
			EXPECT_EQ(values.skill, "");
			EXPECT_EQ(values.bound, ActionBound::None);
			EXPECT_EQ(describe(values, load.actions.needIds), placing.rows);
			EXPECT_EQ(primaryNeed(values, load.actions.needIds), kNone);
		}

		// The build chain's action, held by its handle: open-ended, interruptable, hands free, paying along, its work
		// counted up at the Construction rate.
		const ActionValues& build = load.actions.of(loaded().findAction("build"));
		EXPECT_TRUE(build.entry.valid());
		EXPECT_EQ(build.duration, OpenEnded);
		EXPECT_FLOAT_EQ(build.seconds, 0.0F);
		EXPECT_TRUE(build.interruptable);
		EXPECT_TRUE(build.freeHands);
		EXPECT_EQ(build.pays, Pays::Along);
		EXPECT_FLOAT_EQ(build.curve, 1.0F);
		EXPECT_EQ(build.skill, "Construction");
		EXPECT_EQ(build.bound, ActionBound::Work);
		EXPECT_EQ(build.effects.size(), 1U);
		EXPECT_EQ(describe(build, load.actions.needIds), std::vector<std::string>{"work Construction up"});
		EXPECT_EQ(primaryNeed(build, load.actions.needIds), kNone);

		// The deconstruct chain's action, held by its handle: open-ended, interruptable, hands free, paying along, its
		// work counted down at the Construction rate.
		const ActionValues& deconstruct = load.actions.of(loaded().findAction("deconstruct"));
		EXPECT_TRUE(deconstruct.entry.valid());
		EXPECT_EQ(deconstruct.duration, OpenEnded);
		EXPECT_FLOAT_EQ(deconstruct.seconds, 0.0F);
		EXPECT_TRUE(deconstruct.interruptable);
		EXPECT_TRUE(deconstruct.freeHands);
		EXPECT_EQ(deconstruct.pays, Pays::Along);
		EXPECT_FLOAT_EQ(deconstruct.curve, 1.0F);
		EXPECT_EQ(deconstruct.skill, "Construction");
		EXPECT_EQ(deconstruct.bound, ActionBound::Work);
		EXPECT_EQ(deconstruct.effects.size(), 1U);
		EXPECT_EQ(describe(deconstruct, load.actions.needIds), std::vector<std::string>{"work Construction down"});
		EXPECT_EQ(primaryNeed(deconstruct, load.actions.needIds), kNone);
	}

	TEST_F(ActionEntriesTest, TheNeedAnActionServesIsItsPrimaryRestoreWhereverItIsWritten) {
		change("behaviors/common/drinking_at_water.xml", R"(<restore need="thirst" amount="100"/>)", "");
		change(
			"behaviors/common/drinking_at_water.xml",
			R"(<restore need="bladder" amount="-15"/>)",
			R"(<restore need="bladder" amount="-15"/><restore need="thirst" amount="100"/>)"
		);
		const ActionEntriesLoad load = resolved();
		EXPECT_TRUE(load.errors.empty()) << ::testing::PrintToString(load.errors);
		const ActionValues& drink = load.actions.of(loaded().findAction("common/drink"));
		EXPECT_EQ(primaryNeed(drink, load.actions.needIds), "thirst");
		EXPECT_FLOAT_EQ(std::get<RestoreRow>(drink.effects[drink.primaryRow]).amount, 100.0F);
		EXPECT_EQ(load.actions.needIds[std::get<RestoreRow>(drink.effects[0]).need.index], "bladder");
		EXPECT_FLOAT_EQ(std::get<RestoreRow>(drink.effects[0]).amount, -15.0F);
		EXPECT_EQ(drink.effects.size(), 2U);
	}

	TEST_F(ActionEntriesTest, EachEntryContentTheEngineRefusesIsOneError) {
		const std::string		eating = "behaviors/human/eating.xml";
		const std::string		washing = "behaviors/human/washing.xml";
		const std::string		carrying = "actions/carrying.xml";
		const std::string		making = "actions/making.xml";
		const std::string		eat = "[behaviors] human/eating.xml: <action id=\"eat\"> ";
		const std::string		wash = "[behaviors] human/washing.xml: <action id=\"wash\"> ";
		const std::string		washRow = R"(<restore need="hygiene" amount="100"/>)";
		const std::vector<Case> cases = {
			// Durations.
			{making,
			 R"(workFrom="job")",
			 R"(seconds="5")",
			 "[actions] making.xml: <action id=\"craft\"> takes a duration from the job's work amount (workFrom=\"job\") in the sim's "
			 "Craft action"},
			// Effect rows the engine's rules refuse.
			{washing,
			 washRow,
			 washRow + R"(<consume capability="edible" count="1"/>)",
			 wash + "effect 2 <consume> comes after a <restore>; a row that can take nothing is written before every <restore> and "
					"<spawn>"},
			{"behaviors/human/enjoying_nature.xml",
			 R"(<restore need="recreation" amount="10"/>)",
			 R"(<consume capability="edible" count="1"/><restore need="recreation" amount="10"/>)",
			 "[behaviors] human/enjoying_nature.xml: <action id=\"enjoy_nature\"> effect 1 <consume> can take nothing, so its action "
			 "cannot pay along; give it pays=\"end\""},
			{carrying,
			 "<put/>",
			 R"(<put/><damage amount="2"/>)",
			 "[actions] carrying.xml: <action id=\"deposit\"> effect 2 <damage> lowers a condition, which nothing in the sim has"},
			{making,
			 "<craft/>",
			 "<craft/><craft/>",
			 "[actions] making.xml: <action id=\"craft\"> effect 2 <craft> is a second <craft>; the sim's Craft action performs one"},
			{making,
			 "<craft/>",
			 R"(<craft/><restore need="hygiene" amount="5"/>)",
			 "[actions] making.xml: <action id=\"craft\"> effect 2 <restore> is not an effect the sim's Craft action performs"},
			{making,
			 R"(workFrom="job")",
			 R"(workFrom="job" asleep="true")",
			 "[actions] making.xml: <action id=\"craft\"> asleep must be left out; the sim's Craft action is not sleep"},
			{making,
			 R"(workFrom="job")",
			 R"(workFrom="job" on="storage")",
			 "[actions] making.xml: <action id=\"craft\"> on must be left out; the sim's Craft action is chosen by no target"},
			// Consume.
			{eating,
			 R"(<consume capability="edible")",
			 R"(<consume capability="drinkable")",
			 eat + "effect 1 <consume> capability must be edible, the one capability the engine finds held units of"},
		};
		for (const Case& tried : cases) {
			SCOPED_TRACE(tried.file + ": " + tried.from + " -> " + tried.to);
			SetUp();
			write(
				"behaviors/test/mojo.xml",
				R"(<behavior id="mojo"><need id="mojo" label="Mojo" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/></need></behavior>)"
			);
			change(tried.file, tried.from, tried.to);
			EXPECT_EQ(resolved().errors, std::vector<std::string>{tried.error});
		}

		// A restore may move any need a behavior brings, a mod's included.
		SetUp();
		write(
			"behaviors/test/mojo.xml",
			R"(<behavior id="mojo"><need id="mojo" label="Mojo" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/></need></behavior>)"
		);
		change(eating, R"(<restore need="digestion" from="nutrition" scale="-100"/>)", R"(<restore need="mojo" from="nutrition" scale="5"/>)");
		EXPECT_EQ(resolved().errors, std::vector<std::string>{});
	}

	TEST_F(ActionEntriesTest, ARelieveSpawnsTheDefinitionItsRowNames) {
		// The spawn primitive reads its row's definition and where it goes, so a relief takes any.
		change("behaviors/human/relieving.xml", R"(<spawn def="Misc_BioPile" unlessAt="toilet"/>)", R"(<spawn def="Berry" into="hands"/>)");
		const ActionEntriesLoad load = resolved();
		EXPECT_TRUE(load.errors.empty()) << ::testing::PrintToString(load.errors);
		const ActionValues& defecate = load.actions.of(loaded().findAction("human/defecate"));
		ASSERT_EQ(defecate.effects.size(), 2U);
		EXPECT_EQ(std::get<SpawnRow>(defecate.effects[1]).def, "Berry");
		EXPECT_TRUE(std::get<SpawnRow>(defecate.effects[1]).intoHands);
	}

	TEST_F(ActionEntriesTest, EveryActionEntryIsResolvedAtLoad) {
		// An entry no shipped chain runs is held by its handle, and an engine rule it breaks is a load error.
		write(
			"actions/extra.xml", R"(<actions><action id="bash" seconds="1" interruptable="false"><damage amount="2"/></action></actions>)"
		);
		const ActionEntriesLoad load = resolved();
		EXPECT_EQ(
			load.errors,
			std::vector<std::string>{
				"[actions] extra.xml: <action id=\"bash\"> effect 1 <damage> lowers a condition, which nothing in the sim has"
			}
		);
		write(
			"actions/extra.xml",
			R"(<actions><action id="soak" seconds="2" interruptable="false"><restore need="hygiene" amount="40"/></action></actions>)"
		);
		const ActionEntriesLoad clean = resolved();
		ASSERT_TRUE(clean.errors.empty()) << ::testing::PrintToString(clean.errors);
		EXPECT_EQ(clean.actions.entries.size(), loaded().actions.size());
		const assets::EntryHandle<assets::ActionEntry> soak = loaded().findAction("soak");
		ASSERT_TRUE(soak.valid());
		EXPECT_EQ(describe(clean.actions.of(soak), clean.actions.needIds), std::vector<std::string>{"restore Hygiene 40"});
	}

	TEST_F(ActionEntriesTest, AThoughtSourceNamingAnActionGroupIsAnError) {
		assets::EntrySources sources{.configRoot = root, .rungs = shippedRungs()};
		sources.definitionId = [](std::string_view name) -> std::optional<uint32_t> {
			const auto found = assets::testing::shippedDefinitionNames().find(name);
			return found == assets::testing::shippedDefinitionNames().end() ? std::nullopt : std::optional<uint32_t>(found->second);
		};
		const assets::EntryLoad loaded = assets::loadEntries(sources);
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		testing::TestThoughtTypes rules(R"(<thought id="took" label="Took" importance="trivial">
    <source trigger="actionFinishes" action="human/eat"/><source trigger="actionFinishes" action="take"/><feeling is="content"/>
  </thought>)");
		EXPECT_EQ(
			rules.types.resolveEntries(loaded.library),
			std::vector<std::string>{"thoughts.xml: thought 'took' source 2: 'take' is an action group; a source names one action"}
		);
	}

} // namespace ecs::test
