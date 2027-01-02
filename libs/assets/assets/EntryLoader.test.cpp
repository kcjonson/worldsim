// The behavior library's loaders (behaviors, actions, work, orders, facts) and the creature loader: each entry
// form the spec gives, the id rules, and each load error once with its exact text.

#include "assets/EntryLoader.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"

#include "assets/PriorityConfig.h"
#include "assets/RecipeDef.h"
#include "assets/ShippedEntries.test.h"
#include "assets/WorkRows.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace assets;

namespace {

	const std::vector<std::string> kRungs = {
		"survival",
		"critical_need",
		"low_mood",
		"player_order",
		"urgent_need",
		"own_unfinished_work",
		"committed_work",
		"ordinary_need",
		"opportunistic_work",
		"idle"
	};

	constexpr const char* kFactTuning = R"(<facts>
  <fact id="on_shore" within="1.5"/>
  <fact id="waste_nearby" within="8"/>
  <fact id="food_nearby" within="15"/>
  <fact id="sleep_quality" ground="0.5"/>
  <fact id="on_blueprint" within="0.6"/>
</facts>)";

	/// One case of a table: the text written, and the one error (or warning) it gives.
	struct Case {
		std::string written;
		std::string expected;
	};

	/// Every capability's name, as an `on` error lists them.
	std::string capabilityNames() {
		std::string names;
		for (const char* name : kCapabilityNames) {
			names += (names.empty() ? "" : ", ") + std::string(name);
		}
		return names;
	}

	/// A config root and a creatures root under a fresh temp folder, the shared folders present and the facts tuned.
	class EntryLoaderTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			for (const char* folder : {"behaviors", "actions", "work", "orders", "facts"}) {
				std::filesystem::create_directories(root / "config" / folder);
			}
			std::filesystem::create_directories(root / "creatures");
			write("config/facts/facts.xml", kFactTuning);
		}

		void write(const std::string& relative, const std::string& body) const {
			std::filesystem::create_directories((root / relative).parent_path());
			std::ofstream(root / relative) << body;
		}

		/// A behavior file `behaviors/test/sample.xml` holding `body`.
		void sample(const std::string& body) const {
			write("config/behaviors/test/sample.xml", "<behavior id=\"sample\">" + body + "</behavior>");
		}

		[[nodiscard]] EntryLoad load(const std::vector<std::string>& creatures = {}) const {
			EntrySources sources{
				.configRoot = root / "config",
				.rungs = kRungs,
				.definitionId = [](std::string_view name) -> std::optional<uint32_t> {
					static const std::map<std::string, uint32_t, std::less<>> kDefinitions = {
						{"Berry", 11}, {"Misc_BioPile", 12}, {"Milk", 13}
					};
					const auto found = kDefinitions.find(name);
					return found == kDefinitions.end() ? std::nullopt : std::optional<uint32_t>(found->second);
				},
			};
			for (const std::string& name : creatures) {
				CreatureConfigFiles files = creatureConfigFiles(root / "creatures" / name);
				EXPECT_TRUE(files.errors.empty()) << ::testing::PrintToString(files.errors);
				sources.creatures.push_back(std::move(files));
			}
			return loadEntries(sources);
		}

		/// The load's one error; fails the test when there is not exactly one, and checks the library holds nothing.
		[[nodiscard]] std::string onlyError(const std::vector<std::string>& creatures = {}) const {
			const EntryLoad loaded = load(creatures);
			EXPECT_EQ(loaded.errors.size(), 1U) << ::testing::PrintToString(loaded.errors);
			EXPECT_TRUE(loaded.library.chains.empty() && loaded.library.behaviors.empty()) << "an error leaves the library empty";
			EXPECT_TRUE(loaded.warnings.empty()) << "a failed load keeps no warning";
			return loaded.errors.size() == 1 ? loaded.errors.front() : std::string();
		}

		/// The load's warnings; fails the test when it has an error.
		[[nodiscard]] std::vector<std::string> warnings() const {
			const EntryLoad loaded = load();
			EXPECT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
			return loaded.warnings;
		}

		/// A clean load; fails the test on any error.
		[[nodiscard]] EntryLoad clean(const std::vector<std::string>& creatures = {}) const {
			EntryLoad loaded = load(creatures);
			EXPECT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
			return loaded;
		}

		test_support::TempFolder temporary{"entry-loader"};
		std::filesystem::path	 root = temporary.path();
	};

	class BehaviorLoaderTest : public EntryLoaderTest {};
	class ActionLoaderTest : public EntryLoaderTest {};
	class WorkLoaderTest : public EntryLoaderTest {};
	class OrderLoaderTest : public EntryLoaderTest {};
	class FactLoaderTest : public EntryLoaderTest {};

	/// The spec's shared actions, with the take group.
	constexpr const char* kSharedActions = R"(<actions>
  <action id="harvest" on="harvestable" workFrom="durability" skill="harvesting" hands="free" interruptable="false"><take/></action>
  <action id="pickup" on="loose_item" seconds="0.5" hands="free" interruptable="false"><take/></action>
  <action id="withdraw" on="storage" seconds="0.5" hands="free" interruptable="false"><take/></action>
  <action id="deposit" seconds="1" interruptable="false"><put/></action>
  <action id="build" hands="free" interruptable="false" pays="along"><work rate="construction" direction="up"/></action>
  <action id="deconstruct" hands="free" interruptable="false" pays="along"><work rate="construction" direction="down"/></action>
  <action id="pickup_packaged" on="packaged" seconds="1.5" hands="free" interruptable="false"><take/></action>
  <action id="place_packaged" seconds="2" hands="free" interruptable="false"><install/></action>
  <actionGroup id="take">harvest pickup withdraw</actionGroup>
</actions>)";

	/// A small sample behavior whose one chain an idle row starts.
	constexpr const char* kChangeChains = R"(<chain id="dress"><do action="dress"/></chain><chain id="undress"><do action="undress"/></chain>
  <chain id="stow"><do action="stow"/></chain><chain id="regain"><go to="target"/><do action="stow"/></chain>
  <action id="dress" on="clothes" seconds="1" interruptable="true"><wear/></action>
  <action id="undress" on="armour" seconds="1" interruptable="true"><undress/></action>
  <action id="stow" seconds="1" interruptable="false"><put/></action>)";
	constexpr const char* kChange =
		R"(<changeClothes putOn="dress" takeOff="undress" putAway="stow" takeBack="regain" rung="idle" putAwayWithin="9" stretchHours="4" stretchWithin="50" idleHours="1" replacesWithin="0.25" lookAgainHours="2"/>)";

	constexpr const char* kIdleSample = R"(<idle chain="go_there"/>
  <chain id="go_there"><go query="spot"/></chain>
  <query id="spot"><from place="here"/><weigh fact="distance" by="-1"/></query>)";

	constexpr const char* kThirst =
		R"(<need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/></need>)";

	template <typename Step>
	const Step* stepOf(const ChainEntry& chain, std::size_t index) {
		return index < chain.steps.size() ? std::get_if<Step>(&chain.steps[index].step) : nullptr;
	}

} // namespace

// --- Behaviors -------------------------------------------------------------------------------------------

TEST_F(BehaviorLoaderTest, TheSpecsHumanBehaviorsLoadWithEveryReferenceResolved) {
	write("config/actions/shared.xml", kSharedActions);
	write("config/behaviors/human/eating.xml", R"xml(<behavior id="eating" label="Eating">
  <need id="hunger" label="Hunger" seek="50" urgent="25" critical="10">
    <drains perGameMinute="0.08"/>
    <satisfiedBy chain="eat_a_meal"/>
  </need>
  <idle chain="gather_food" when="carried_food &lt; 1" label="Gathering food"
        noRoom="Gathering food (no room to carry it)" reserved="Food source" regrowing="Food source regrowing"
        noSource="No food source known" card="Gathering food"/>
  <chain id="eat_a_meal">
    <have capability="edible" fetch="fetch_food"/>
    <go query="place_to_eat"/>
    <do action="eat"/>
  </chain>
  <chain id="fetch_food">
    <go query="food_to_eat"/>
    <do action="take" claims="use source_quantity" amount="meal"/>
  </chain>
  <chain id="gather_food"><go query="ripe_food_bush"/><do action="harvest" claims="use"/></chain>
  <query id="food_to_eat">
    <from yields="edible"/><from pile="edible"/><from container="edible"/>
    <prefer fact="held"/>
    <weigh fact="distance" by="-1"/>
  </query>
  <query id="ripe_food_bush"><from yields="edible"/><weigh fact="distance" by="-1"/></query>
  <query id="place_to_eat">
    <from kind="dining_table"/><from kind="chair"/><from place="here"/>
    <weigh fact="distance" by="-0.2"/>
    <weigh fact="comfort" by="5"/>
  </query>
  <action id="eat" hands="free" interruptable="false">
    <consume capability="edible" count="1" seconds="120" upTo="95" need="hunger"/>
    <restore need="hunger" from="nutrition" scale="100"/>
    <restore need="digestion" from="nutrition" scale="-100"/>
  </action>
</behavior>)xml");
	write("config/behaviors/human/relieving.xml", R"xml(<behavior id="relieving" label="Relieving self">
  <need id="bladder" label="Bladder" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.03"/>
    <satisfiedBy chain="relieve_bladder"/>
    <satisfiedBy chain="relieve_both" when="seeking(digestion)"/>
  </need>
  <need id="digestion" label="Digestion" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.02"/>
    <satisfiedBy chain="relieve_both" when="seeking(bladder)"/>
  </need>
  <chain id="relieve_bladder"><go query="place_to_relieve"/><do action="urinate"/></chain>
  <chain id="relieve_both"><go query="place_to_relieve"/><do action="relieve_both"/></chain>
  <query id="place_to_relieve">
    <from capability="toilet"/>
    <from place="around" radius="20" count="16"/>
    <from place="here" fallback="true"/>
    <exclude fact="on_shore"/>
    <prefer fact="is_place"/>
    <weigh fact="distance" by="-1"/>
    <weigh fact="waste_nearby" by="10"/>
    <weigh fact="food_nearby" by="-20"/>
  </query>
  <action id="urinate" seconds="2" hands="any" interruptable="false"><restore need="bladder" amount="100"/></action>
  <action id="relieve_both" seconds="5" hands="any" interruptable="false">
    <restore need="bladder" amount="100"/>
    <restore need="digestion" amount="100"/>
    <spawn def="Misc_BioPile"/>
  </action>
</behavior>)xml");
	write("config/behaviors/human/sleeping.xml", R"(<behavior id="sleeping" label="Sleeping">
  <need id="energy" label="Energy" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.05"/>
    <satisfiedBy chain="sleep"/>
  </need>
  <chain id="sleep"><go query="place_to_sleep"/><do action="sleep"/></chain>
  <query id="place_to_sleep">
    <from capability="sleepable"/><from place="here"/>
    <prefer fact="sleep_quality" below="1"/>
    <weigh fact="distance" by="-1"/>
  </query>
  <action id="sleep" seconds="8" hands="any" interruptable="true" asleep="true" motion="sleep">
    <restore need="energy" amount="60" scaleBy="sleep_quality"/>
  </action>
</behavior>)");
	write("config/behaviors/human/temperature.xml", R"(<behavior id="temperature" label="Temperature">
  <need id="temperature" label="Temperature" seek="40" urgent="25" critical="15"><setBy provider="thermal_comfort"/></need>
</behavior>)");
	write("config/behaviors/human/enjoying_nature.xml", R"(<behavior id="enjoying_nature" label="Enjoying nature">
  <need id="recreation" label="Recreation" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.01"/>
    <satisfiedBy chain="enjoy_nature"/>
  </need>
  <chain id="enjoy_nature"><go query="pleasant_spot"/><do action="enjoy_nature"/></chain>
  <query id="pleasant_spot" pick="weighted">
    <from place="around" radius="30" count="8"/>
    <exclude fact="distance" above="30"/>
    <weigh fact="distance" by="-0.1"/>
  </query>
  <action id="enjoy_nature" hands="any" interruptable="true" pays="along">
    <restore need="recreation" amount="2" seconds="60" upTo="90"/>
  </action>
</behavior>)");
	write("config/behaviors/common/wandering.xml", R"(<behavior id="wandering" label="Wandering">
  <idle chain="wander"/>
  <chain id="wander"><go query="wander_point"/></chain>
  <query id="wander_point" pick="weighted">
    <from place="around" minRadius="2.4" radius="8" count="1"/>
    <exclude fact="distance" above="8"/>
  </query>
</behavior>)");
	write("config/behaviors/human/soil_bed.xml", R"xml(<behavior id="soil_bed" label="Soiling the {target}">
  <lowMood rampStart="25" rampFull="15" base="4" cooldownHours="8" announce="soiling_a_bed" toast="warn" tendency="Soils beds" card="Soiling a bed">
    <target query="bed_to_soil"/>
    <weight when="dislikes(owner(target))" multiply="4"/>
    <weight per="in_a_row(human/soil_bed)" multiply="0.8"/>
    <requires when="count_of(own_bed) &lt; 1"/>
    <effect chain="soil_bed"/>
    <ends after="task"/>
    <ends hours="6"/>
    <ends when="mood &gt; 40"/>
    <relief amount="medium" thought="soiled_a_bed"/>
    <affinity attribute="civility" from="10" to="0" add="0.5"/>
    <affinity trait="volatile"/>
  </lowMood>
  <query id="bed_to_soil" pick="weighted">
    <from kind="bed"/>
    <exclude fact="distance" above="15"/>
    <exclude fact="owned_by_self"/>
    <weigh fact="owner_opinion" by="-5"/>
  </query>
  <chain id="soil_bed">
    <go to="target"/>
    <do action="urinate"/>
    <think thought="soiled_a_bed" to="self"/>
  </chain>
</behavior>)xml");
	// Both ramp attributes left out: full at every mood.
	write("config/behaviors/human/hold_it_together.xml", R"(<behavior id="hold_it_together" label="Holding it together">
  <lowMood base="30" cooldownHours="2" announce="held_it_together" toast="none" tendency="Bottles things up" card="Holding it in"><effect chain="hold"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="hold"><think thought="bottled_up" to="self"/></chain>
  <action id="sigh" label="Sigh" seconds="60" hands="any" interruptable="true"/>
</behavior>)");
	// The step and effect forms the spec's human behaviors leave out.
	write("config/behaviors/human/tinkering.xml", R"(<behavior id="tinkering">
  <idle chain="tinker_about"/>
  <chain id="tinker_about">
    <have capability="edible" fetch="fetch_food"/>
    <go query="berry_spot"><ends on="target_gone"/><ends on="held_gone"/></go>
    <need id="hunger" change="-5"/>
    <do action="tinker"/>
    <drop/>
    <run chain="common/wander"/>
    <leave_colony/>
  </chain>
  <query id="berry_spot"><from item="Berry"/><weigh fact="distance" by="-1"/></query>
  <action id="tinker" hands="free" interruptable="true">
    <craft/>
    <damage amount="2"/>
    <spawn def="Berry" into="hands" unlessAt="toilet"/>
    <consume capability="edible" count="1" seconds="2" upTo="95" need="hunger"/>
  </action>
</behavior>)");

	const EntryLoad loaded = clean();
	EXPECT_TRUE(loaded.warnings.empty()) << ::testing::PrintToString(loaded.warnings);
	const EntryLibrary& library = loaded.library;

	EXPECT_EQ(library.behaviors.size(), 9U);
	ASSERT_TRUE(library.findBehavior("human/eating").valid()) << "a behavior's id is its path under behaviors/";
	ASSERT_TRUE(library.findChain("human/fetch_food").valid());
	const ChainEntry& fetch = library.chains[library.findChain("human/fetch_food").index];
	const GoStep*	  go = stepOf<GoStep>(fetch, 0);
	ASSERT_NE(go, nullptr);
	ASSERT_TRUE(go->query.has_value());
	EXPECT_EQ(go->query->handle, library.findQuery("human/food_to_eat")) << "a short id names an entry of the same folder";
	const DoStep* take = stepOf<DoStep>(fetch, 1);
	ASSERT_NE(take, nullptr);
	EXPECT_EQ(take->action.handle, library.findAction("take")) << "else a top-level entry of the shared folders";
	EXPECT_EQ(take->claims, (1U << static_cast<int>(ClaimKind::Use)) | (1U << static_cast<int>(ClaimKind::SourceQuantity)));
	EXPECT_EQ(take->amount, StepAmount::Meal);

	const BehaviorEntry& eating = library.behaviors[library.findBehavior("human/eating").index];
	ASSERT_EQ(eating.needs.size(), 1U);
	const NeedEntry& hunger = library.needs[eating.needs.front().index];
	EXPECT_EQ(library.needIds[hunger.id.index], "hunger");
	EXPECT_FLOAT_EQ(hunger.move.perGameMinute, 0.08F);
	ASSERT_EQ(hunger.satisfiedBy.size(), 1U);
	ASSERT_TRUE(hunger.satisfiedBy[0].chain.has_value());
	EXPECT_EQ(hunger.satisfiedBy[0].chain->handle, library.findChain("human/eat_a_meal"));
	const BehaviorEntry& relieving = library.behaviors[library.findBehavior("human/relieving").index];
	const NeedEntry&	 bladder = library.needs[relieving.needs.front().index];
	ASSERT_EQ(bladder.satisfiedBy.size(), 2U);
	EXPECT_EQ(bladder.satisfiedBy[1].when, "seeking(digestion)") << "a satisfiedBy row's when, as written";
	const auto meal = mealFill(library, library.findChain("human/eat_a_meal"));
	ASSERT_TRUE(meal.has_value()) << "the meal its fetch takes is sized to the eat's bound";
	EXPECT_EQ(meal->need, hunger.id);
	EXPECT_FLOAT_EQ(meal->upTo, 95.0F);
	ASSERT_EQ(eating.idle.size(), 1U);
	const IdleRow& gather = eating.idle.front();
	EXPECT_EQ(gather.when, "carried_food < 1");
	EXPECT_EQ(gather.label, "Gathering food") << "an idle row's text for each status its option shows";
	EXPECT_EQ(gather.noRoom, "Gathering food (no room to carry it)");
	EXPECT_EQ(gather.reserved, "Food source");
	EXPECT_EQ(gather.regrowing, "Food source regrowing");
	EXPECT_EQ(gather.noSource, "No food source known");
	EXPECT_EQ(gather.card, "Gathering food");
	ASSERT_TRUE(library.findBehavior("human/temperature").valid());
	const BehaviorEntry& temperatureBehavior = library.behaviors[library.findBehavior("human/temperature").index];
	ASSERT_EQ(temperatureBehavior.needs.size(), 1U);
	EXPECT_EQ(library.needs[temperatureBehavior.needs.front().index].move.kind, NeedMove::Kind::SetBy);

	ASSERT_TRUE(library.findAction("human/enjoy_nature").valid());
	const ActionEntry& enjoy = library.actions[library.findAction("human/enjoy_nature").index];
	EXPECT_EQ(enjoy.duration, ActionDuration::OpenEnded);
	EXPECT_EQ(enjoy.pays, Pays::Along);
	ASSERT_TRUE(library.findAction("human/sleep").valid());
	EXPECT_TRUE(library.actions[library.findAction("human/sleep").index].asleep);
	EXPECT_EQ(library.actions[library.findAction("human/sleep").index].motion, "sleep");
	EXPECT_EQ(enjoy.motion, "") << "left out, it names no clip";
	ASSERT_TRUE(library.findAction("harvest").valid());
	EXPECT_EQ(library.actions[library.findAction("harvest").index].duration, ActionDuration::FromDurability);
	ASSERT_TRUE(library.findQuery("human/place_to_relieve").valid());
	const QueryEntry& relief = library.queries[library.findQuery("human/place_to_relieve").index];
	ASSERT_EQ(relief.from.size(), 3U);
	EXPECT_TRUE(relief.from[2].fallback);
	ASSERT_TRUE(library.findQuery("common/wander_point").valid());
	EXPECT_EQ(library.queries[library.findQuery("common/wander_point").index].pick, QueryPick::Weighted);

	const BehaviorEntry& soil = library.behaviors[library.findBehavior("human/soil_bed").index];
	ASSERT_TRUE(soil.lowMood.has_value());
	EXPECT_EQ(soil.lowMood->effect.handle, library.findChain("human/soil_bed"));
	EXPECT_EQ(soil.lowMood->relief, Relief::Medium);
	EXPECT_EQ(soil.lowMood->reliefThought, "soiled_a_bed");
	EXPECT_FLOAT_EQ(soil.lowMood->cooldownHours, 8.0F);
	EXPECT_TRUE(soil.lowMood->endsAfterTask);
	EXPECT_EQ(soil.lowMood->endsHours, 6.0F);
	EXPECT_EQ(soil.lowMood->endsWhen, std::vector<std::string>{"mood > 40"});
	ASSERT_TRUE(soil.lowMood->ramp.has_value());
	EXPECT_FLOAT_EQ(soil.lowMood->ramp->start, 25.0F);
	EXPECT_FLOAT_EQ(soil.lowMood->ramp->full, 15.0F);
	const BehaviorEntry& hold = library.behaviors[library.findBehavior("human/hold_it_together").index];
	ASSERT_TRUE(hold.lowMood.has_value());
	EXPECT_FALSE(hold.lowMood->ramp.has_value()) << "no ramp: full at every mood";
	ASSERT_EQ(soil.lowMood->weights.size(), 2U);
	EXPECT_EQ(soil.lowMood->weights[1].per, "in_a_row(human/soil_bed)");
	ASSERT_EQ(soil.lowMood->affinities.size(), 2U);
	EXPECT_EQ(soil.lowMood->affinities[0].attribute, "civility");
	EXPECT_FLOAT_EQ(soil.lowMood->affinities[0].from, 10.0F);
	EXPECT_FLOAT_EQ(soil.lowMood->affinities[0].to, 0.0F);
	EXPECT_FLOAT_EQ(soil.lowMood->affinities[0].add, 0.5F);
	EXPECT_EQ(soil.lowMood->affinities[1].trait, "volatile");
	EXPECT_FLOAT_EQ(hold.lowMood->cooldownHours, 2.0F);
	EXPECT_EQ(soil.label, "Soiling the {target}") << "a behavior that draws a target names it in its label";
	EXPECT_EQ(soil.lowMood->announce, "soiling_a_bed");
	EXPECT_EQ(soil.lowMood->toast, ToastLevel::Warn);
	EXPECT_EQ(soil.lowMood->tendency, "Soils beds");
	EXPECT_EQ(soil.lowMood->card, "Soiling a bed");
	EXPECT_EQ(hold.lowMood->toast, ToastLevel::None);
	ASSERT_TRUE(library.findAction("human/sigh").valid());
	const ActionEntry& sigh = library.actions[library.findAction("human/sigh").index];
	EXPECT_TRUE(sigh.effects.empty()) << "an action with no effect is time alone";
	EXPECT_EQ(sigh.duration, ActionDuration::Seconds);
	EXPECT_FLOAT_EQ(sigh.seconds, 60.0F);

	ASSERT_TRUE(library.findChain("human/tinker_about").valid());
	const ChainEntry& tinker = library.chains[library.findChain("human/tinker_about").index];
	ASSERT_EQ(tinker.steps.size(), 7U);
	const HaveStep* have = stepOf<HaveStep>(tinker, 0);
	ASSERT_NE(have, nullptr);
	EXPECT_EQ(have->capability, CapabilityType::Edible);
	EXPECT_EQ(have->fetch.handle, library.findChain("human/fetch_food"));
	EXPECT_EQ(tinker.steps[1].ends, (1U << static_cast<int>(EndEvent::TargetGone)) | (1U << static_cast<int>(EndEvent::HeldGone)));
	const NeedStep* needStep = stepOf<NeedStep>(tinker, 2);
	ASSERT_NE(needStep, nullptr);
	EXPECT_EQ(needStep->need, hunger.id);
	EXPECT_FLOAT_EQ(needStep->change, -5.0F);
	EXPECT_NE(stepOf<DropStep>(tinker, 4), nullptr);
	const RunStep* run = stepOf<RunStep>(tinker, 5);
	ASSERT_NE(run, nullptr);
	EXPECT_EQ(run->chain.handle, library.findChain("common/wander")) << "a full id reaches another folder";
	EXPECT_NE(stepOf<LeaveColonyStep>(tinker, 6), nullptr);
	ASSERT_TRUE(library.findQuery("human/berry_spot").valid());
	const QueryEntry& berrySpot = library.queries[library.findQuery("human/berry_spot").index];
	ASSERT_EQ(berrySpot.from.size(), 1U);
	EXPECT_EQ(berrySpot.from.front().item.kind, ItemArgument::Kind::Definition);
	EXPECT_EQ(berrySpot.from.front().item.defNameId, 11U);
	ASSERT_TRUE(library.findAction("human/tinker").valid());
	const ActionEntry& tinkerAction = library.actions[library.findAction("human/tinker").index];
	ASSERT_EQ(tinkerAction.effects.size(), 4U);
	EXPECT_TRUE(std::holds_alternative<CraftEffect>(tinkerAction.effects[0]));
	ASSERT_TRUE(std::holds_alternative<DamageEffect>(tinkerAction.effects[1]));
	EXPECT_FLOAT_EQ(std::get<DamageEffect>(tinkerAction.effects[1]).amount, 2.0F);
	ASSERT_TRUE(std::holds_alternative<SpawnEffect>(tinkerAction.effects[2]));
	EXPECT_TRUE(std::get<SpawnEffect>(tinkerAction.effects[2]).intoHands);
	EXPECT_EQ(std::get<SpawnEffect>(tinkerAction.effects[2]).unlessAt, CapabilityType::Toilet);
	ASSERT_TRUE(std::holds_alternative<ConsumeEffect>(tinkerAction.effects[3]));
	EXPECT_EQ(std::get<ConsumeEffect>(tinkerAction.effects[3]).need, hunger.id);
	EXPECT_EQ(tinkerAction.duration, ActionDuration::OpenEnded);
}

TEST_F(BehaviorLoaderTest, AFileDeclaresTheLastPartOfItsIdAndSitsInANamedFolder) {
	write("config/behaviors/test/sample.xml", std::string("<behavior id=\"other\">") + kIdleSample + "</behavior>");
	EXPECT_EQ(onlyError(), "[behaviors] test/sample.xml: <behavior id=\"other\"> id must be the file's name, \"sample\", got \"other\"");

	std::filesystem::remove(root / "config/behaviors/test/sample.xml");
	write("config/behaviors/loose.xml", std::string("<behavior id=\"loose\">") + kIdleSample + "</behavior>");
	EXPECT_EQ(onlyError(), "[behaviors] loose.xml: a behavior file sits in a folder under behaviors/, the folder its id starts with");

	std::filesystem::remove(root / "config/behaviors/loose.xml");
	write("config/behaviors/test/sample.xml", "<behaviour id=\"sample\"/>");
	EXPECT_EQ(onlyError(), "[behaviors] test/sample.xml: the root element is not <behavior>");

	std::filesystem::remove_all(root / "config/behaviors/test");
	write("config/behaviors/hu-man/eating.xml", std::string("<behavior id=\"eating\">") + kIdleSample + "</behavior>");
	EXPECT_EQ(onlyError(), "[behaviors] hu-man/eating.xml: the folder name \"hu-man\" must be letters, digits, and underscores");

	std::filesystem::remove_all(root / "config/behaviors/hu-man");
	write("config/behaviors/human/eat ing.xml", std::string("<behavior id=\"eat ing\">") + kIdleSample + "</behavior>");
	EXPECT_EQ(onlyError(), "[behaviors] human/eat ing.xml: the file name \"eat ing\" must be letters, digits, and underscores");
}

TEST_F(BehaviorLoaderTest, TheSameFullIdTwiceIsAnErrorNamingBothFiles) {
	write("config/behaviors/test/a.xml", std::string("<behavior id=\"a\">") + kIdleSample + "</behavior>");
	write(
		"config/behaviors/test/b.xml",
		"<behavior id=\"b\"><idle chain=\"go_there\"/><chain id=\"go_there\"><go query=\"spot\"/></chain></behavior>"
	);
	EXPECT_EQ(
		onlyError(),
		"[behaviors] test/b.xml: <chain id=\"go_there\"> chain \"test/go_there\" is defined twice, first in [behaviors] test/a.xml"
	);
}

TEST_F(BehaviorLoaderTest, AFolderEntryHidingATopLevelOneLoadsWithAWarningAndWinsInsideItsFolder) {
	write("config/actions/shared.xml", R"(<actions><action id="drink" seconds="1" interruptable="false"><put/></action></actions>)");
	write("config/actions/more.xml", R"(<actions><action id="deposit" seconds="1" interruptable="false"><put/></action></actions>)");
	write(
		"config/work/w.xml",
		R"(<colonyWork><row id="k" label="K"/>
  <work id="w" goal="haul" category="k" rung="opportunistic_work"><source query="q"/><chain id="c"/></work>
  <chain id="c"><go to="destination"/></chain>
  <query id="q"><from pile="goal"/><weigh fact="distance" by="-1"/></query></colonyWork>)"
	);
	sample(std::string(kThirst).insert(std::string(kThirst).find("</need>"), R"(<satisfiedBy chain="drink_here"/>)") + R"(
  <chain id="drink_here"><do action="drink"/><do action="deposit"/></chain>
  <action id="drink" seconds="1.5" hands="free" interruptable="false"><restore need="thirst" amount="100"/></action>
  <idle chain="c"/>
  <chain id="c"><go query="q"/></chain>
  <query id="q"><from place="here"/><weigh fact="distance" by="-1"/></query>)");

	EXPECT_EQ(
		warnings(),
		(std::vector<std::string>{
			"[behaviors] test/sample.xml: <chain id=\"c\"> chain \"test/c\" hides the top-level chain \"c\" ([work] w.xml) inside test/",
			"[behaviors] test/sample.xml: <query id=\"q\"> query \"test/q\" hides the top-level query \"q\" ([work] w.xml) inside test/",
			"[behaviors] test/sample.xml: <action id=\"drink\"> action \"test/drink\" hides the top-level action \"drink\" ([actions] "
			"shared.xml) "
			"inside test/",
		})
	);
	const EntryLibrary library = load().library;
	ASSERT_TRUE(library.findChain("test/drink_here").valid());
	const ChainEntry& chain = library.chains[library.findChain("test/drink_here").index];
	ASSERT_NE(stepOf<DoStep>(chain, 0), nullptr);
	ASSERT_NE(stepOf<DoStep>(chain, 1), nullptr);
	EXPECT_EQ(stepOf<DoStep>(chain, 0)->action.handle, library.findAction("test/drink"));
	EXPECT_EQ(stepOf<DoStep>(chain, 1)->action.handle, library.findAction("deposit"));
}

TEST_F(BehaviorLoaderTest, AChainNothingStartsLoadsWithAWarning) {
	sample(std::string(kIdleSample) + R"(<chain id="lonely"><go query="spot"/></chain>)");
	EXPECT_EQ(
		warnings(),
		std::vector<std::string>{"[behaviors] test/sample.xml: <chain id=\"lonely\"> chain \"test/lonely\" is started by nothing: no need, "
								 "idle row, work entry, "
								 "order, episode, or change of clothes names it"}
	);
}

TEST_F(BehaviorLoaderTest, EachEntryMistakeIsOneErrorNamingTheEntryElementAndAttribute) {
	const std::string spot = R"(<query id="spot"><from place="here"/><weigh fact="distance" by="-1"/></query>)";
	const std::string lowMood =
		R"(<chain id="c"><go to="target"/></chain><query id="q" pick="weighted"><from kind="bed"/><exclude fact="distance" above="5"/></query>)";
	// What every <lowMood> says of itself; its opening tag; the rest of one drawing a bed as its target; and a time-alone act.
	const std::string spoken = R"( announce="moped" toast="none" tendency="Mopes" card="Moping")";
	const std::string open = R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4")" + spoken + ">";
	const std::string targeted = R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood;
	const std::string mopeHere = R"(<chain id="mope_here"><do action="mope"/></chain><action id="mope" seconds="1" hands="any" interruptable="true"/>)";
	// One burst of a behavior in bursts: a walk to its drawn target, a mope, and its thought to the target.
	const std::string burst =
		R"(<chain id="burst"><go to="target"/><do action="mope"/><think thought="moped" to="target"/></chain>)"
		R"(<action id="mope" seconds="1" hands="any" interruptable="true"/><query id="q" pick="weighted"><from kind="bed"/><exclude fact="distance" above="5"/></query>)";
	const std::vector<Case> cases = {
		{std::string(kIdleSample) + "<task/>", "<behavior id=\"sample\">: unknown element <task>"},
		{R"(<idle chain="go_there"/><chain id="go_there" loop="true"><go query="spot"/></chain>)" + spot,
		 "<chain id=\"go_there\">: unknown attribute 'loop'"},
		{R"(<idle chain="go_there"/><chain id="go_there"><go query="spott"/></chain>)" + spot,
		 "<chain id=\"go_there\"> step 1 <go> query \"spott\" names no query"},
		{R"(<idle chain="go_there"/><chain id="go_there" script="go.lua"><go query="spot"/></chain>)" + spot,
		 "<chain id=\"go_there\"> script must be left out; it is reserved for a Lua hook that runs nothing yet, got \"go.lua\""},
		{R"(<chain id="go "><go to="target"/></chain>)", "<chain> id must be letters, digits, and underscores, got \"go \""},
		// Steps.
		{R"(<chain id="c"><go query="q" to="target"/></chain>)",
		 "<chain id=\"c\"> step 1 <go> names both a query and a target; give exactly one of query and to"},
		{R"(<chain id="c"><go/></chain>)",
		 "<chain id=\"c\"> step 1 <go> names neither a query nor a target; give exactly one of query and to"},
		{R"(<chain id="c"><have item="Berry" capability="edible" fetch="c"/></chain>)",
		 "<chain id=\"c\"> step 1 <have> names more than one thing to have (item, capability); give exactly one of item, capability, tool"},
		{R"(<chain id="c"><have fetch="c"/></chain>)",
		 "<chain id=\"c\"> step 1 <have> names nothing to have; give exactly one of item, capability, tool"},
		{R"(<chain id="c"><have tool="source" fetch="c"/></chain>)",
		 "<chain id=\"c\"> step 1 <have> tool is the one a work option's source takes to cut, which only a chain in work/ has"},
		{R"(<chain id="c"><have item="seed" fetch="c"/></chain>)",
		 "<chain id=\"c\"> step 1 <have> item \"seed\" is that of the crop a work option's field grows, which only a chain in work/ has"},
		{R"(<query id="q"><from pile="tool"/><weigh fact="distance" by="-1"/></query>)",
		 "<query id=\"q\"> row 1 <from> pile \"tool\" is the tool a work option's source takes to cut, which only a pile or container of a "
		 "query in work/ has"},
		{R"(<chain id="c"/>)", "<chain id=\"c\"> has no step"},
		{R"(<chain id="c"><walk/></chain>)", "<chain id=\"c\">: unknown element <walk>"},
		{R"(<chain id="c"><go to="target"><ends on="target_gone"/><ends on="target_gone"/></go></chain>)",
		 "<chain id=\"c\"> step 1 <go> <ends> on \"target_gone\" is given twice"},
		{R"(<chain id="c"><do action="x"><ends on="target_gone" beyond="5"/></do></chain>)",
		 "<chain id=\"c\"> step 1 <do> <ends> beyond is for a do step's on=\"target_left\" alone"},
		{R"(<chain id="c"><go to="target"><ends on="target_left" beyond="5"/></go></chain>)",
		 "<chain id=\"c\"> step 1 <go> <ends> beyond is for a do step's on=\"target_left\" alone"},
		{R"(<chain id="c"><do action="x"><ends on="target_left" beyond="0"/></do></chain>)",
		 "<chain id=\"c\"> step 1 <do> <ends> beyond must be a number above 0, got \"0\""},
		// After a walk that ends where its creature stood, the place is what he acts at; a walk that follows again clears it.
		{R"(<chain id="c"><go to="target" follow="false"/><do action="x"><ends on="target_left"/></do></chain>)",
		 "<chain id=\"c\"> step 2 <do> <ends> on \"target_left\" follows a walk that ends where its creature stood (follow=\"false\"), so the "
		 "creature leaving is no end"},
		{R"(<chain id="c"><do action="x"><ends on="target_asleep"/></do></chain>)",
		 "<chain id=\"c\"> step 1 <do> <ends> on \"target_asleep\" is for a go step alone, which walks to the creature"},
		{R"(<chain id="c"><do action="x"/><drop to="floor"/></chain>)",
		 "<chain id=\"c\"> step 2 <drop> to must be one of ground, got \"floor\""},
		{R"(<chain id="c"><do action="x" amount="handful"/></chain>)",
		 "<chain id=\"c\"> step 1 <do> amount must be one of for_goal, meal, carried, full, pack, got \"handful\""},
		{R"(<chain id="c"><do action="x" amount="full" every="edible"/></chain>)",
		 "<chain id=\"c\"> step 1 <do> every is for a take of amount \"pack\" from what its walk reached, with no on"},
		{R"(<chain id="c"><do action="x" claims="use use"/></chain>)", "<chain id=\"c\"> step 1 <do> claims names \"use\" twice"},
		{R"(<chain id="c"><do action="x" claims="use grab"/></chain>)",
		 "<chain id=\"c\"> step 1 <do> claims \"grab\" is not a claim kind (use, source_quantity, slot, inbound, in_flight)"},
		// Needs.
		{R"(<need id="thirst" label="Thirst" seek="20" urgent="25" critical="10"><drains perGameMinute="0.1"/></need>)",
		 "<need id=\"thirst\"> urgent must be below seek (20), got \"25\""},
		{R"(<need id="thirst" label="Thirst" seek="50" urgent="25" critical="30"><drains perGameMinute="0.1"/></need>)",
		 "<need id=\"thirst\"> critical must be below urgent (25), got \"30\""},
		{R"(<need id="thirst" label="Thirst" seek="abc" urgent="25" critical="10"><drains perGameMinute="0.1"/></need>)",
		 "<need id=\"thirst\"> seek must be a number, got \"abc\""},
		{R"(<need id="thirst!" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/></need>)",
		 "<need> id must be letters, digits, and underscores, got \"thirst!\""},
		{R"(<need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/><setBy provider="thermal_comfort"/></need>)",
		 "<need id=\"thirst\"> has more than one of <drains> and <setBy>; a level moves in exactly one way"},
		{R"(<need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"><rate when="asleep" multiply="101"/></drains></need>)",
		 "<need id=\"thirst\"> <drains> row 1 <rate> multiply must be a number from 0 to 100, got \"101\""},
		{R"(<need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><setBy provider="weather"/></need>)",
		 "<need id=\"thirst\"> <setBy> provider must be one of thermal_comfort, got \"weather\""},
		{R"(<need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/><satisfiedBy when="x"/></need>)",
		 "<need id=\"thirst\"> row 1 <satisfiedBy> names neither a chain nor a work entry; give exactly one"},
		{R"(<need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/><satisfiedBy chain="c" work="w"/></need>)",
		 "<need id=\"thirst\"> row 1 <satisfiedBy> names both a chain and a work entry; give exactly one"},
		{std::string(kThirst) + kThirst, "<behavior id=\"sample\"> <need id=\"thirst\"> is given twice in one behavior"},
		{R"(<action id="drink" seconds="1" interruptable="false"><restore need="thrist" amount="1"/></action>)",
		 "<action id=\"drink\"> effect 1 <restore> need \"thrist\" names no need of any behavior or creature"},
		// Queries.
		{R"(<chain id="c"><go query="q"/></chain><query id="q"><from place="here"/></query>)",
		 "<query id=\"q\"> neither weighs distance by a negative number nor excludes it above a bound, so nothing ends its search"},
		{R"(<chain id="c"><go query="q"/></chain><query id="q"><from item="Berry"/><weigh fact="trip_seconds" by="-1"/></query>)",
		 "<query id=\"q\"> neither weighs distance by a negative number nor excludes it above a bound, so nothing ends its search"},
		{R"(<query id="q" pick="weighted"><from place="here"/><weigh fact="distance" by="-1"/></query>)",
		 "<query id=\"q\"> picks weighted but excludes no distance above a bound, so its draw has no bound"},
		{R"(<query id="q"><weigh fact="distance" by="-1"/></query>)", "<query id=\"q\"> has no <from> row, so it has no candidates"},
		{R"(<query id="q"><from place="here"/><weigh fact="nearness" by="-1"/></query>)",
		 "<query id=\"q\"> row 2 <weigh> fact \"nearness\" names no fact the sim provides"},
		{R"(<query id="q"><from place="here"/><weigh fact="distance" by="-1"/><weigh fact="contains" by="1"/></query>)",
		 "<query id=\"q\"> row 3 <weigh> fact \"contains\" takes one argument, as contains(tag)"},
		{R"(<query id="q"><from capability="drinkable" place="here"/><weigh fact="distance" by="-1"/></query>)",
		 "<query id=\"q\"> row 1 <from> names more than one source (capability, place); give exactly one of capability, kind, item, "
		 "yields, pile, container, place, goal"},
		{R"(<query id="q"><from box="edible"/><weigh fact="distance" by="-1"/></query>)",
		 "<query id=\"q\"> row 1 <from> names no source; give exactly one of capability, kind, item, yields, pile, container, place, goal"},
		{R"(<query id="q"><from container="edible" box="edible"/><weigh fact="distance" by="-1"/></query>)",
		 "<query id=\"q\"> row 1 <from>: unknown attribute 'box'"},
		{R"(<query id="q"><from goal="destination"/><weigh fact="distance" by="-1"/></query>)",
		 "<query id=\"q\"> row 1 <from> goal \"destination\" reads the goal a work option serves, which only a query in work/ has"},
		{R"(<query id="q"><from item="Wod"/><weigh fact="distance" by="-1"/></query>)",
		 "<query id=\"q\"> row 1 <from> item \"Wod\" names no definition"},
		{R"(<query id="q" pick="weighted"><from place="around" radius="8" count="1" minRadius="9"/><exclude fact="distance" above="8"/></query>)",
		 "<query id=\"q\"> row 1 <from> minRadius must be below radius (8), got \"9\""},
		{R"(<query id="q"><from place="slept" weight="2"/></query>)",
		 "<query id=\"q\"> row 1 <from> weight reads only in a weighted draw (pick=\"weighted\")"},
		{R"(<query id="q"><from place="here" within="9"/></query>)", "<query id=\"q\"> row 1 <from>: unknown attribute 'within'"},
		{R"(<idle chain="go_there" about="spot"/><chain id="go_there"><go query="spot"/></chain>)" + spot,
		 "<behavior id=\"sample\"> row 1 <idle> gives one of about and keepHours; give both or neither"},
		{R"(<idle chain="go_there" about="spott" keepHours="4"/><chain id="go_there"><go query="spot"/></chain>)" + spot,
		 "<behavior id=\"sample\"> row 1 <idle> about \"spott\" names no query"},
		{R"(<idle chain="go_there" searchesFor="thrist"/><chain id="go_there"><go query="spot"/></chain>)" + spot,
		 "<behavior id=\"sample\"> row 1 <idle> searchesFor \"thrist\" names no need of any behavior or creature"},
		{R"(<query id="q"><from place="here"/><exclude fact="distance" above="1" below="2"/><weigh fact="distance" by="-1"/></query>)",
		 "<query id=\"q\"> row 2 <exclude> gives both above and below; a row draws one line"},
		// Actions.
		{std::string(kThirst) + R"(<action id="drink" interruptable="false"><put/></action>)",
		 "<action id=\"drink\"> has no duration; give seconds, workFrom with skill, or an open-ended effect"},
		{std::string(kThirst) +
			 R"(<action id="enjoy" seconds="5" interruptable="true" pays="along"><restore need="thirst" amount="2" seconds="60" upTo="90"/></action>)",
		 "<action id=\"enjoy\"> seconds must be left out; an open-ended action (a <work>, <till>, <sow>, or <reap> effect or an upTo bound) runs until its bound, "
		 "got \"5\""},
		{std::string(kThirst) +
			 R"(<action id="sip" seconds="2" interruptable="false"><consume capability="edible" count="1" seconds="2" upTo="95" need="thirst"/></action>)",
		 "<action id=\"sip\"> seconds must be left out; an open-ended action (a <work>, <till>, <sow>, or <reap> effect or an upTo bound) runs until its bound, "
		 "got \"2\""},
		{std::string(kThirst) +
			 R"(<action id="enjoy" interruptable="true" pays="end"><restore need="thirst" amount="2" seconds="60" upTo="90"/></action>)",
		 "<action id=\"enjoy\"> pays must be left out or along; an open-ended action pays as it goes, got \"end\""},
		{std::string(kThirst) +
			 R"(<action id="enjoy" interruptable="true" pays="along" curve="2"><restore need="thirst" amount="2" seconds="60" upTo="90"/></action>)",
		 "<action id=\"enjoy\"> curve must be left out; an open-ended action pays at its rate, with no fraction done to shape, got \"2\""},
		{R"(<action id="drink" seconds="1"><put/></action>)", "<action id=\"drink\"> interruptable is missing"},
		{R"(<action id="drink" seconds="1" interruptable="false" curve="2"><put/></action>)",
		 "<action id=\"drink\"> curve must be left out; it shapes an action that pays along, got \"2\""},
		{R"(<action id="drink" seconds="1" interruptable="false"><put/><heal/></action>)", "<action id=\"drink\">: unknown element <heal>"},
		{R"(<action id="drink" seconds="1" interruptable="false"><heal/></action>)", "<action id=\"drink\">: unknown element <heal>"},
		{std::string(kThirst) +
			 R"(<action id="drink" seconds="1" interruptable="false"><restore need="thirst" amount="1" from="nutrition" scale="1"/></action>)",
		 "<action id=\"drink\"> effect 1 <restore> gives both amount and from; give exactly one"},
		{R"(<action id="forage" seconds="1" interruptable="false"><spawn def="Berry" unlessAt="latrine"/></action>)",
		 "<action id=\"forage\"> effect 1 <spawn> unlessAt must be a capability (" + capabilityNames() + "), got \"latrine\""},
		// An action with no effect is time alone: it lasts its seconds and pays nothing.
		{R"(<action id="dawdle" interruptable="true"/>)", "<action id=\"dawdle\"> has no effect and no seconds; an action with no effect lasts its seconds"},
		{R"(<action id="dawdle" workFrom="durability" skill="harvesting" interruptable="true"/>)",
		 "<action id=\"dawdle\"> has no effect and no seconds; an action with no effect lasts its seconds"},
		{R"(<action id="dawdle" seconds="60" pays="along" interruptable="true"/>)",
		 "<action id=\"dawdle\"> pays must be left out; an action with no effect pays nothing, got \"along\""},
		// Low-mood episodes.
		{open + R"(<effect chain="c"/><relief amount="none"/></lowMood>)" + lowMood, "<behavior id=\"sample\"> <lowMood> has no <ends> row; it takes an <ends> row"},
		{open + R"(<effect chain="c"/><ends after="task"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 2 <ends> after \"task\" is given twice"},
		{R"(<lowMood rampStart="25" rampFull="30" base="4" cooldownHours="4")" + spoken + R"(><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> rampFull must be below rampStart (25), got \"30\""},
		{R"(<lowMood rampStart="25" base="4" cooldownHours="4")" + spoken + R"(><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> gives rampStart without rampFull; give both, or leave both out for a ramp full at every mood"},
		// Each <ends> row is one end: the chain's, a time cap, or a condition.
		{open + R"(<effect chain="c"/><ends/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <ends> gives none of after, hours, and when; give exactly one"},
		{open + R"(<effect chain="c"/><ends after="task" hours="6"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <ends> gives more than one of after, hours, and when; give exactly one"},
		{open + R"(<effect chain="c"/><ends hours="0"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <ends> hours must be a number above 0, got \"0\""},
		{open + R"(<effect chain="c"/><ends hours="6"/><ends hours="3"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 2 <ends> hours is given twice; a run has one time cap"},
		{open + R"(<target query="q"/><target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> has 2 <target> rows; it takes at most one"},
		{open + R"(<weight when="x" per="y" multiply="2"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <weight> gives both when and per; give exactly one"},
		{open + R"(<effect chain="c"/><ends after="task"/><relief amount="huge"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> <relief> amount must be one of none, small, medium, large, got \"huge\""},
		{open + R"(<effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + open +
			 R"(<effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> has more than one <lowMood>; a low-mood behavior holds one"},
		// A low-mood target is a weighted draw, and a chain that uses target needs a <target> to draw it.
		{open +
			 R"(<target query="best"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood><query id="best"><from kind="bed"/><weigh fact="distance" by="-1"/></query>)" +
			 lowMood,
		 "<behavior id=\"sample\"> <lowMood> <target> query \"best\" picks the best; a low-mood behavior's target is a weighted draw "
		 "(pick=\"weighted\")"},
		{open + R"(<effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> <effect> chain \"c\" uses target, and the behavior has no <target> to draw one"},
		{open + R"(<effect chain="outer"/><ends after="task"/><relief amount="none"/></lowMood><chain id="outer"><leave_colony/><run chain="c"/></chain>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> <effect> chain \"outer\" uses target, and the behavior has no <target> to draw one"},
		{open + R"(<effect chain="sneer"/><ends after="task"/><relief amount="none"/></lowMood><chain id="sneer"><think thought="sneered_at" to="target"/></chain>)" +
			 lowMood,
		 "<behavior id=\"sample\"> <lowMood> <effect> chain \"sneer\" uses target, and the behavior has no <target> to draw one"},
		// Relief is given as a thought, so any relief names its thought type and none names none.
		{open + R"(<effect chain="c"/><ends after="task"/><relief amount="small"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> <relief> thought is missing"},
		{open + R"(<effect chain="c"/><ends after="task"/><relief amount="none" thought="vented"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> <relief> thought must be left out for amount \"none\", which gives no relief, got \"vented\""},
		// Every behavior rests him for a time of its own.
		{R"(<lowMood rampStart="25" rampFull="15" base="4")" + spoken +
			 R"(><target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> cooldownHours is missing"},
		{R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="0")" + spoken +
			 R"(><target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> cooldownHours must be a number above 0, got \"0\""},
		// Every behavior is announced in the Log, says how loudly its act is told, and is named once it is a tendency.
		{R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" toast="none" tendency="Mopes" card="Moping">)" + targeted,
		 "<behavior id=\"sample\"> <lowMood> announce is missing"},
		{R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="moped" toast="loud" tendency="Mopes" card="Moping">)" + targeted,
		 "<behavior id=\"sample\"> <lowMood> toast must be one of none, warn, crit, got \"loud\""},
		{R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="moped" toast="none" card="Moping">)" + targeted,
		 "<behavior id=\"sample\"> <lowMood> tendency is missing"},
		{R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="moped" tendency="Mopes" card="Moping">)" + targeted,
		 "<behavior id=\"sample\"> <lowMood> toast is missing"},
		{R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="moped" toast="none" tendency="" card="Moping">)" + targeted,
		 "<behavior id=\"sample\"> <lowMood> tendency must be a name, got \"\""},
		// The card's short text is required and names no target: the card is too narrow for a name.
		{R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="moped" toast="none" tendency="Mopes">)" + targeted,
		 "<behavior id=\"sample\"> <lowMood> card is missing"},
		{R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="moped" toast="none" tendency="Mopes" card="Moping at {target}">)" + targeted,
		 "<behavior id=\"sample\"> <lowMood> card names \"{target}\", which is no placeholder: this text takes none"},
		// A baseline shift reads an attribute's level between two points, or a trait at the tuning's one size.
		{open + R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/><affinity when="mood &lt; 9" trait="volatile"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <affinity>: unknown attribute 'when'"},
		{open + R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/><affinity add="0.5"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <affinity> gives neither attribute nor trait; give exactly one"},
		{open + R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/><affinity attribute="civility" from="10" to="10" add="0.5"/></lowMood>)" +
			 lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <affinity> to must be a level other than from (10), got \"10\""},
		{open + R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/><affinity trait="volatile" add="0.5"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <affinity> add must be left out for a trait, which shifts by the tuning's traitShift, got \"0.5\""},
		{open +
			 R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/><affinity attribute="civility" trait="volatile" from="10" to="0" add="0.5"/></lowMood>)" +
			 lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <affinity> gives both attribute and trait; give exactly one"},
		{open + R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/><affinity trait="volatile" from="10"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <affinity> from must be left out for a trait, which shifts by the tuning's traitShift, got \"10\""},
		{open + R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/><affinity attribute="civility" to="0" add="0.5"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <affinity> from is missing"},
		{open + R"(<target query="q"/><effect chain="c"/><ends after="task"/><relief amount="none"/><affinity attribute="civility" from="10" to="0" add="0"/></lowMood>)" +
			 lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <affinity> add must be a number above 0, got \"0\""},
		// A fetch only readies the act, so a <do> under a `have` starts no hours.
		{open + R"(<effect chain="fetching"/><ends hours="2"/><relief amount="none"/></lowMood>)"
				R"(<chain id="fetching"><have capability="edible" fetch="grab"/><think thought="brooded" to="self"/></chain>)"
				R"(<chain id="grab"><do action="mope"/></chain><action id="mope" seconds="1" hands="any" interruptable="true"/>)",
		 "<behavior id=\"sample\"> <lowMood> <ends> hours count from the act, the first <do> of its <effect> chain \"fetching\" outside a fetch, "
		 "which has none"},
		// An episode's hours count from its act, its chain's first <do>.
		{open + R"(<target query="q"/><effect chain="c"/><ends hours="2"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> <ends> hours count from the act, the first <do> of its <effect> chain \"c\" outside a fetch, which has none"},
		// A behavior in bursts counts from one to a hundred, is bounded by its hours, and its chain gives another a thought
		// outside a fetch, which is what lands.
		{open + R"(<target query="q"/><effect chain="burst"/><bursts count="0"/><ends hours="1"/><relief amount="none"/></lowMood>)" + burst,
		 "<behavior id=\"sample\"> <lowMood> <bursts> count must be a whole number from 1 to 100, got \"0\""},
		{open + R"(<target query="q"/><effect chain="burst"/><bursts count="101"/><ends hours="1"/><relief amount="none"/></lowMood>)" + burst,
		 "<behavior id=\"sample\"> <lowMood> <bursts> count must be a whole number from 1 to 100, got \"101\""},
		{open + R"(<target query="q"/><effect chain="burst_fetched"/><bursts count="3"/><ends hours="1"/><relief amount="none"/></lowMood>)" + burst +
			 R"(<chain id="burst_fetched"><have capability="edible" fetch="grumble"/><go to="target"/><do action="mope"/></chain>)"
			 R"(<chain id="grumble"><think thought="moped" to="target"/></chain>)",
		 "<behavior id=\"sample\"> <lowMood> <bursts> count the thoughts its <effect> chain \"burst_fetched\" gives another, and it has no "
		 "<think> to=\"target\" or to=\"witnesses\" outside a fetch"},
		{open + R"(<target query="q"/><effect chain="burst"/><bursts count="3"/><bursts count="3"/><ends hours="1"/><relief amount="none"/></lowMood>)" + burst,
		 "<behavior id=\"sample\"> <lowMood> has 2 <bursts> rows; it takes at most one"},
		{open + R"(<target query="q"/><effect chain="burst"/><bursts count="3"/><ends after="task"/><relief amount="none"/></lowMood>)" + burst,
		 "<behavior id=\"sample\"> <lowMood> <bursts> is bounded by a time limit; give an <ends hours> row beside it"},
		{open + R"(<target query="q"/><effect chain="burst_alone"/><bursts count="3"/><ends hours="1"/><relief amount="none"/></lowMood>)" + burst +
			 R"(<chain id="burst_alone"><go to="target"/><do action="mope"/><think thought="moped" to="self"/></chain>)",
		 "<behavior id=\"sample\"> <lowMood> <bursts> count the thoughts its <effect> chain \"burst_alone\" gives another, and it has no "
		 "<think> to=\"target\" or to=\"witnesses\" outside a fetch"},
		{R"(<chain id="c"><go to="target" follow="no"/></chain>)", "<chain id=\"c\"> step 1 <go> follow must be true or false, got \"no\""},
		// A change of clothes names four chains and a rung, one to a behavior.
		{std::string(kChangeChains) + R"(<changeClothes putOn="dress" takeOff="undress" takeBack="regain" rung="idle" putAwayWithin="9" stretchHours="4" stretchWithin="50" idleHours="1" replacesWithin="0.25" lookAgainHours="2"/>)",
		 "<behavior id=\"sample\"> <changeClothes> putAway is missing"},
		{std::string(kChangeChains) + R"(<changeClothes putOn="dres" takeOff="undress" putAway="stow" takeBack="regain" rung="idle" putAwayWithin="9" stretchHours="4" stretchWithin="50" idleHours="1" replacesWithin="0.25" lookAgainHours="2"/><need id="n" label="N" seek="3" urgent="2" critical="1"><drains perGameMinute="1"/><satisfiedBy chain="dress"/></need>)",
		 "<behavior id=\"sample\"> <changeClothes> putOn \"dres\" names no chain"},
		{std::string(kChangeChains) + R"(<changeClothes putOn="dress" takeOff="undress" putAway="stow" takeBack="regain" rung="low" putAwayWithin="9" stretchHours="4" stretchWithin="50" idleHours="1" replacesWithin="0.25" lookAgainHours="2"/>)",
		 "<behavior id=\"sample\"> <changeClothes> rung must be a rung of the ladder (survival, critical_need, low_mood, player_order, urgent_need, "
		 "own_unfinished_work, committed_work, ordinary_need, opportunistic_work, idle), got \"low\""},
		{std::string(kChangeChains) + R"(<changeClothes putOn="dress" takeOff="undress" putAway="stow" takeBack="regain" rung="idle" putAwayWithin="0" stretchHours="4" stretchWithin="50" idleHours="1" replacesWithin="0.25" lookAgainHours="2"/>)",
		 "<behavior id=\"sample\"> <changeClothes> putAwayWithin must be a number above 0, got \"0\""},
		{std::string(kChangeChains) + kChange + kChange, "<behavior id=\"sample\"> has more than one <changeClothes>; a behavior holds one"},
		// A weight's multiplier is bounded, so a per row raised to its term's value stays a number a draw is made over.
		{open + R"(<weight when="x" multiply="101"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood>)" + lowMood,
		 "<behavior id=\"sample\"> <lowMood> row 1 <weight> multiply must be a number from 0 to 100, got \"101\""},
	};
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.written);
		sample(entry.written);
		EXPECT_EQ(onlyError(), "[behaviors] test/sample.xml: " + entry.expected);
	}

	// A label names its target only in a low-mood behavior that draws one, and only by a name: a drawn place has none.
	const std::vector<Case> labels = {
		{"<behavior id=\"sample\" label=\"Moping at {target}\">" + open + R"(<effect chain="mope_here"/><ends after="task"/><relief amount="none"/></lowMood>)" +
			 mopeHere + "</behavior>",
		 "<behavior id=\"sample\"> label names \"{target}\", which is no placeholder: this text takes none"},
		{"<behavior id=\"sample\" label=\"Idling {where}\">" + std::string(kIdleSample) + "</behavior>",
		 "<behavior id=\"sample\"> label names \"{where}\", which is no placeholder: this text takes none"},
		{"<behavior id=\"sample\" label=\"Moping at {who}\">" + open + targeted + "</behavior>",
		 "<behavior id=\"sample\"> label names \"{who}\", which is none of {target}"},
		{"<behavior id=\"sample\" label=\"Moping at the {target}\">" + open +
			 R"(<target query="spot"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood><chain id="c"><go to="target"/></chain>)"
			 R"(<query id="spot" pick="weighted"><from place="around" radius="8" count="4"/><exclude fact="distance" above="8"/></query></behavior>)",
		 "<behavior id=\"sample\"> label names {target}, and its <target> query \"spot\" row 1 <from> draws places, which have no name"},
	};
	for (const Case& entry : labels) {
		SCOPED_TRACE(entry.written);
		write("config/behaviors/test/sample.xml", entry.written);
		EXPECT_EQ(onlyError(), "[behaviors] test/sample.xml: " + entry.expected);
	}

	// A <do> in a chain the effect runs is the behavior's own act.
	sample(
		open + R"(<effect chain="running"/><ends hours="2"/><relief amount="none"/></lowMood>)"
			   R"(<chain id="running"><run chain="mope_here"/></chain>)" +
		mopeHere
	);
	const EntryLoad run = load();
	EXPECT_TRUE(run.errors.empty()) << ::testing::PrintToString(run.errors);
}

// A think to target is about what the last go walked to, so a chain run after its runner has walked uses no drawn target:
// a behavior with no <target> may hold it.
TEST_F(BehaviorLoaderTest, AThinkToTargetAfterTheRunnerWalkedNeedsNoDrawnTarget) {
	sample(
		R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="sneered" toast="warn" tendency="Sneers" card="Sneering"><effect chain="outer"/><ends after="task"/><relief amount="none"/></lowMood>)"
		R"(<chain id="outer"><go query="spot"/><run chain="sneer"/></chain><chain id="sneer"><think thought="sneered_at" to="target"/></chain>)"
		R"(<query id="spot" pick="weighted"><from place="around" radius="8" count="4"/><exclude fact="distance" above="8"/></query>)"
	);
	const EntryLoad walked = load();
	EXPECT_TRUE(walked.errors.empty()) << ::testing::PrintToString(walked.errors);

	sample(
		R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="sneered" toast="warn" tendency="Sneers" card="Sneering"><effect chain="outer"/><ends after="task"/><relief amount="none"/></lowMood>)"
		R"(<chain id="outer"><run chain="sneer"/><go query="spot"/></chain><chain id="sneer"><think thought="sneered_at" to="target"/></chain>)"
		R"(<query id="spot" pick="weighted"><from place="around" radius="8" count="4"/><exclude fact="distance" above="8"/></query>)"
	);
	EXPECT_EQ(
		onlyError(),
		"[behaviors] test/sample.xml: <behavior id=\"sample\"> <lowMood> <effect> chain \"outer\" uses target, and the behavior has no "
		"<target> to draw one"
	) << "run before any go, the think is about the drawn target";
}

// Mood's Data example (the first xml block under "## Data" in docs/design/game-systems/colonists/mood.md, read from the
// document itself) loads as written: its cooldown, its duration counted from the act its chain's <do> begins, and what it
// says of itself. The shared action it names is given beside it, time alone, since this library has none.
TEST_F(BehaviorLoaderTest, TheMoodDesignsDataExampleLoads) {
	std::ifstream	  design(test_support::repoRoot() / "docs" / "design" / "game-systems" / "colonists" / "mood.md");
	const std::string text((std::istreambuf_iterator<char>(design)), std::istreambuf_iterator<char>());
	const std::size_t data = text.find("\n## Data");
	ASSERT_NE(data, std::string::npos);
	const std::size_t open = text.find("```xml\n", data);
	ASSERT_NE(open, std::string::npos);
	const std::size_t begin = open + std::string_view("```xml\n").size();
	const std::size_t end = text.find("```", begin);
	ASSERT_NE(end, std::string::npos);
	std::string example = text.substr(begin, end - begin);
	const std::size_t closing = example.rfind("</behavior>");
	ASSERT_NE(closing, std::string::npos);
	example.insert(closing, R"(<action id="urinate" seconds="2" hands="any" interruptable="false"/>)");
	write("config/behaviors/human/soil_bed.xml", example);
	const EntryLoad loaded = load();
	ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
	const BehaviorEntry& soil = loaded.library.behaviors[loaded.library.findBehavior("human/soil_bed").index];
	ASSERT_TRUE(soil.lowMood.has_value());
	EXPECT_GT(soil.lowMood->cooldownHours, 0.0F);
	EXPECT_TRUE(soil.lowMood->endsHours.has_value());
	EXPECT_FALSE(soil.lowMood->announce.empty());
	EXPECT_FALSE(soil.lowMood->tendency.empty());
	EXPECT_EQ(soil.lowMood->bursts, 0U) << "not in bursts";
}

// A behavior in bursts keeps its count, its thought may be given in a chain it runs, a walk may end beside where its
// creature stood rather than follow it, and a walk that says nothing follows, so a do after it may end as he leaves.
TEST_F(BehaviorLoaderTest, ABehaviorInBurstsAndAWalkThatDoesNotFollowLoad) {
	sample(
		R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="moped" toast="none" tendency="Mopes" card="Moping"><target query="q"/><effect chain="burst"/><bursts count="100"/><ends after="task"/><ends hours="0.1667"/><relief amount="none"/></lowMood>)"
		R"(<chain id="burst"><go to="target" follow="false"/><do action="mope"/><go to="target"/><do action="mope"><ends on="target_left"/></do><run chain="tell"/></chain>)"
		R"(<chain id="tell"><think thought="moped" to="target"/></chain>)"
		R"(<action id="mope" seconds="1" hands="any" interruptable="true"/><query id="q" pick="weighted"><from kind="bed"/><exclude fact="distance" above="5"/></query>)"
	);
	const EntryLoad loaded = load();
	ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
	const BehaviorEntry& sampled = loaded.library.behaviors[loaded.library.findBehavior("test/sample").index];
	ASSERT_TRUE(sampled.lowMood.has_value());
	EXPECT_EQ(sampled.lowMood->bursts, 100U);
	const ChainEntry& burst = loaded.library.chains[loaded.library.findChain("test/burst").index];
	EXPECT_FALSE(std::get<GoStep>(burst.steps[0].step).follow);
	EXPECT_TRUE(std::get<GoStep>(burst.steps[2].step).follow);
}

// A query no go step, work source, or low-mood target names can only be counted (count_of), which ranks
// nothing and walks nothing nearest first, so it need not bound distance. A low-mood target ranks: it is a weighted
// draw, which always bounds distance, and so may draw points around the creature as a counted query may not.
TEST_F(BehaviorLoaderTest, OnlyARankedQueryMustBoundDistance) {
	const std::string counted = R"(<query id="liked_near"><from capability="drinkable"/><exclude fact="held"/></query>)";
	sample(counted);
	const EntryLoad loaded = load();
	EXPECT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
	EXPECT_TRUE(loaded.library.findQuery("test/liked_near").valid());

	sample(
		R"(<lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="moped" toast="none" tendency="Mopes" card="Moping"><target query="spot"/><effect chain="c"/><ends after="task"/><relief amount="none"/></lowMood><chain id="c"><go to="target"/></chain>)"
		R"(<query id="spot" pick="weighted"><from place="around" radius="8" count="4"/></query>)"
	);
	const EntryLoad drawn = load();
	EXPECT_TRUE(drawn.errors.empty()) << ::testing::PrintToString(drawn.errors);

	// Counting random points would draw from the sim's generator and count a different set each time.
	sample(R"(<query id="spots_near"><from place="around" radius="8" count="4"/><exclude fact="distance" above="8"/></query>)");
	EXPECT_EQ(
		onlyError(),
		"[behaviors] test/sample.xml: <query id=\"spots_near\"> row 1 <from> place \"around\" draws random points, which a query only "
		"counted (count_of) cannot have"
	);
}

TEST_F(BehaviorLoaderTest, ChainRulesNameTheChainAndTheStep) {
	write("config/actions/shared.xml", kSharedActions);
	const std::string base = std::string(kThirst).insert(std::string(kThirst).find("</need>"), R"(<satisfiedBy chain="a"/>)") +
							 R"(<action id="drink" seconds="1" interruptable="false"><restore need="thirst" amount="1"/></action>)";
	const std::vector<Case> cases = {
		{R"(<chain id="a"><do action="pickup" claims="use source_quantity slot"/><do action="deposit" claims="inbound in_flight"/><do action="pickup" claims="use"/></chain>)",
		 "<chain id=\"a\"> names 5 claims with the chains it runs; a task holds four"},
		{R"(<chain id="a"><do action="deposit" claims="inbound in_flight"/><do action="deposit" claims="inbound in_flight"/></chain>)",
		 "<chain id=\"a\"> names 4 inbound and in_flight claims with the chains it runs; a suspended record holds two"},
		{R"(<chain id="a"><run chain="b"/></chain><chain id="b"><run chain="a"/></chain>)",
		 "<chain id=\"a\"> runs itself: \"test/a\" -> \"test/b\" -> \"test/a\""},
		{R"(<chain id="a"><run chain="b"/></chain><chain id="b"><run chain="b"/></chain>)",
		 "<chain id=\"b\"> runs itself: \"test/b\" -> \"test/b\""},
		{R"(<chain id="a"><do action="drink" amount="meal"/></chain>)",
		 "<chain id=\"a\"> step 1 <do> amount is for a step whose action takes or puts; \"drink\" does neither"},
		{R"(<chain id="a"><do action="pickup" amount="full"/><do action="drink"/></chain>)",
		 "<chain id=\"a\"> step 1 <do> amount \"full\" fills the need an open-ended <consume> after it eats toward, and no step after it "
		 "eats one"},
		{R"(<chain id="a"><run chain="b"/><do action="drink"/></chain><chain id="b"><do action="pickup" amount="meal"/></chain>)",
		 "<chain id=\"a\"> takes a meal, which fills the need an open-ended <consume> of the chain eats toward, and it eats none"},
		{R"(<chain id="a"><go query="food"/><do action="take"/></chain>
  <query id="food"><from yields="edible"/><from pile="edible"/><from container="edible"/><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>)",
		 "<chain id=\"a\"> step 2 <do> action group \"take\" has no member for drinkable, which query \"food\" can return"},
	};
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.written);
		sample(base + entry.written);
		EXPECT_EQ(onlyError(), "[behaviors] test/sample.xml: " + entry.expected);
	}

	sample(
		base +
		R"(<chain id="a"><do action="pickup" claims="use source_quantity slot"/><do action="deposit" claims="inbound in_flight"/></chain>)"
	);
	EXPECT_TRUE(load().errors.empty()) << "use and source_quantity on one step hold one claim, so four in all";
}

// --- Actions ---------------------------------------------------------------------------------------------

TEST_F(ActionLoaderTest, TheSharedActionsLoadAndTheGroupResolvesItsMembers) {
	write("config/actions/shared.xml", kSharedActions);
	const EntryLoad		loaded = clean();
	const EntryLibrary& library = loaded.library;
	EXPECT_EQ(library.actions.size(), 9U);
	ASSERT_TRUE(library.findAction("take").valid());
	const ActionEntry& take = library.actions[library.findAction("take").index];
	ASSERT_TRUE(take.group);
	ASSERT_EQ(take.members.size(), 3U);
	EXPECT_EQ(take.members[2].handle, library.findAction("withdraw"));
	ASSERT_TRUE(library.findAction("deconstruct").valid());
	const ActionEntry& deconstruct = library.actions[library.findAction("deconstruct").index];
	ASSERT_FALSE(deconstruct.effects.empty());
	ASSERT_TRUE(std::holds_alternative<WorkEffect>(deconstruct.effects.front()));
	EXPECT_EQ(std::get<WorkEffect>(deconstruct.effects.front()).direction, WorkDirection::Down);
}

TEST_F(ActionLoaderTest, ACraftTakesTheJobsWorkAmountAtTheFixedRate) {
	write("config/actions/craft.xml", R"(<actions>
  <action id="craft" workFrom="job" hands="free" interruptable="false"><craft/></action>
</actions>)");
	const EntryLoad loaded = clean();
	ASSERT_TRUE(loaded.library.findAction("craft").valid());
	const ActionEntry& craft = loaded.library.actions[loaded.library.findAction("craft").index];
	EXPECT_EQ(craft.duration, ActionDuration::FromJob);
	EXPECT_TRUE(craft.skill.empty());

	write("config/actions/craft.xml", R"(<actions>
  <action id="craft" workFrom="job" skill="Crafting" hands="free" interruptable="false"><craft/></action>
</actions>)");
	EXPECT_EQ(
		onlyError(),
		"[actions] craft.xml: <action id=\"craft\"> skill must be left out; a job's work amount is worked at a fixed rate of 100 work "
		"ticks a game minute, got \"Crafting\""
	);

	write("config/actions/craft.xml", R"(<actions>
  <action id="craft" workFrom="jobs" skill="Crafting" hands="free" interruptable="false"><craft/></action>
</actions>)");
	EXPECT_EQ(onlyError(), "[actions] craft.xml: <action id=\"craft\"> workFrom must be one of durability, job, got \"jobs\"");
}

TEST_F(ActionLoaderTest, AnEffectNamesANeedOnlyOnceABehaviorBringsIt) {
	write("config/actions/drink.xml", R"(<actions>
  <action id="drink" seconds="1.5" hands="free" interruptable="false"><restore need="thirst" amount="100"/></action>
</actions>)");
	EXPECT_EQ(
		onlyError(),
		"[actions] drink.xml: <action id=\"drink\"> effect 1 <restore> need \"thirst\" names no need of any behavior or creature"
	);
	sample(R"(<need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.12"/></need>)");
	const EntryLoad loaded = clean();
	ASSERT_TRUE(loaded.library.findNeed("thirst").has_value());
	ASSERT_TRUE(loaded.library.findAction("drink").valid());
	const ActionEntry& drink = loaded.library.actions[loaded.library.findAction("drink").index];
	ASSERT_EQ(drink.effects.size(), 1U);
	EXPECT_EQ(std::get<RestoreEffect>(drink.effects.front()).need, *loaded.library.findNeed("thirst"));
}

TEST_F(ActionLoaderTest, GroupAndFolderMistakesNameTheFileAndTheEntry) {
	const std::string		pickup = R"(<action id="pickup" on="loose_item" seconds="0.5" interruptable="false"><take/></action>)";
	const std::vector<Case> cases = {
		{pickup + R"(<actionGroup id="take">pickup</actionGroup><actionGroup id="outer">take</actionGroup>)",
		 "<actionGroup id=\"outer\"> member \"take\" is an action group; a group's members are actions"},
		{pickup +
			 R"(<action id="deposit" seconds="1" interruptable="false"><put/></action><actionGroup id="take">pickup deposit</actionGroup>)",
		 "<actionGroup id=\"take\"> member \"deposit\" has no on, so no target can choose it"},
		{pickup +
			 R"(<action id="lift" on="loose_item" seconds="1" interruptable="false"><take/></action><actionGroup id="take">pickup lift</actionGroup>)",
		 "<actionGroup id=\"take\"> members \"pickup\" and \"lift\" both work on loose_item"},
		{R"(<actionGroup id="take"/>)", "<actionGroup id=\"take\"> names no member action"},
		{pickup + R"(<actionGroup id="pickup">pickup</actionGroup>)",
		 "<actionGroup id=\"pickup\"> action \"pickup\" is defined twice, first in [actions] shared.xml"},
		{R"(<action id="lift" seconds="1" interruptable="false" motion=""><take/></action>)",
		 "<action id=\"lift\"> motion must be letters, digits, and underscores, got \"\""},
		{R"(<action id="lay_by" seconds="1" interruptable="true"><undress what="boots"/></action>)",
		 "<action id=\"lay_by\"> effect 1 <undress> what must be one of gear, got \"boots\""},
		{R"(<action id="till" interruptable="true"><till squareMetersPerHour="0" skill="Farming"/></action>)",
		 "<action id=\"till\"> effect 1 <till> squareMetersPerHour must be a number above 0, got \"0\""},
		{R"(<action id="lift" on="tree" seconds="1" interruptable="false"><take/></action>)",
		 "<action id=\"lift\"> on must be a capability (" + capabilityNames() + "), loose_item, packaged, clothes, or armour, got \"tree\""},
	};
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.written);
		write("config/actions/shared.xml", "<actions>" + entry.written + "</actions>");
		EXPECT_EQ(onlyError(), "[actions] shared.xml: " + entry.expected);
	}

	write("config/actions/shared.xml", "<actionList/>");
	EXPECT_EQ(onlyError(), "[actions] shared.xml: the root element is not <actions>");

	write("config/actions/shared.xml", "<actions/>");
	write("config/actions/extra/more.xml", "<actions/>");
	EXPECT_EQ(onlyError(), "[actions] extra: a subfolder, which actions/ may not have; its entries take top-level ids");
	std::filesystem::remove_all(root / "config/actions/extra");
	std::filesystem::create_directories(root / "config/actions/empty");
	EXPECT_EQ(onlyError(), "[actions] empty: a subfolder, which actions/ may not have; its entries take top-level ids")
		<< "an empty subfolder is refused too";
	std::filesystem::remove_all(root / "config/actions/empty");

	std::filesystem::remove_all(root / "config/actions");
	EXPECT_EQ(onlyError(), "[actions] " + (root / "config" / "actions").generic_string() + ": not a folder");
}

// --- Work ------------------------------------------------------------------------------------------------

TEST_F(WorkLoaderTest, AWorkEntryGivesItsOptionsTextAndItsCardOrLeavesThemOut) {
	write("config/work/placing.xml", R"xml(<colonyWork>
  <row id="hauling" label="Hauling"/>
  <work id="place" goal="place_packaged" category="hauling" rung="opportunistic_work" label="Placing {}" carrying="Delivering {}" card="Placing" goesFirst="true">
    <chain id="walk"/>
  </work>
  <work id="plain" goal="place_packaged" category="hauling" rung="opportunistic_work"><chain id="walk"/></work>
  <work id="craft" goal="craft" category="hauling" rung="opportunistic_work" label="Crafting {}"
        awaiting="Crafting {} (awaiting materials)" unexplored="Crafting {} (use area unexplored)"><chain id="walk"/></work>
  <chain id="walk"><go to="destination"/></chain>
</colonyWork>)xml");

	const EntryLibrary& library = clean().library;
	ASSERT_TRUE(library.findWork("place").valid() && library.findWork("plain").valid());
	const WorkEntry& place = library.work[library.findWork("place").index];
	EXPECT_EQ(place.label, "Placing {}");
	EXPECT_EQ(place.carrying, "Delivering {}");
	EXPECT_EQ(place.card, "Placing");
	EXPECT_TRUE(place.goesFirst);
	const WorkEntry& plain = library.work[library.findWork("plain").index];
	EXPECT_TRUE(plain.label.empty() && plain.carrying.empty() && plain.card.empty());
	EXPECT_TRUE(plain.awaiting.empty() && plain.unexplored.empty());
	EXPECT_FALSE(plain.goesFirst);
	const WorkEntry& craft = library.work[library.findWork("craft").index];
	EXPECT_EQ(craft.awaiting, "Crafting {} (awaiting materials)");
	EXPECT_EQ(craft.unexplored, "Crafting {} (use area unexplored)");
}

TEST_F(WorkLoaderTest, AWorkEntrysTextsAreReadByStatusAndByTheKindOfRootAndAKindGivenTwiceIsRefused) {
	write("config/work/cutting.xml", R"xml(<colonyWork>
  <row id="hauling" label="Hauling"/>
  <work id="cut" goal="harvest" category="hauling" rung="opportunistic_work" label="Cutting {source} for {item}"
        noRoom="Cutting for {item} (no room to carry it)" noRoomForCut="Cutting for {item} (too little room left for another cut)"
        noContainerRoomForCut="Cutting for {item} (too little room in the storage container for another cut)"
        regrowing="Cutting {source} for {item} (regrowing)" card="Harvesting" delivering="Delivering {item}" deliveringCard="Hauling">
    <text root="storage" label="Hauling {item} to storage" noRoom="Hauling to storage ({item}: no room to carry it)"/>
    <text root="build" label="Fetching {item} for a build site"/>
    <source query="spot"/>
    <chain id="walk"/>
  </work>
  <chain id="walk"><go to="destination"/></chain>
  <query id="spot"><from pile="goal"/><weigh fact="distance" by="-1"/></query>
</colonyWork>)xml");

	const EntryLibrary& library = clean().library;
	ASSERT_TRUE(library.findWork("cut").valid());
	const WorkEntry& cut = library.work[library.findWork("cut").index];
	EXPECT_EQ(cut.noRoom, "Cutting for {item} (no room to carry it)");
	EXPECT_EQ(cut.noRoomForCut, "Cutting for {item} (too little room left for another cut)");
	EXPECT_EQ(cut.noContainerRoomForCut, "Cutting for {item} (too little room in the storage container for another cut)");
	EXPECT_EQ(cut.regrowing, "Cutting {source} for {item} (regrowing)");
	EXPECT_EQ(cut.delivering, "Delivering {item}");
	EXPECT_EQ(cut.deliveringCard, "Hauling");
	ASSERT_EQ(cut.rootTexts.size(), 2U);
	EXPECT_EQ(cut.rootTexts[0].root, WorkRoot::Storage);
	EXPECT_EQ(cut.rootTexts[0].label, "Hauling {item} to storage");
	EXPECT_EQ(cut.rootTexts[0].noRoom, "Hauling to storage ({item}: no room to carry it)");
	EXPECT_EQ(cut.rootTexts[1].root, WorkRoot::Build);
	EXPECT_TRUE(cut.rootTexts[1].noRoom.empty()) << "a text the row leaves out reads as the entry's";

	const auto written = [&](const char* rows) {
		write(
			"config/work/cutting.xml",
			std::string(R"(<colonyWork><row id="hauling" label="Hauling"/><chain id="walk"><go to="destination"/></chain>)"
						R"(<work id="cut" goal="harvest" category="hauling" rung="opportunistic_work">)") +
				rows + R"(<chain id="walk"/></work></colonyWork>)"
		);
	};
	written(R"(<text root="craft" label="A"/><text root="craft" label="B"/>)");
	EXPECT_EQ(onlyError(), "[work] cutting.xml: <work id=\"cut\"> <text> gives root \"craft\" a second time; give one row a root kind");
	written(R"(<text root="station" label="A"/>)");
	EXPECT_EQ(onlyError(), "[work] cutting.xml: <work id=\"cut\"> <text> root must be one of build, craft, storage, field, got \"station\"");
}

TEST_F(WorkLoaderTest, AWorkOrIdleTextNamesOnlyThePlaceholdersItCanFill) {
	const auto written = [&](const std::string& attributes, const char* source) {
		write(
			"config/work/cutting.xml",
			std::string(R"(<colonyWork><row id="hauling" label="Hauling"/><chain id="walk"><go to="destination"/></chain>)"
						R"(<query id="spot"><from pile="goal"/><weigh fact="distance" by="-1"/></query>)"
						R"(<work id="cut" goal="harvest" category="hauling" rung="opportunistic_work" )") +
				attributes + ">" + source + R"(<chain id="walk"/></work></colonyWork>)"
		);
	};
	written(R"(label="Cutting {source} for {item}" noRoom="Placing {}")", R"(<source query="spot"/>)");
	EXPECT_TRUE(clean().library.findWork("cut").valid());
	written(R"(label="Cutting {source} for {yield}")", R"(<source query="spot"/>)");
	EXPECT_EQ(onlyError(), "[work] cutting.xml: <work id=\"cut\"> label names \"{yield}\", which is none of {}, {source}, {item}");
	written(R"(regrowing="Cutting {source}")", "");
	EXPECT_EQ(onlyError(), "[work] cutting.xml: <work id=\"cut\"> regrowing names \"{source}\", which is none of {}, {item}")
		<< "an entry with no source query has no source to name";
	written(R"(awaiting="Crafting {source}")", "");
	EXPECT_EQ(onlyError(), "[work] cutting.xml: <work id=\"cut\"> awaiting names \"{source}\", which is none of {}, {item}");
	written(R"(card="Cutting {item}")", R"(<source query="spot"/>)");
	EXPECT_EQ(onlyError(), "[work] cutting.xml: <work id=\"cut\"> card names \"{item}\", which is no placeholder: this text takes none");

	std::filesystem::remove(root / "config/work/cutting.xml");
	write(
		"config/behaviors/test/idling.xml",
		R"(<behavior id="idling"><idle chain="go_there" label="Going to {item}"/><chain id="go_there"><go query="spot"/></chain>)"
		R"(<query id="spot"><from place="here"/><weigh fact="distance" by="-1"/></query></behavior>)"
	);
	EXPECT_EQ(
		onlyError(),
		"[behaviors] test/idling.xml: <behavior id=\"idling\"> row 1 <idle> label names \"{item}\", which is no placeholder: this text takes none"
	);
}

TEST_F(WorkLoaderTest, TheSpecsHaulAndACareEntryLoadWithTheirRungsAndSources) {
	write("config/actions/shared.xml", kSharedActions);
	write("config/work/hauling.xml", R"(<colonyWork>
  <row id="hauling" label="Hauling"/>
  <row id="emergency" label="Emergency"/>
  <work id="haul_pile" goal="haul" category="hauling" rung="opportunistic_work" gathers="true">
    <source query="pile_for_goal"/>
    <chain id="haul_from_pile"/>
  </work>
  <work id="pull_from_container" goal="haul" category="hauling" rung="opportunistic_work">
    <source query="container_to_pull_from"/>
    <chain id="haul_from_container"/>
  </work>
  <work id="carry_in" goal="root" source="carried" category="hauling" rung="opportunistic_work" gathers="true">
    <chain id="carry_in"/>
  </work>
  <work id="build" goal="build" category="emergency" rung="committed_work">
    <source query="builder_spot"/>
    <chain id="build_at_spot"/>
  </work>
  <work id="milk" goal="care" need="milking" category="emergency" rung="opportunistic_work">
    <chain id="milk_a_cow"/>
  </work>
  <chain id="haul_from_pile">
    <have item="goal" fetch="pick_up_for_goal"/>
    <go to="destination"/>
    <do action="deposit" claims="inbound in_flight" amount="carried"/>
  </chain>
  <chain id="pick_up_for_goal"><go to="source"/><do action="pickup" claims="source_quantity"/></chain>
  <chain id="haul_from_container">
    <have item="goal" fetch="withdraw_for_goal"/>
    <go to="destination"/>
    <do action="deposit" claims="inbound in_flight" amount="carried"/>
  </chain>
  <chain id="withdraw_for_goal"><go to="source"/><do action="withdraw" claims="source_quantity"/></chain>
  <chain id="carry_in"><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="build_at_spot"><go to="source"/><do action="build" on="destination" claims="slot"/></chain>
  <chain id="milk_a_cow"><go to="destination"/><do action="milk" claims="use"/></chain>
  <query id="pile_for_goal"><from pile="goal"/><weigh fact="distance" by="-1"/></query>
  <query id="container_to_pull_from">
    <from container="goal"/>
    <exclude fact="below_destination" below="1"/>
    <weigh fact="distance" by="-1"/>
  </query>
  <query id="builder_spot"><from goal="spots"/><weigh fact="distance" by="-1"/></query>
  <work id="till" goal="till" category="hauling" rung="committed_work"><source query="open_strip"/><chain id="till"/></work>
  <chain id="till"><go to="source"/><do action="milk" claims="use"/></chain>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="storage_distance" by="-6"/></query>
  <action id="milk" seconds="5" hands="free" interruptable="false">
    <restore who="target" need="milking" amount="100"/>
    <spawn def="Milk" into="hands"/>
  </action>
</colonyWork>)");
	write("config/behaviors/test/being_milked.xml", R"(<behavior id="being_milked">
  <need id="milking" label="Milking" seek="40" urgent="20" critical="5"><drains perGameMinute="0.02"/><satisfiedBy work="milk"/></need>
</behavior>)");

	const EntryLoad loaded = clean();
	EXPECT_TRUE(loaded.warnings.empty()) << ::testing::PrintToString(loaded.warnings);
	const EntryLibrary& library = loaded.library;
	ASSERT_TRUE(library.findWork("haul_pile").valid());
	const WorkEntry& pile = library.work[library.findWork("haul_pile").index];
	ASSERT_LT(pile.rung, kRungs.size());
	EXPECT_EQ(kRungs[pile.rung], "opportunistic_work");
	EXPECT_TRUE(pile.gathers);
	ASSERT_TRUE(pile.source.has_value());
	EXPECT_EQ(pile.source->handle, library.findQuery("pile_for_goal"));
	EXPECT_EQ(pile.chain.handle, library.findChain("haul_from_pile"));
	EXPECT_EQ(pile.category.handle, library.findWorkRow("hauling"));
	ASSERT_TRUE(library.findWork("carry_in").valid());
	const WorkEntry& carry = library.work[library.findWork("carry_in").index];
	EXPECT_EQ(carry.goal, WorkGoal::Root);
	EXPECT_TRUE(carry.sourceCarried);
	EXPECT_EQ(carry.chain.handle, library.findChain("carry_in")) << "a work entry and its chain may share an id";
	ASSERT_TRUE(library.findChain("haul_from_pile").valid());
	const HaveStep* have = stepOf<HaveStep>(library.chains[library.findChain("haul_from_pile").index], 0);
	ASSERT_NE(have, nullptr);
	ASSERT_TRUE(have->item.has_value());
	EXPECT_EQ(have->item->kind, ItemArgument::Kind::Goal);
	ASSERT_TRUE(library.findQuery("builder_spot").valid());
	const QueryEntry& spots = library.queries[library.findQuery("builder_spot").index];
	ASSERT_EQ(spots.from.size(), 1U);
	EXPECT_EQ(spots.from.front().source, CandidateSource::GoalSpots);
	ASSERT_TRUE(library.findWork("till").valid());
	EXPECT_EQ(library.work[library.findWork("till").index].goal, WorkGoal::Till);
	ASSERT_TRUE(library.findQuery("open_strip").valid());
	const QueryEntry& strips = library.queries[library.findQuery("open_strip").index];
	ASSERT_EQ(strips.from.size(), 1U);
	EXPECT_EQ(strips.from.front().source, CandidateSource::GoalStrips);
	ASSERT_TRUE(library.findWork("milk").valid());
	const WorkEntry& milk = library.work[library.findWork("milk").index];
	ASSERT_TRUE(milk.need.has_value());
	EXPECT_EQ(library.needIds[milk.need->index], "milking");
	ASSERT_TRUE(library.findBehavior("test/being_milked").valid());
	const BehaviorEntry& milked = library.behaviors[library.findBehavior("test/being_milked").index];
	ASSERT_EQ(milked.needs.size(), 1U);
	const NeedEntry& milking = library.needs[milked.needs.front().index];
	ASSERT_EQ(milking.satisfiedBy.size(), 1U);
	ASSERT_TRUE(milking.satisfiedBy.front().work.has_value());
	EXPECT_EQ(milking.satisfiedBy.front().work->handle, library.findWork("milk"));
}

TEST_F(WorkLoaderTest, WorkMistakesNameTheEntryAndTheAttribute) {
	const std::vector<Case> cases = {
		{R"(<work id="milk" goal="care" category="farming" rung="opportunistic_work"><chain id="c"/></work>)",
		 "<work id=\"milk\"> need is missing"},
		{R"(<work id="w" goal="haul" need="hunger" category="farming" rung="opportunistic_work"><chain id="c"/></work>)",
		 "<work id=\"w\"> need must be left out; it names the need of a care goal, got \"hunger\""},
		{R"(<work id="w" goal="mine" need="hunger" category="farming" rung="committed_work"><chain id="c"/></work>)",
		 "<work id=\"w\"> goal must be one of haul, harvest, craft, build, deconstruct, place_packaged, marked, care, root, till, seed, sow, reap, "
		 "got \"mine\""},
		{R"(<work id="w" goal="haul" mark="chop" category="farming" rung="committed_work"><chain id="c"/></work>)",
		 "<work id=\"w\"> mark must be left out; it names the kind of mark a marked goal's work works, got \"chop\""},
		{R"(<work id="w" goal="haul" category="farming" rung="survival"><chain id="c"/></work>)",
		 "<work id=\"w\"> rung must be a rung other than survival, which is reserved, got \"survival\""},
		{R"(<work id="w" goal="haul" category="farming" rung="work"><chain id="c"/></work>)",
		 "<work id=\"w\"> rung must be a rung of the ladder (survival, critical_need, low_mood, player_order, urgent_need, "
		 "own_unfinished_work, "
		 "committed_work, ordinary_need, opportunistic_work, idle), got \"work\""},
		{R"(<work id="w" goal="haul" category="farm" rung="committed_work"><chain id="c"/></work>)",
		 "<work id=\"w\"> category \"farm\" names no row"},
		{R"(<work id="w" goal="haul" category="farming" rung="committed_work"><chain id="c"/><chain id="c"/></work>)",
		 "<work id=\"w\"> has 2 <chain> rows; it names exactly one"},
		{R"(<work id="w" goal="root" source="carried" category="farming" rung="committed_work"><source query="q"/><chain id="c"/></work>)",
		 "<work id=\"w\"> gives both source=\"carried\" and a <source> row; give one"},
		{R"(<work id="w" goal="haul" category="farming" rung="opportunistic_work"><source query="q"/><chain id="c"/></work><query id="q"><from pile="goal"/></query>)",
		 "<query id=\"q\"> neither weighs distance by a negative number nor excludes it above a bound, so nothing ends its search"},
		// A strip to till reaped would be worked at no rate at all.
		{R"(<work id="w" goal="till" category="farming" rung="committed_work"><source query="strips"/><chain id="cut"/></work>
<query id="strips"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
<chain id="cut"><go to="source"/><do action="cut" claims="use"/></chain>
<action id="cut" label="Cut" interruptable="true" pays="along"><reap squareMetersPerHour="40" skill="Farming"/></action>)",
		 "<work id=\"w\"> <chain> \"cut\" performs \"cut\", whose <till>, <sow>, or <reap> is not for goal \"till\""},
		// The fetch of work on a strip is asked with its trip, and the same fetch run by another chain is not.
		{R"(<work id="w" goal="sow" category="farming" rung="committed_work"><source query="strips"/><chain id="sow"/></work>
<query id="strips"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
<query id="q"><from container="goal"/><weigh fact="trip_seconds" by="-1"/></query>
<chain id="sow"><have item="seed" fetch="get"/><go to="source"/></chain><chain id="get"><go query="q"/></chain>
<chain id="again"><run chain="get"/></chain>)",
		 "<query id=\"q\"> neither weighs distance by a negative number nor excludes it above a bound, so nothing ends its search"},
	};
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.written);
		write(
			"config/work/w.xml",
			"<colonyWork><row id=\"farming\" label=\"Farming\"/><chain id=\"c\"><go to=\"destination\"/></chain>" +
				entry.written + "</colonyWork>"
		);
		EXPECT_EQ(onlyError(), "[work] w.xml: " + entry.expected);
	}
}

// Two strip works of a mod may run one chain.
TEST_F(WorkLoaderTest, AFetchIsAskedWithItsTripWhereverOnlyStripWorkRunsItsChain) {
	write("config/work/w.xml", R"(<colonyWork><row id="farming" label="Farming"/>
<work id="w" goal="sow" category="farming" rung="committed_work"><source query="strips"/><chain id="sow"/></work>
<work id="other" goal="sow" category="farming" rung="committed_work"><source query="strips"/><chain id="sow"/></work>
<query id="strips"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
<query id="q"><from container="goal"/><weigh fact="trip_seconds" by="-1"/></query>
<chain id="sow"><have item="seed" fetch="get"/><go to="source"/></chain><chain id="get"><go query="q"/></chain></colonyWork>)");
	const EntryLoad loaded = load();
	EXPECT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
}

// The chain a cut runs when its goods may not be carried in cuts too, puts them down at its end, and claims nothing toward
// a goal.
TEST_F(WorkLoaderTest, TheChainWithoutHaulingCutsEndsInADropAndHoldsNoNeed) {
	write("config/actions/shared.xml", kSharedActions);
	const std::string harvests = R"(<go to="source"/><do action="harvest" claims="use"/>)";
	struct Case {
		std::string steps;
		std::string expected;
		std::string worked;
	};
	const std::vector<Case> cases{
		{R"(<go to="source"/><do action="harvest" claims="use"/>)",
		 " does not end in <drop to=\"ground\"/>, so the goods stay with a colonist forbidden to carry them in",
		 harvests},
		{R"(<go to="source"/><do action="harvest" claims="use in_flight"/><drop to="ground"/>)",
		 " names an inbound or in_flight claim; its goods are left where they were cut, on their way to no goal",
		 harvests},
		{R"(<go to="source"/><do action="pickup" claims="source_quantity"/><drop to="ground"/>)",
		 " does not start by harvesting, so the plant is never cut",
		 harvests},
		{R"(<go to="source"/><do action="harvest" claims="use"/><drop to="ground"/>)",
		 " stands in for a cut, and chain \"c\" does not start by harvesting",
		 R"(<go to="source"/><do action="pickup" claims="source_quantity"/>)"},
		{R"(<go to="source"/><do action="harvest" claims="use"/><drop to="ground"/>)", "", harvests},
	};
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.steps);
		write(
			"config/work/w.xml",
			R"(<colonyWork><row id="farming" label="Farming"/><query id="q"><from yields="goal"/><weigh fact="distance" by="-1"/></query>)"
			R"(<chain id="c">)" + entry.worked + R"(</chain><chain id="leave">)" + entry.steps +
				R"(</chain><work id="w" goal="harvest" category="farming" rung="committed_work"><source query="q"/><chain id="c" withoutHauling="leave"/></work></colonyWork>)"
		);
		if (entry.expected.empty()) {
			EXPECT_NO_FATAL_FAILURE(static_cast<void>(clean()));
		} else {
			EXPECT_EQ(onlyError(), "[work] w.xml: <work id=\"w\"> <chain> withoutHauling \"leave\"" + entry.expected);
		}
	}
}

// The same claim on a cut that leaves its goods whoever does it, whether or not it names a chain for who may not haul.
TEST_F(WorkLoaderTest, ACutWhoseOwnChainLeavesItsGoodsHoldsNoNeed) {
	write("config/actions/shared.xml", kSharedActions);
	struct Case {
		std::string claims;
		std::string withoutHauling;
	};
	const std::string other = R"( withoutHauling="leave")";
	for (const auto& [claims, withoutHauling] :
		 std::vector<Case>{{"use", ""}, {"use in_flight", ""}, {"use", other}, {"use in_flight", other}}) {
		SCOPED_TRACE(claims + withoutHauling);
		write(
			"config/work/w.xml",
			R"(<colonyWork><row id="farming" label="Farming"/><query id="q"><from yields="goal"/><weigh fact="distance" by="-1"/></query>)"
			R"(<chain id="c"><go to="source"/><do action="harvest" claims=")" +
				claims +
				R"("/><drop to="ground"/></chain><chain id="leave"><go to="source"/><do action="harvest" claims="use"/><drop to="ground"/></chain>)"
				R"(<work id="w" goal="harvest" category="farming" rung="committed_work"><source query="q"/><chain id="c")" +
				withoutHauling + R"(/></work></colonyWork>)"
		);
		if (claims == "use") {
			EXPECT_NO_FATAL_FAILURE(static_cast<void>(clean()));
		} else {
			EXPECT_EQ(
				onlyError(),
				"[work] w.xml: <work id=\"w\"> <chain> \"c\" names an inbound or in_flight claim; its goods are left where they were cut, "
				"on their way to no goal"
			);
		}
	}
}

// A cut and the same cut with its goods left each begin by having the tool their source takes. Its fetch adds the one claim
// a task still has room for, and getting it is no part of what the work is.
TEST_F(WorkLoaderTest, ACutBeginsByHavingTheToolItsSourceTakes) {
	write("config/actions/shared.xml", kSharedActions);
	struct Parts {
		std::string have = R"(<have tool="source" fetch="get_tool"/>)";
		std::string fetch = R"(<go query="tool_to_get"/><do action="take" claims="source_quantity"/>)";
		std::string rows = R"(<from pile="tool"/><from container="tool"/>)";
		std::string source = "q";
		std::optional<std::string> leavingHave;
		std::string more;
	};
	const auto written = [&](const Parts& parts) {
		write(
			"config/work/w.xml",
			R"(<colonyWork><row id="farming" label="Farming"/><query id="q"><from yields="goal"/><weigh fact="distance" by="-1"/></query>)"
			R"(<query id="tool_to_get">)" + parts.rows + R"(<weigh fact="distance" by="-1"/></query><chain id="get_tool">)" + parts.fetch +
				R"(</chain><chain id="carry">)" + parts.have +
				R"(<go to="source"/><do action="harvest" claims="use"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>)"
				R"(<chain id="leave">)" + parts.leavingHave.value_or(parts.have) + R"(<go to="source"/><do action="harvest" claims="use"/><drop to="ground"/></chain>)"
				R"(<work id="w" goal="harvest" category="farming" rung="committed_work"><source query=")" + parts.source +
				R"("/><chain id="carry" withoutHauling="leave"/></work>)" + parts.more + "</colonyWork>"
		);
	};
	written({});
	const EntryLibrary library = clean().library;
	const EntryHandle<ChainEntry> carry = library.findChain("carry");
	ASSERT_NE(toolStepOf(library, carry), nullptr);
	EXPECT_EQ(toolStepOf(library, carry)->fetch.handle, library.findChain("get_tool"));
	EXPECT_EQ(toolStepOf(library, library.findChain("get_tool")), nullptr);
	EXPECT_TRUE(library.queries[library.findQuery("tool_to_get").index].from.front().asksForTool());

	// The walk or the harvest may be in a chain it runs.
	const auto cutRunning = [](const std::string& steps, const std::string& ran) {
		return R"(<work id="v" goal="harvest" category="farming" rung="committed_work"><source query="q"/><chain id="other"/></work>)"
			   R"(<chain id="other"><have tool="source" fetch="get_tool"/>)" + steps + R"(</chain><chain id="part">)" + ran + "</chain>";
	};
	written({.more = cutRunning(R"(<go to="source"/><run chain="part"/>)", R"(<do action="harvest" claims="use"/>)")});
	clean();
	written({.more = cutRunning(R"(<run chain="part"/><do action="harvest" claims="use"/>)", R"(<go to="source"/>)")});
	clean();

	struct Mistake {
		Parts		parts;
		std::string expected;
	};
	const std::string notAFetch = "<chain id=\"get_tool\"> gets a tool, so it is two steps: a <go> to a query whose every <from> is "
								  "pile=\"tool\" or container=\"tool\", and a <do> with claims=\"source_quantity\" and nothing else";
	const std::string onlyTheFetch = " asks for a tool, which only the fetch of a <have tool=\"source\"> looks for";
	const std::string onlyAFetch = "<chain id=\"get_tool\"> gets a tool, which only the fetch of a <have tool=\"source\"> does; ";
	const std::string cutsItsSource =
		" has the tool its source takes to cut, so the work has a <source> and the chain walks to it and harvests it";
	const std::vector<Mistake> mistakes{
		{{.have = R"(<have tool="destination" fetch="get_tool"/>)"},
		 "<chain id=\"carry\"> step 1 <have> tool must be \"source\", the tool the option's source takes to cut, got \"destination\""},
		{{.rows = R"(<from pile="tool"/><from container="goal"/>)"}, notAFetch},
		{{.fetch = R"(<go query="tool_to_get"/><do action="take" claims="use"/>)"}, notAFetch},
		{{.rows = R"(<from pile="tool"/><from yields="tool"/>)"},
		 "<query id=\"tool_to_get\"> row 2 <from> yields \"tool\" is the tool a work option's source takes to cut, which only a pile "
		 "or container of a query in work/ has"},
		{{.source = "tool_to_get"}, "<work id=\"w\"> <source> query \"tool_to_get\"" + onlyTheFetch},
		{{.leavingHave = ""},
		 "<work id=\"w\"> chains \"carry\" and \"leave\" make the same cut, so both begin with the same <have tool=\"source\"> or neither does"},
		{{.leavingHave = R"(<have tool="source" fetch="get_another"/>)",
		  .more = R"(<chain id="get_another"><go query="tool_to_get"/><do action="take" claims="source_quantity"/></chain>)"},
		 "<work id=\"w\"> chains \"carry\" and \"leave\" make the same cut, so both begin with the same <have tool=\"source\"> or neither does"},
		{{.more = R"(<work id="v" goal="haul" category="farming" rung="committed_work"><chain id="get_tool"/></work>)"},
		 onlyAFetch + "a work entry starts it"},
		{{.more = R"(<work id="v" goal="haul" category="farming" rung="committed_work"><chain id="other"/></work>)"
				  R"(<chain id="other"><run chain="get_tool"/></chain>)"},
		 onlyAFetch + "<chain id=\"other\"> step 1 runs it"},
		{{.more = R"(<work id="v" goal="haul" category="farming" rung="committed_work"><chain id="other"/></work>)"
				  R"(<chain id="other"><have capability="edible" fetch="get_tool"/><go to="destination"/></chain>)"},
		 onlyAFetch + "<chain id=\"other\"> step 1 runs it"},
		{{.fetch = R"(<go query="tool_to_get"/><do action="pickup" claims="source_quantity"/>)"},
		 "<chain id=\"get_tool\"> step 2 <do> action \"pickup\" takes nothing from storage, which query \"tool_to_get\" can return"},
		{{.fetch = R"(<go query="tool_to_get"/><do action="deposit" claims="source_quantity"/>)"},
		 "<chain id=\"get_tool\"> step 2 <do> action \"deposit\" takes nothing from loose_item, which query \"tool_to_get\" can return"},
		{{.more = R"(<work id="v" goal="harvest" category="farming" rung="committed_work"><chain id="carry"/></work>)"},
		 "<work id=\"v\"> chain \"carry\"" + cutsItsSource},
		{{.more = R"(<work id="v" goal="haul" category="farming" rung="committed_work"><source query="q"/><chain id="other"/></work>)"
				  R"(<chain id="other"><have tool="source" fetch="get_tool"/><go to="source"/><do action="pickup" claims="use"/></chain>)"},
		 "<work id=\"v\"> chain \"other\"" + cutsItsSource},
		{{.more = R"(<work id="v" goal="haul" category="farming" rung="committed_work"><source query="q"/><chain id="other"/></work>)"
				  R"(<chain id="other"><have tool="source" fetch="get_tool"/><go to="destination"/><do action="harvest" claims="use"/></chain>)"},
		 "<work id=\"v\"> chain \"other\"" + cutsItsSource},
		{{.more = cutRunning(R"(<go to="source"/><run chain="part"/><do action="harvest" claims="use"/>)", R"(<go to="destination"/>)")},
		 "<work id=\"v\"> chain \"other\"" + cutsItsSource},
		{{.more = R"(<work id="v" goal="haul" category="farming" rung="committed_work"><chain id="other"/></work>)"
				  R"(<chain id="other"><go query="tool_to_get"/></chain>)"},
		 "<chain id=\"other\"> step 1 <go> query \"tool_to_get\"" + onlyTheFetch},
		{{.more = R"(<work id="v" goal="haul" category="farming" rung="committed_work"><chain id="other"/></work>)"
				  R"(<chain id="other"><go to="source"/><have tool="source" fetch="get_tool"/></chain>)"},
		 "<chain id=\"other\"> step 2 <have> tool is chosen with the source, before he sets out, so it is the first step of a chain a work "
		 "entry names"},
		{{.more = R"(<work id="v" goal="haul" category="farming" rung="committed_work"><chain id="other"/></work>)"
				  R"(<chain id="other"><run chain="leave"/></chain>)"},
		 "<chain id=\"other\"> step 1 runs chain \"leave\", which begins with a <have tool=\"source\">; only a work entry runs one"},
	};
	for (const Mistake& mistake : mistakes) {
		SCOPED_TRACE(mistake.expected);
		written(mistake.parts);
		const EntryLoad loaded = load();
		ASSERT_FALSE(loaded.errors.empty());
		EXPECT_EQ(loaded.errors.front(), "[work] w.xml: " + mistake.expected);
	}
}

// A marked goal's work is ranked by score alone, so it may not be a leg of a gathering, which ranks ahead of the score.
TEST_F(WorkLoaderTest, MarkedWorkIsNoLegOfAGathering) {
	write("config/orders/marks.xml", R"(<orders><mark id="chop" label="Chop" icon="axe" colour="mark-chop" on="harvestable"/></orders>)");
	write(
		"config/work/w.xml",
		R"(<colonyWork><row id="farming" label="Farming"/><chain id="c"><go to="destination"/></chain>)"
		R"(<work id="w" goal="marked" mark="chop" gathers="true" category="farming" rung="committed_work"><chain id="c"/></work></colonyWork>)"
	);
	EXPECT_EQ(onlyError(), "[work] w.xml: <work id=\"w\"> gathers must be left out; a marked goal's work is no leg of a gathering, got \"true\"");
}

// The mod's file is read before the shipped one, and its row still shows after the parent's own.
TEST_F(WorkLoaderTest, RowsNestInTheOrderWrittenAndAnotherFilesRowGoesUnderItsParentAfterThem) {
	write("config/work/tree.xml", R"(<colonyWork>
  <row id="hauling" label="Hauling">
    <row id="stock" label="Stock"><row id="stock_food" label="Food" doing="storing food"/></row>
    <row id="supply" label="Supply"><row id="supply_sites" label="Build sites"/></row>
  </row>
  <row id="recreation" label="Recreation"/>
</colonyWork>)");
	write("config/work/a_mod.xml", R"(<colonyWork>
  <row id="supply_kiln" parent="supply" label="Kiln"><row id="supply_kiln_fuel" label="Fuel"/></row>
</colonyWork>)");

	const EntryLibrary library = clean().library;
	std::vector<std::string> shown;
	for (const WorkRow& row : library.workRows) {
		shown.push_back(std::string(2UL * row.depth, ' ') + row.label);
		EXPECT_EQ(row.parent.valid(), row.depth > 0) << row.id;
	}
	EXPECT_EQ(
		shown,
		(std::vector<std::string>{"Hauling", "  Stock", "    Food", "  Supply", "    Build sites", "    Kiln", "      Fuel", "Recreation"})
	);
	const EntryHandle<WorkRow> supply = library.findWorkRow("supply");
	const EntryHandle<WorkRow> kiln = library.findWorkRow("supply_kiln");
	ASSERT_TRUE(supply.valid() && kiln.valid());
	EXPECT_EQ(library.workRows[kiln.index].parent, supply);
	EXPECT_EQ(library.workRows[supply.index].branchEnd, supply.index + 4) << "its own row, two under it, and one under those";
	EXPECT_EQ(library.workRows[library.findWorkRow("stock_food").index].branchEnd, library.findWorkRow("stock_food").index + 1);
	EXPECT_EQ(library.workRows[library.findWorkRow("stock_food").index].doing, "storing food");
	EXPECT_EQ(library.workRows[kiln.index].doing, "at work: Kiln");
}

TEST_F(WorkLoaderTest, ATaskFallsUnderTheNarrowestMatchThatFitsItElseItsEntrysCategory) {
	write("config/orders/marks.xml", R"(<orders><mark id="chop" label="Chop" icon="axe" colour="mark-chop" on="harvestable"/></orders>)");
	write("config/work/w.xml", R"(<colonyWork>
  <row id="hauling" label="Hauling"/>
  <row id="crafting" label="Crafting"/>
  <row id="any_food" label="Any food"><match work="haul" itemCategory="Food"/></row>
  <row id="stock" label="Stock"><match work="haul" root="storage"/></row>
  <row id="stock_food" label="Food"><match work="haul" root="storage" itemCategory="Food"/></row>
  <row id="supply" label="Supply"><match work="haul" root="craft"/></row>
  <row id="berries" label="Berries"><match work="haul craft" item="Berry"/></row>
  <row id="milk" label="Milk"><match work="haul" item="Milk"/></row>
  <row id="chopped" label="Chopped"><match work="haul" cut="chop"/></row>
  <row id="to_piles" label="Bio pile"><match work="haul craft" station="Misc_BioPile"/></row>
  <row id="woodworking" label="Woodworking"><match work="craft" skill="Woodworking"/></row>
  <row id="axes" label="Axes"><match work="craft" recipe="Axe"/></row>
  <work id="haul" goal="haul" category="hauling" rung="opportunistic_work"><chain id="c"/></work>
  <work id="craft" goal="craft" category="crafting" rung="committed_work"><chain id="c"/></work>
  <chain id="c"><go to="destination"/></chain>
</colonyWork>)");
	const EntryLibrary library = clean().library;
	const auto		   rowOf = [&](std::string_view work, WorkTask task) {
		task.work = library.findWork(work);
		return library.workRows[workRowOf(library, task).index].id;
	};
	constexpr uint32_t kBerry = 11;
	constexpr uint32_t kBioPile = 12;
	constexpr uint32_t kMilk = 13;
	const auto		   chop = library.findMark("chop");
	EXPECT_EQ(rowOf("haul", {}), "hauling") << "nothing fits";
	EXPECT_EQ(rowOf("haul", {.item = kMilk}), "milk") << "told from Berries by the item alone";
	EXPECT_EQ(rowOf("haul", {.cut = chop}), "chopped");
	EXPECT_EQ(rowOf("haul", {.root = WorkRoot::Build, .itemCategory = ItemCategory::Food, .cut = chop}), "any_food")
		<< "item category before cut";
	EXPECT_EQ(rowOf("haul", {.root = WorkRoot::Build, .itemCategory = ItemCategory::Tool}), "hauling") << "nothing fits";
	EXPECT_EQ(rowOf("haul", {.root = WorkRoot::Build, .itemCategory = ItemCategory::Food}), "any_food");
	EXPECT_EQ(rowOf("haul", {.root = WorkRoot::Craft, .itemCategory = ItemCategory::Food}), "supply") << "root before item category";
	EXPECT_EQ(rowOf("haul", {.root = WorkRoot::Storage, .itemCategory = ItemCategory::Food}), "stock_food") << "both before root";
	EXPECT_EQ(rowOf("haul", {.root = WorkRoot::Storage, .item = kBerry, .itemCategory = ItemCategory::Food}), "berries")
		<< "the item before root and category together";
	EXPECT_EQ(rowOf("haul", {.root = WorkRoot::Craft, .station = kBioPile, .item = kBerry}), "to_piles") << "station before item";
	RecipeDef axe;
	axe.defName = "Axe";
	axe.skillDefName = "Woodworking";
	RecipeDef chair = axe;
	chair.defName = "Chair";
	EXPECT_EQ(rowOf("craft", {.recipe = &chair}), "woodworking");
	EXPECT_EQ(rowOf("craft", {.recipe = &chair, .item = kBerry}), "berries") << "item before skill";
	EXPECT_EQ(rowOf("craft", {.station = kBioPile, .recipe = &chair}), "to_piles") << "station before skill";
	EXPECT_EQ(rowOf("craft", {.station = kBioPile, .recipe = &axe}), "axes") << "recipe before station";
	EXPECT_EQ(rowOf("craft", {}), "crafting");
}

TEST_F(WorkLoaderTest, RowMistakesNameTheRowAndWhatIsWrong) {
	const std::vector<Case> cases = {
		{R"(<row id="b"/>)", "<row id=\"b\"> label is missing"},
		{R"(<row id="farming" label="Again"/>)", "<row id=\"farming\"> row \"farming\" is defined twice, first in [work] w.xml"},
		{R"(<row id="b" label="B" parent="farm"/>)", "<row id=\"b\"> parent \"farm\" names no row"},
		{R"(<row id="a" label="A"><row id="b" label="B" parent="farming"/></row>)",
		 "<row id=\"b\"> parent must be left out; the row is written inside the one it is under, got \"farming\""},
		{R"(<row id="b" label="B" parent="c"/><row id="a" label="A" parent="b"><row id="c" label="C"/></row>)",
		 "<row id=\"b\"> is under itself: \"b\" -> \"c\" -> \"a\" -> \"b\""},
		{R"(<row id="b" label="B"><match root="craft"/></row>)", "<row id=\"b\"> <match> work is missing"},
		{R"(<row id="b" label="B"><match work="w x"/></row>)", "<row id=\"b\"> <match> work \"x\" names no work entry"},
		{R"(<row id="b" label="B"><match work="w w"/></row>)", "<row id=\"b\"> <match> work names \"w\" twice"},
		{R"(<row id="b" label="B"><match work="  "/></row>)",
		 "<row id=\"b\"> <match> work must be a work entry's id, or several, got \"  \""},
		{R"(<row id="b" label=" "/>)", "<row id=\"b\"> label must be a label, got \" \""},
		{R"(<row id="b" label="B" doing=" "/>)", "<row id=\"b\"> doing must be what somebody at it is doing, got \" \""},
		{R"(<row id="b" label="B"><match work="w" cut="chop"/></row>)", "<row id=\"b\"> <match> cut \"chop\" names no mark"},
		{R"(<row id="b" label="B"><match work="w" itemCategory="Wood"/></row>)",
		 "<row id=\"b\"> <match> itemCategory must be one of RawMaterial, Food, Tool, Furniture, Clothing, Waste, got \"Wood\""},
		{R"(<row id="b" label="B"><match work="w" chain="c"/></row>)",
		 "<row id=\"b\"> <match> work must be left out; a match naming a need or its chain names no work, got \"w\""},
		{R"(<row id="b" label="B"><match need="thirst"/></row>)",
		 "<row id=\"b\"> <match> need \"thirst\" names no need of any behavior or creature"},
		{R"(<row id="a" label="A"><match work="w" root="craft"/></row><row id="b" label="B"><match root="craft" work="w"/></row>)",
		 "<row id=\"b\"> <match> asks the same of \"w\" as [work] w.xml: <row id=\"a\"> <match>, so neither is narrower; give one of "
		 "them more to ask"},
		{R"(<row id="a" label="A"><match chain="c"/></row><row id="b" label="B"><match chain="c"/></row>)",
		 "<row id=\"b\"> <match> asks the same of a need as [work] w.xml: <row id=\"a\"> <match>, so neither is narrower; give one of "
		 "them more to ask"},
	};
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.written);
		write(
			"config/work/w.xml",
			"<colonyWork><row id=\"farming\" label=\"Farming\"/><chain id=\"c\"><go to=\"destination\"/></chain>"
			"<work id=\"w\" goal=\"haul\" category=\"farming\" rung=\"opportunistic_work\"><chain id=\"c\"/></work>" +
				entry.written + "</colonyWork>"
		);
		EXPECT_EQ(onlyError(), "[work] w.xml: " + entry.expected);
	}
}

// --- Orders ----------------------------------------------------------------------------------------------

TEST_F(OrderLoaderTest, TheSpecsOrdersLoadAndReachIntoABehaviorsFolderByFullId) {
	write("config/actions/shared.xml", kSharedActions);
	sample(R"(<need id="bladder" label="Bladder" seek="30" urgent="20" critical="10"><drains perGameMinute="0.03"/></need>
  <action id="urinate" seconds="2" hands="any" interruptable="false"><restore need="bladder" amount="100"/></action>)");
	write("config/orders/orders.xml", R"(<orders>
  <order id="harvest" label="Harvest" on="harvestable" chain="harvest_target"/>
  <order id="relieve_here" label="Relieve self" on="ground" chain="relieve_at_target"/>
  <chain id="harvest_target"><go to="target"/><do action="harvest" claims="use"/></chain>
  <chain id="relieve_at_target"><go to="target"/><do action="test/urinate"/></chain>
</orders>)");
	const EntryLoad		loaded = clean();
	const EntryLibrary& library = loaded.library;
	ASSERT_TRUE(library.findOrder("relieve_here").valid());
	const OrderEntry& relieve = library.orders[library.findOrder("relieve_here").index];
	EXPECT_EQ(relieve.on.kind, OrderTarget::Kind::Ground);
	EXPECT_EQ(relieve.label, "Relieve self");
	ASSERT_TRUE(relieve.chain.handle.valid());
	const DoStep* urinate = stepOf<DoStep>(library.chains[relieve.chain.handle.index], 1);
	ASSERT_NE(urinate, nullptr);
	EXPECT_EQ(urinate->action.handle, library.findAction("test/urinate"));
	ASSERT_TRUE(library.findOrder("harvest").valid());
	EXPECT_EQ(library.orders[library.findOrder("harvest").index].on.capability, CapabilityType::Harvestable);
}

TEST_F(OrderLoaderTest, OrderMistakesNameTheOrder) {
	const std::vector<Case> cases = {
		{R"(<order id="harvest" label="Harvest" on="tree" chain="harvest_target"/>)",
		 "<order id=\"harvest\"> on must be a capability (" + capabilityNames() + ") or ground, got \"tree\""},
		{R"(<order id="harvest" label="Harvest" on="harvestable" chain="harvest_targt"/>)",
		 "<order id=\"harvest\"> chain \"harvest_targt\" names no chain"},
		{R"(<order id="harvest" on="harvestable" chain="harvest_target"/>)", "<order id=\"harvest\"> label is missing"},
		{R"(<order id="harvest" label="Harvest" chain="harvest_target"/>)", "<order id=\"harvest\"> on is missing"},
		{R"(<order id="harvest" label="Harvest" on="harvestable"/>)", "<order id=\"harvest\"> chain is missing"},
		{R"(<order id="harvest" label="Harvest" on="harvestable" chain="harvest_target" colour="red"/>)",
		 "<order id=\"harvest\">: unknown attribute 'colour'"},
		{R"(<order id="harvest" label="Harvest" on="harvestable" chain="harvest_target"/><order id="harvest" label="Again" on="ground" chain="harvest_target"/>)",
		 "<order id=\"harvest\"> order \"harvest\" is defined twice, first in [orders] orders.xml"},
	};
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.written);
		write("config/orders/orders.xml", "<orders><chain id=\"harvest_target\"><go to=\"target\"/></chain>" + entry.written + "</orders>");
		EXPECT_EQ(onlyError(), "[orders] orders.xml: " + entry.expected);
	}
}

// An order acts on the target the player gave, so its chain's first walk may not go to a query's pick instead.
TEST_F(OrderLoaderTest, AnOrderWhoseChainWalksFirstToAQueryIsRefused) {
	sample(R"(<query id="near"><from capability="toilet"/><weigh fact="distance" by="-1"/></query>)");
	write("config/orders/orders.xml", R"(<orders>
  <order id="relieve_near" label="Relieve self" on="ground" chain="walk_to_toilet"/>
  <chain id="walk_to_toilet"><go query="test/near"/></chain>
</orders>)");
	EXPECT_EQ(
		onlyError(), "[orders] orders.xml: <order id=\"relieve_near\"> chain \"walk_to_toilet\" walks first to query \"test/near\"; an "
					 "order's chain walks to the target it is given (go to=\"target\")"
	);
}

// A `have` met when the order starts skips its fetch, so the `go` after it is the first walk: one asking a query is
// refused whether or not the fetch walks first to the target.
TEST_F(OrderLoaderTest, AnOrderWhoseChainWalksToAQueryAfterAMetHaveIsRefused) {
	sample(R"(<query id="near"><from capability="toilet"/><weigh fact="distance" by="-1"/></query>)");
	write("config/orders/orders.xml", R"(<orders>
  <order id="fetch_then_relieve" label="Relieve self" on="ground" chain="fetch_then_walk"/>
  <chain id="fetch_then_walk"><have capability="edible" fetch="walk_to_target"/><go query="test/near"/></chain>
  <chain id="walk_to_target"><go to="target"/></chain>
</orders>)");
	EXPECT_EQ(
		onlyError(), "[orders] orders.xml: <order id=\"fetch_then_relieve\"> chain \"fetch_then_walk\" walks first to query \"test/near\"; "
					 "an order's chain walks to the target it is given (go to=\"target\")"
	);
}

// An order naming a chain that runs itself, many times over and never walking, loads at once to the cycle error alone.
TEST_F(OrderLoaderTest, AnOrderOnAChainThatRunsItselfIsTheCycleErrorAlone) {
	std::string loop = "<chain id=\"loop\">";
	for (int step = 0; step < 40; ++step) {
		loop += "<run chain=\"loop\"/>";
	}
	loop += "</chain>";
	write("config/orders/orders.xml", "<orders><order id=\"spin\" label=\"Spin\" on=\"ground\" chain=\"loop\"/>" + loop + "</orders>");
	const EntryLoad loaded = load();
	ASSERT_FALSE(loaded.errors.empty());
	for (const std::string& error : loaded.errors) {
		EXPECT_EQ(error, "[orders] orders.xml: <chain id=\"loop\"> runs itself: \"loop\" -> \"loop\"");
	}
}

// --- Facts -----------------------------------------------------------------------------------------------

TEST_F(FactLoaderTest, EachTunedFactReadsItsValue) {
	const EntryLoad loaded = clean();
	const auto		tuning = [&loaded](std::string_view fact) {
		 const auto found = std::ranges::find(kFacts, fact, &FactDeclaration::name);
		 return loaded.library.factTuning[static_cast<std::size_t>(found - kFacts.begin())];
	};
	EXPECT_FLOAT_EQ(tuning("on_shore"), 1.5F);
	EXPECT_FLOAT_EQ(tuning("food_nearby"), 15.0F);
	EXPECT_FLOAT_EQ(tuning("sleep_quality"), 0.5F);
	EXPECT_TRUE(std::isnan(tuning("distance"))) << "a fact that reads no tuning has no value";
}

TEST_F(FactLoaderTest, FactMistakesNameTheFact) {
	write(
		"config/facts/facts.xml",
		R"(<facts><fact id="waste_nearby" within="8"/><fact id="food_nearby" within="15"/><fact id="sleep_quality" ground="0.5"/><fact id="on_blueprint" within="0.6"/></facts>)"
	);
	EXPECT_EQ(onlyError(), "[facts] <fact id=\"on_shore\"> within is given by no file in facts/");

	write("config/facts/facts.xml", kFactTuning);
	write("config/facts/more.xml", R"(<facts><fact id="on_shore" within="2"/></facts>)");
	EXPECT_EQ(onlyError(), "[facts] more.xml: <fact id=\"on_shore\"> is also given in [facts] facts.xml");
	std::filesystem::remove(root / "config/facts/more.xml");

	const std::vector<Case> cases = {
		{R"(<fact id="distance" within="3"/>)", "<fact id=\"distance\"> reads no tuning value, so it has no row here"},
		{R"(<fact id="wetness" within="1"/>)", "<fact> id must be a fact the sim provides, got \"wetness\""},
	};
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.written);
		write("config/facts/facts.xml", std::string(kFactTuning).insert(std::string(kFactTuning).find("</facts>"), entry.written));
		EXPECT_EQ(onlyError(), "[facts] facts.xml: " + entry.expected);
	}
	write(
		"config/facts/facts.xml",
		R"(<facts><fact id="on_shore" within="1.5"/><fact id="waste_nearby" within="8"/><fact id="food_nearby" within="15"/><fact id="sleep_quality" ground="2"/><fact id="on_blueprint" within="0.6"/></facts>)"
	);
	EXPECT_EQ(onlyError(), "[facts] facts.xml: <fact id=\"sleep_quality\"> ground must be a number from 0 to 1, got \"2\"");
}

// --- Creatures -------------------------------------------------------------------------------------------

namespace {

	constexpr const char* kGrazing = R"(<behavior id="eating" label="Grazing">
  <need id="hunger" label="Hunger" seek="50" urgent="25" critical="10">
    <drains perGameMinute="0.08"/>
    <satisfiedBy chain="graze"/>
  </need>
  <chain id="graze"><go query="grass_nearby"/><do action="graze"/></chain>
  <query id="grass_nearby"><from capability="harvestable"/><weigh fact="distance" by="-1"/></query>
  <action id="graze" seconds="10" hands="any" interruptable="true" pays="along"><restore need="hunger" amount="30"/></action>
</behavior>)";

	constexpr const char* kDrinking = R"(<behavior id="drinking_at_water" label="Drinking at water">
  <need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.12"/></need>
</behavior>)";

	constexpr const char* kMilking = R"(<behavior id="being_milked">
  <need id="milking" label="Milking" seek="40" urgent="20" critical="5"><drains perGameMinute="0.02"/></need>
</behavior>)";

} // namespace

/// A cow folder with its own behavior file, and the library behaviors it includes.
class CreatureLoaderTest : public EntryLoaderTest {
  protected:
	void SetUp() override {
		EntryLoaderTest::SetUp();
		write("config/behaviors/herbivore/eating.xml", kGrazing);
		write("config/behaviors/common/drinking_at_water.xml", kDrinking);
		write("creatures/Cow/being_milked.xml", kMilking);
	}

	void cow(const std::string& block, const std::string& variants = "", const std::string& defName = "Cow") const {
		write(
			"creatures/Cow/Cow.xml",
			"<AssetDefinitions><AssetDef><defName>" + defName + "</defName><assetType>simple</assetType>" + block + "</AssetDef>" +
				variants + "</AssetDefinitions>"
		);
	}

	void browsing() const {
		write("config/behaviors/common/browsing.xml", std::string(kGrazing).replace(std::string(kGrazing).find("eating"), 6, "browsing"));
	}

	[[nodiscard]] std::string cowError() const { return onlyError({"Cow"}); }
};

TEST_F(CreatureLoaderTest, TheSpecsCowIncludesItsBehaviorsAndOverridesOneValue) {
	cow(R"(<creature mood="false">
  <behavior id="herbivore/eating"/>
  <behavior id="common/drinking_at_water"/>
  <behavior id="Cow/being_milked"/>
  <need id="hunger"><drains perGameMinute="0.05"/></need>
  <herd biome="TemperateGrassland" chance="0.25" fewest="2" most="5"/>
</creature>)");
	const EntryLoad		 loaded = clean({"Cow"});
	const EntryLibrary&	 library = loaded.library;
	const CreatureEntry* creature = library.findCreature("Cow");
	ASSERT_NE(creature, nullptr);
	EXPECT_FALSE(creature->mood);
	ASSERT_EQ(creature->behaviors.size(), 3U);
	EXPECT_EQ(creature->behaviors[2], library.findBehavior("Cow/being_milked")) << "a creature's own behavior takes its name as the folder";
	ASSERT_EQ(creature->needs.size(), 3U);
	const CreatureNeed& hunger = creature->needs[0];
	EXPECT_EQ(library.needIds[hunger.id.index], "hunger");
	EXPECT_FLOAT_EQ(hunger.move.perGameMinute, 0.05F) << "the row changes only the value it gives";
	EXPECT_EQ(hunger.label, "Hunger");
	EXPECT_FLOAT_EQ(hunger.seek, 50.0F);
	ASSERT_FALSE(hunger.satisfiedBy.empty());
	ASSERT_TRUE(hunger.satisfiedBy.front().chain.has_value());
	EXPECT_EQ(hunger.satisfiedBy.front().chain->handle, library.findChain("herbivore/graze"));
	EXPECT_EQ(library.needIds[creature->needs[2].id.index], "milking");
	EXPECT_FALSE(hunger.moodCost.has_value());
	ASSERT_EQ(creature->herds.size(), 1U);
	EXPECT_EQ(creature->herds[0].biome, world::Biome::TemperateGrassland);
	EXPECT_FLOAT_EQ(creature->herds[0].chance, 0.25F);
	EXPECT_EQ(creature->herds[0].fewest, 2U);
	EXPECT_EQ(creature->herds[0].most, 5U);
}

TEST_F(CreatureLoaderTest, OwnBehaviorsJoinTheOrderAfterTheIncludesAndCreatureFilesAddRows) {
	cow(R"(<creature mood="true"><behavior id="herbivore/eating"/><moodCost need="hunger" cost="25"/></creature>)");
	write(
		"creatures/Cow/herd.xml",
		R"(<creature><behavior id="common/drinking_at_water"/><moodCost need="thirst" cost="25"/><moodCost need="milking" cost="5"/></creature>)"
	);
	const EntryLoad		 loaded = clean({"Cow"});
	const CreatureEntry* creature = loaded.library.findCreature("Cow");
	ASSERT_NE(creature, nullptr);
	ASSERT_EQ(creature->behaviors.size(), 3U);
	EXPECT_EQ(creature->behaviors[1], loaded.library.findBehavior("common/drinking_at_water"));
	EXPECT_EQ(creature->behaviors[2], loaded.library.findBehavior("Cow/being_milked"));
	ASSERT_EQ(creature->needs.size(), 3U);
	EXPECT_EQ(creature->needs[2].moodCost, 5.0F);
}

TEST_F(CreatureLoaderTest, ACreaturesOwnNeedIsANeedEveryEffectMayName) {
	cow(
		R"(<creature mood="false"><need id="salt" label="Salt" seek="40" urgent="20" critical="5"><drains perGameMinute="0.01"/></need></creature>)"
	);
	write("config/behaviors/herbivore/licking.xml", R"(<behavior id="licking">
  <action id="lick" seconds="2" hands="any" interruptable="false"><restore need="salt" amount="50"/></action>
</behavior>)");
	const EntryLoad		 loaded = clean({"Cow"});
	const CreatureEntry* creature = loaded.library.findCreature("Cow");
	ASSERT_NE(creature, nullptr);
	ASSERT_EQ(creature->needs.size(), 2U);
	EXPECT_EQ(loaded.library.needIds[creature->needs[1].id.index], "salt");
	EXPECT_FALSE(creature->needs[1].behavior.valid()) << "the creature's own need has no behavior";
}

TEST_F(CreatureLoaderTest, SettlingTwoBehaviorsThatBringOneNeedTakesTheNamedOne) {
	browsing();
	cow(
		R"(<creature mood="false"><behavior id="herbivore/eating"/><behavior id="common/browsing"/><need id="hunger" from="common/browsing"/></creature>)"
	);
	const EntryLoad loaded = clean({"Cow"});
	ASSERT_NE(loaded.library.findCreature("Cow"), nullptr);
	ASSERT_FALSE(loaded.library.findCreature("Cow")->needs.empty());
	EXPECT_EQ(loaded.library.findCreature("Cow")->needs.front().behavior, loaded.library.findBehavior("common/browsing"));
}

TEST_F(CreatureLoaderTest, EachCreatureMistakeIsOneError) {
	const std::string		twoGrazers = R"(<behavior id="herbivore/eating"/><behavior id="common/browsing"/>)";
	const std::vector<Case> cases = {
		{R"(<creature mood="false"><behavior id="herbivore/eatin"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> row 1 <behavior> id \"herbivore/eatin\" names no behavior"},
		{R"(<creature/>)", "[creatures] Cow/Cow.xml: <creature> mood is missing"},
		{R"(<creature mood="false"><herd biome="Meadow" chance="0.2" fewest="1" most="2"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> row 1 <herd> biome must be a biome's name (TemperateDeciduousForest), got \"Meadow\""},
		{R"(<creature mood="false"><herd biome="TemperateGrassland" chance="0.2" fewest="1.5" most="2"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> row 1 <herd> fewest must be a whole number from 1 to 12, got \"1.5\""},
		{R"(<creature mood="false"><herd biome="TemperateGrassland" chance="0.2" fewest="1" most="13"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> row 1 <herd> most must be a number from 1 to 12, got \"13\""},
		{R"(<creature mood="false"><herd biome="TemperateGrassland" chance="0" fewest="1" most="2"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> row 1 <herd> chance must be a number above 0, up to 1, got \"0\""},
		{R"(<creature mood="false"><herd biome="TemperateGrassland" fewest="1" most="2"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> row 1 <herd> chance is missing"},
		{R"(<creature mood="false" walkSpeed="0"/>)",
		 "[creatures] Cow/Cow.xml: <creature> walkSpeed must be a number above 0, up to 20, got \"0\""},
		{R"(<creature mood="false"><herd biome="TemperateGrassland" chance="0.2" fewest="4" most="2"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> row 1 <herd> has most 2 below fewest 4"},
		{R"(<creature mood="false" script="cow.lua"/>)",
		 "[creatures] Cow/Cow.xml: <creature> script must be left out; it is reserved for a Lua hook that runs nothing yet, got \"cow.lua\""},
		{"<creature mood=\"false\">" + twoGrazers + "</creature>",
		 "[creatures] Cow/Cow.xml: <creature> need \"hunger\" comes from more than one included behavior (\"herbivore/eating\", "
		 "\"common/browsing\"); settle it with <need id=\"hunger\" from=\"...\"/>"},
		{R"(<creature mood="false"><behavior id="herbivore/eating"/><need id="hunger" from="common/drinking_at_water"/></creature>)",
		 "[creatures] Cow/Cow.xml: <need id=\"hunger\"> from \"common/drinking_at_water\" names no included behavior that brings the need"},
		{R"(<creature mood="false"><behavior id="herbivore/eating"/><need id="thirst" from="herbivore/eating"/></creature>)",
		 "[creatures] Cow/Cow.xml: <need id=\"thirst\"> from \"herbivore/eating\" settles a need no included behavior brings"},
		{R"(<creature mood="false"><behavior id="herbivore/eating"/><need id="hunger" urgent="60"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> need \"hunger\" urgent must be below seek (50), got \"60\""},
		{R"(<creature mood="false"><behavior id="herbivore/eating"/><need id="hunger" critical="30"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> need \"hunger\" critical must be below urgent (25), got \"30\""},
		{R"(<creature mood="false"><behavior id="herbivore/eating"/><need id="hunger"><satisfiedBy chain="herbivore/graze"/></need></creature>)",
		 "[creatures] Cow/Cow.xml: <need id=\"hunger\"> has <satisfiedBy> rows; what meets an included need comes from its behavior"},
		{R"(<creature mood="false"><need id="calving" label="Calving"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> need \"calving\" is no included behavior's need, so the creature's rows give all of it, and "
		 "they give "
		 "no seek, urgent, critical, <drains> or <setBy>"},
		{R"(<creature mood="true"><behavior id="herbivore/eating"/><behavior id="common/drinking_at_water"/><moodCost need="hunger" cost="25"/><moodCost need="milking" cost="5"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> need \"thirst\" has no <moodCost>; a creature with mood gives every need a cost"},
		{R"(<creature mood="false"><behavior id="herbivore/eating"/><moodCost need="hunger" cost="25"/></creature>)",
		 "[creatures] Cow/Cow.xml: <moodCost need=\"hunger\"> gives a mood cost, and the creature has no mood (mood=\"false\")"},
		{R"(<creature mood="true"><behavior id="herbivore/eating"/><moodCost need="hunger" cost="25"/><moodCost need="milking" cost="5"/><moodCost need="hygiene" cost="5"/></creature>)",
		 "[creatures] Cow/Cow.xml: <moodCost need=\"hygiene\"> names a need the creature does not have"},
		{R"(<creature mood="true"><behavior id="herbivore/eating"/><moodCost need="hunger" cost="25"/><moodCost need="hunger" cost="20"/><moodCost need="milking" cost="5"/></creature>)",
		 "[creatures] Cow/Cow.xml: <moodCost need=\"hunger\"> is also given in [creatures] Cow/Cow.xml"},
		// One fault, one error: what a failed include or an unsettled need would have settled says nothing more.
		{R"(<creature mood="true"><behavior id="herbivore/eatin"/><need id="hunger"><drains perGameMinute="0.05"/></need><moodCost need="hunger" cost="25"/><moodCost need="milking" cost="5"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> row 1 <behavior> id \"herbivore/eatin\" names no behavior"},
		{"<creature mood=\"true\">" + twoGrazers + R"(<moodCost need="hunger" cost="25"/><moodCost need="milking" cost="5"/></creature>)",
		 "[creatures] Cow/Cow.xml: <creature> need \"hunger\" comes from more than one included behavior (\"herbivore/eating\", "
		 "\"common/browsing\"); settle it with <need id=\"hunger\" from=\"...\"/>"},
	};
	browsing();
	for (const Case& entry : cases) {
		SCOPED_TRACE(entry.written);
		cow(entry.written);
		EXPECT_EQ(cowError(), entry.expected);
	}

	// A failed include hides only what it could have brought: a mood cost naming no need of any behavior is
	// still its own fault.
	cow(
		R"(<creature mood="true"><behavior id="herbivore/eatin"/><moodCost need="thrist" cost="25"/><moodCost need="milking" cost="5"/></creature>)"
	);
	EXPECT_EQ(
		load({"Cow"}).errors,
		(std::vector<std::string>{
			"[creatures] Cow/Cow.xml: <creature> row 1 <behavior> id \"herbivore/eatin\" names no behavior",
			"[creatures] Cow/Cow.xml: <moodCost need=\"thrist\"> names a need the creature does not have",
		})
	);
}

TEST_F(CreatureLoaderTest, ACreatureChangesItsClothesOneWay) {
	const std::string changing = std::string(kChangeChains) + kChange + "</behavior>";
	write("config/behaviors/common/dressing.xml", "<behavior id=\"dressing\">" + changing);
	cow(R"(<creature mood="false"><behavior id="common/dressing"/></creature>)");
	const EntryLoad loaded = load({"Cow"});
	ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
	const ChangeClothesRow* row = changeClothesOf(loaded.library, *loaded.library.findCreature("Cow"));
	ASSERT_NE(row, nullptr);
	EXPECT_EQ(row->putOn.handle, loaded.library.findChain("common/dress"));
	EXPECT_EQ(row->takeOff.handle, loaded.library.findChain("common/undress"));
	EXPECT_EQ(row->putAway.handle, loaded.library.findChain("common/stow"));
	EXPECT_EQ(row->takeBack.handle, loaded.library.findChain("common/regain"));
	EXPECT_FLOAT_EQ(row->putAwayWithin, 9.0F);
	EXPECT_FLOAT_EQ(row->replacesWithin, 0.25F);
	EXPECT_FLOAT_EQ(row->lookAgainHours, 2.0F);

	write("config/behaviors/herbivore/dressing.xml", "<behavior id=\"dressing\">" + changing);
	cow(R"(<creature mood="false"><behavior id="common/dressing"/><behavior id="herbivore/dressing"/></creature>)");
	EXPECT_EQ(
		cowError(), "[creatures] Cow/Cow.xml: <creature> includes two behaviors with a <changeClothes>, \"common/dressing\" and \"herbivore/dressing\"; a "
					"creature changes its clothes one way"
	);
}

TEST_F(CreatureLoaderTest, ACreatureThatLaysItsGearByCanPutItOnAgain) {
	const std::string changing = std::string(kChangeChains) + kChange + "</behavior>";
	write("config/behaviors/common/dressing.xml", "<behavior id=\"dressing\">" + changing);
	write("config/behaviors/common/napping.xml", R"(<behavior id="napping"><idle chain="nap"/>
  <chain id="nap"><run chain="settle"/></chain><chain id="settle"><go query="spot"/><do action="lay_by"/></chain>
  <action id="lay_by" seconds="1" interruptable="true"><undress what="gear"/></action>
  <query id="spot"><from place="here"/><weigh fact="distance" by="-1"/></query></behavior>)");
	cow(R"(<creature mood="false"><behavior id="common/napping"/></creature>)");
	EXPECT_EQ(
		cowError(), "[creatures] Cow/Cow.xml: <creature> runs chain \"common/nap\", which takes its pack and armour off "
					"(<undress what=\"gear\">), and no behavior it includes has a <changeClothes> to put them on again"
	);
	cow(R"(<creature mood="false"><behavior id="common/napping"/><behavior id="common/dressing"/></creature>)");
	EXPECT_TRUE(load({"Cow"}).errors.empty());
}

// An open-ended action toward a need the creature lacks ends at once having done nothing, and would be picked again every
// decision. A row that pays once is only skipped, so it loads.
TEST_F(CreatureLoaderTest, ACreatureRunsNoActionTowardANeedItLacks) {
	const auto napping = [this](const std::string& effect) {
		write("config/behaviors/common/napping.xml", R"(<behavior id="napping"><idle chain="nap"/>
  <chain id="nap"><run chain="settle"/></chain><chain id="settle"><go query="spot"/><do action="rest"/></chain>
  <action id="rest" )" + effect + R"(</action>
  <query id="spot"><from place="here"/><weigh fact="distance" by="-1"/></query></behavior>)");
	};
	const std::string napper = R"(<creature mood="false"><behavior id="common/napping"/>)";
	const std::string expected = "[creatures] Cow/Cow.xml: <creature> runs chain \"common/nap\", whose action \"common/rest\" goes on until need "
								 "\"thirst\" reaches a level, and the creature has no need \"thirst\"";
	for (const std::string effect : {
			 R"(interruptable="true"><restore need="thirst" amount="5" seconds="1" upTo="90"/>)",
			 R"(interruptable="true"><consume capability="edible" count="1" seconds="2" upTo="95" need="thirst"/>)",
		 }) {
		SCOPED_TRACE(effect);
		napping(effect);
		cow(napper + "</creature>");
		EXPECT_EQ(cowError(), expected);
		cow(napper + R"(<behavior id="common/drinking_at_water"/></creature>)");
		EXPECT_EQ(load({"Cow"}).errors, std::vector<std::string>{});
	}
	napping(R"(seconds="1" interruptable="true"><restore need="thirst" amount="5"/>)");
	cow(napper + "</creature>");
	EXPECT_EQ(load({"Cow"}).errors, std::vector<std::string>{});
}

TEST_F(CreatureLoaderTest, AMoodCostIsRequiredANumberAndZeroOrMore) {
	const auto withCost = [this](const std::string& cost) {
		cow(R"(<creature mood="true"><behavior id="herbivore/eating"/><moodCost need="hunger")" + cost +
			R"(/><moodCost need="milking" cost="5"/></creature>)");
	};
	const std::string where = "[creatures] Cow/Cow.xml: <creature> row 2 <moodCost> cost ";
	withCost("");
	EXPECT_EQ(cowError(), where + "is missing");
	withCost(R"( cost="-5")");
	EXPECT_EQ(cowError(), where + "must be a number, 0 or more, got \"-5\"");
	withCost(R"( cost="6abc")");
	EXPECT_EQ(cowError(), where + "must be a number, got \"6abc\"");

	withCost(R"( cost="0")");
	const EntryLoad		 loaded = clean({"Cow"});
	const CreatureEntry* creature = loaded.library.findCreature("Cow");
	ASSERT_NE(creature, nullptr);
	ASSERT_EQ(creature->needs.size(), 2U);
	EXPECT_EQ(creature->needs[0].moodCost, 0.0F) << "a cost of zero leaves the need out of mood";
	EXPECT_EQ(creature->needs[1].moodCost, 5.0F);
}

TEST_F(CreatureLoaderTest, ACreaturesFolderAndOwnFileNamesAreIdParts) {
	std::filesystem::rename(root / "creatures/Cow/being_milked.xml", root / "creatures/Cow/being milked.xml");
	cow(R"(<creature mood="false"/>)");
	EXPECT_EQ(cowError(), "[creatures] Cow/being milked.xml: the file name \"being milked\" must be letters, digits, and underscores");

	write(
		"creatures/Cow-2/Cow-2.xml",
		R"(<AssetDefinitions><AssetDef><defName>Cow-2</defName><creature mood="false"/></AssetDef></AssetDefinitions>)"
	);
	std::filesystem::remove(root / "creatures/Cow/being milked.xml");
	EXPECT_EQ(onlyError({"Cow-2"}), "[creatures] Cow-2/Cow-2.xml: the folder name \"Cow-2\" must be letters, digits, and underscores");
}

TEST_F(CreatureLoaderTest, CreatureFilesAndTheBlocksPlaceAreChecked) {
	cow(R"(<creature mood="false"><behavior id="herbivore/eating"/></creature>)");
	write("creatures/Cow/herd.xml", R"(<creature><behavior id="herbivore/eating"/></creature>)");
	EXPECT_EQ(
		cowError(),
		"[creatures] Cow/herd.xml: <creature> row 1 <behavior> id \"herbivore/eating\" includes a behavior already included at [creatures] "
		"Cow/Cow.xml: <creature> row 1 <behavior>"
	);

	cow(R"(<creature mood="false"><behavior id="herbivore/eating"/><need id="hunger" from="herbivore/eating"/></creature>)");
	write("creatures/Cow/herd.xml", R"(<creature><need id="hunger" from="herbivore/eating"/></creature>)");
	EXPECT_EQ(cowError(), "[creatures] Cow/herd.xml: <need id=\"hunger\"> from is also given in [creatures] Cow/Cow.xml");

	cow(R"(<creature mood="false"><behavior id="herbivore/eating"/><need id="hunger"><drains perGameMinute="0.05"/></need></creature>)");
	write("creatures/Cow/herd.xml", R"(<creature><need id="hunger"><drains perGameMinute="0.06"/></need></creature>)");
	EXPECT_EQ(
		cowError(),
		"[creatures] Cow/herd.xml: <need id=\"hunger\"> how the level moves (<drains> or <setBy>) is also set in [creatures] Cow/Cow.xml"
	);
	std::filesystem::remove(root / "creatures/Cow/herd.xml");

	cow("");
	EXPECT_EQ(
		cowError(),
		"[creatures] Cow/Cow.xml: <AssetDef defName=\"Cow\"> has no <creature> block; the base definition of a creature folder carries one"
	);
	cow(R"(<creature mood="false"/><creature mood="false"/>)");
	EXPECT_EQ(cowError(), "[creatures] Cow/Cow.xml: <AssetDef defName=\"Cow\"> has more than one <creature> block");
	cow(R"(<creature mood="false"/>)", R"(<AssetDef><defName>Cow_up</defName><creature mood="false"/></AssetDef>)");
	EXPECT_EQ(
		cowError(),
		"[creatures] Cow/Cow.xml: <AssetDef defName=\"Cow_up\"> has a <creature> block, which only the base definition (Cow) carries"
	);
	cow("", "", "Ox");
	EXPECT_EQ(cowError(), "[creatures] Cow/Cow.xml: no <AssetDef> has the folder's name, \"Cow\", so the creature has no base definition");

	cow(R"(<creature mood="false"/>)");
	write(
		"creatures/Cow/being_milked.xml",
		R"(<behavior id="milked"><need id="milking" label="Milking" seek="40" urgent="20" critical="5"><drains perGameMinute="0.02"/></need></behavior>)"
	);
	EXPECT_EQ(
		cowError(),
		"[creatures] Cow/being_milked.xml: <behavior id=\"milked\"> id must be the file's name, \"being_milked\", got \"milked\""
	);
}

// --- Names from the config that loads after the entries --------------------------------------------------

TEST_F(BehaviorLoaderTest, EachBorrowedNameIsCheckedOnceTheirConfigHasLoaded) {
	sample(R"(<idle chain="soil"/>
  <lowMood rampStart="25" rampFull="15" base="4" cooldownHours="4" announce="soiling_a_bd" toast="warn" tendency="Soils beds" card="Soiling a bed"><effect chain="soil"/><ends after="task"/><relief amount="small" thought="got_evn"/>
    <affinity attribute="civility" from="10" to="0" add="0.5"/><affinity attribute="civilty" from="10" to="0" add="0.5"/>
    <affinity trait="gourmand"/><affinity trait="gourmet"/></lowMood>
  <chain id="soil"><go query="bed"/><think thought="soiled_a_bed" to="self"/><think thought="soiled_bed" to="self"/></chain>
  <query id="bed" pick="weighted">
    <from kind="bed"/><from kind="bedd"/>
    <exclude fact="distance" above="5"/>
    <scale trait="gourmand" fact="distance" by="2"/>
    <scale trait="gourmet" fact="distance" by="2"/>
  </query>)");
	const EntryLoad		loaded = clean();
	const EntryNameSets names{
		.isTrait = [](std::string_view name) { return name == "gourmand"; },
		.isAttribute = [](std::string_view name) { return name == "civility"; },
		.isKind = [](std::string_view name) { return name == "bed"; },
		.isThought = [](std::string_view name) { return name == "soiled_a_bed"; },
	};
	EXPECT_EQ(
		checkEntryNames(loaded.library, names),
		(std::vector<std::string>{
			"[behaviors] test/sample.xml: <query id=\"bed\"> row 2 <from> kind \"bedd\" names no kind",
			"[behaviors] test/sample.xml: <query id=\"bed\"> row 5 <scale> trait \"gourmet\" names no trait",
			"[behaviors] test/sample.xml: <chain id=\"soil\"> step 3 <think> thought \"soiled_bed\" names no thought type",
			"[behaviors] test/sample.xml: <behavior id=\"sample\"> <lowMood> <relief> thought \"got_evn\" names no thought type",
			"[behaviors] test/sample.xml: <behavior id=\"sample\"> <lowMood> announce \"soiling_a_bd\" names no thought type",
			"[behaviors] test/sample.xml: <behavior id=\"sample\"> <lowMood> row 2 <affinity> attribute \"civilty\" names no attribute",
			"[behaviors] test/sample.xml: <behavior id=\"sample\"> <lowMood> row 4 <affinity> trait \"gourmet\" names no trait",
		})
	);
}

// --- The shipped config ----------------------------------------------------------------------------------

namespace {

	class ShippedEntriesTest : public ::testing::Test {
	  protected:
		void TearDown() override { PriorityConfig::Get().clear(); }
	};

} // namespace

TEST_F(ShippedEntriesTest, TheShippedConfigAndCreaturesLoadClean) {
	const std::filesystem::path config = test_support::repoRoot() / "assets" / "config";
	ASSERT_TRUE(PriorityConfig::Get().loadFromFile(config / "arbitration", "priority-tuning.xml"))
		<< ::testing::PrintToString(PriorityConfig::Get().problems());
	const auto& definitions = assets::testing::shippedDefinitionNames();
	ASSERT_TRUE(definitions.contains("Human") && definitions.contains("Misc_BioPile")) << "the shipped definitions were read";
	const assets::testing::ShippedEntrySources shipped = assets::testing::shippedEntrySources(PriorityConfig::Get().rungs());
	ASSERT_TRUE(shipped.errors.empty()) << ::testing::PrintToString(shipped.errors);
	const EntryLoad loaded = loadEntries(shipped.sources);
	EXPECT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
	EXPECT_TRUE(loaded.warnings.empty()) << ::testing::PrintToString(loaded.warnings);
	const CreatureEntry* creature = loaded.library.findCreature("Human");
	ASSERT_NE(creature, nullptr);
	EXPECT_TRUE(creature->mood);
	ASSERT_FALSE(creature->behaviors.empty());
	EXPECT_EQ(creature->behaviors.front(), loaded.library.findBehavior("human/eating"))
		<< "the human includes the behaviors its actions are in";
	EXPECT_TRUE(loaded.library.findAction("craft").valid()) << "the shared actions load beside the behaviors";
	const auto tuning = [&loaded](std::string_view fact) {
		const auto found = std::ranges::find(kFacts, fact, &FactDeclaration::name);
		return loaded.library.factTuning[static_cast<std::size_t>(found - kFacts.begin())];
	};
	EXPECT_FLOAT_EQ(tuning("on_shore"), 1.5F);
	EXPECT_FLOAT_EQ(tuning("waste_nearby"), 8.0F);
	EXPECT_FLOAT_EQ(tuning("food_nearby"), 15.0F);
	EXPECT_FLOAT_EQ(tuning("sleep_quality"), 0.5F);

	// The human's needs in its order, each from the behavior that brings it; hunger, thirst, energy, hygiene, recreation,
	// bladder, and digestion are met by chains, eating a meal (fetched when he carries none), drinking and washing at water,
	// sleeping, enjoying nature, and relieving (one for each need and one for both, while the other need seeks too), and
	// temperature by nothing.
	const std::vector<std::pair<std::string, std::vector<std::string>>> chainsOf = {
		{"hunger", {"human/eat_a_meal"}},
		{"thirst", {"common/drink_at_water"}},
		{"energy", {"human/sleep"}},
		{"hygiene", {"human/wash_at_water"}},
		{"recreation", {"human/enjoy_nature"}},
		{"bladder", {"human/relieve_bladder", "human/relieve_both"}},
		{"digestion", {"human/relieve_bowels", "human/relieve_both"}},
	};
	std::vector<std::pair<std::string, std::string>> needs;
	for (const CreatureNeed& need : creature->needs) {
		ASSERT_TRUE(need.behavior.valid());
		needs.emplace_back(loaded.library.needIds[need.id.index], loaded.library.behaviors[need.behavior.index].id);
		const auto chained = std::ranges::find(chainsOf, needs.back().first, &std::pair<std::string, std::vector<std::string>>::first);
		EXPECT_EQ(need.satisfiedBy.size(), chained != chainsOf.end() ? chained->second.size() : 0U) << needs.back().first;
		EXPECT_TRUE(need.moodCost.has_value()) << needs.back().first;
		if (chained != chainsOf.end() && need.satisfiedBy.size() == chained->second.size()) {
			std::vector<std::string> rows;
			for (const auto& row : need.satisfiedBy) {
				rows.push_back(row.chain.has_value() ? loaded.library.chains[row.chain->handle.index].id : std::string());
			}
			EXPECT_EQ(rows, chained->second) << needs.back().first;
		}
	}
	EXPECT_EQ(
		needs,
		(std::vector<std::pair<std::string, std::string>>{
			{"hunger", "human/eating"},
			{"thirst", "common/drinking_at_water"},
			{"energy", "human/sleeping"},
			{"bladder", "human/relieving"},
			{"digestion", "human/relieving"},
			{"hygiene", "human/washing"},
			{"recreation", "human/enjoying_nature"},
			{"temperature", "human/temperature"},
		})
	);
}

// The kinds of mark (orders/marks.xml) and the marked work that does each (work/orders.xml), and every shipped
// harvestable names a kind that takes harvestables: trees are chopped, rocks mined, and every other plant harvested.
TEST_F(ShippedEntriesTest, EveryShippedHarvestableNamesAMarkKindThatTakesIt) {
	const std::filesystem::path config = test_support::repoRoot() / "assets" / "config";
	ASSERT_TRUE(PriorityConfig::Get().loadFromFile(config / "arbitration", "priority-tuning.xml"));
	const EntryLoad loaded = loadEntries(assets::testing::shippedEntrySources(PriorityConfig::Get().rungs()).sources);
	ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
	const EntryLibrary& library = loaded.library;
	for (const std::string_view kind : {"chop", "harvest", "mine", "dig"}) {
		const EntryHandle<MarkEntry> mark = library.findMark(kind);
		ASSERT_TRUE(mark.valid()) << kind;
		EXPECT_EQ(library.marks[mark.index].on, CapabilityType::Harvestable) << kind;
		EXPECT_FALSE(library.marks[mark.index].regionOnly) << kind;
		const auto work = std::ranges::find_if(library.work, [&](const WorkEntry& entry) {
			return entry.goal == WorkGoal::Marked && entry.mark.has_value() && entry.mark->handle == mark;
		});
		ASSERT_NE(work, library.work.end()) << "marked work does " << kind;
		EXPECT_EQ(PriorityConfig::Get().rungs()[work->rung], "committed_work") << kind;
	}

	// Only a region being cleared has a loose thing carried off, by work that lifts it and sets it down.
	const EntryHandle<MarkEntry> carryOff = library.findMark("carry_off");
	ASSERT_TRUE(carryOff.valid());
	EXPECT_TRUE(library.marks[carryOff.index].regionOnly);
	EXPECT_EQ(library.marks[carryOff.index].on, CapabilityType::Carryable);

	AssetRegistry& registry = AssetRegistry::Get();
	registry.clear();
	// The registry is shared by every test: an ASSERT below must not leave the world's definitions in it.
	class ClearedAfter {
	  public:
		explicit ClearedAfter(AssetRegistry& cleared) : registry(cleared) {}
		ClearedAfter(const ClearedAfter&) = delete;
		ClearedAfter& operator=(const ClearedAfter&) = delete;
		~ClearedAfter() { registry.clear(); }

	  private:
		AssetRegistry& registry;
	};
	const ClearedAfter clearedAfter(registry);
	ASSERT_TRUE(loadShipped(registry));
	std::map<std::string, std::string> kindOf;
	std::map<std::string, std::string> rowOf;
	for (const std::string& name : registry.getDefinitionNames()) {
		const AssetDefinition* definition = registry.getDefinition(name);
		if (definition == nullptr || !definition->capabilities.harvestable.has_value()) {
			continue;
		}
		const std::string&			 order = definition->capabilities.harvestable->orderKind;
		const EntryHandle<MarkEntry> mark = library.findMark(order);
		EXPECT_TRUE(mark.valid() && library.marks[mark.index].on == CapabilityType::Harvestable) << name << " names \"" << order << "\"";
		kindOf[name] = order;
		if (definition->isSite()) {
			continue; // it gives nothing, so nobody cuts it for its goods
		}
		const AssetDefinition* yield = registry.getDefinitionById(registry.harvestYieldId(registry.getDefNameId(name)));
		ASSERT_NE(yield, nullptr) << name;
		const EntryHandle<WorkRow> row = workRowOf(library, {.work = library.findWork("cut_for_goal"), .itemCategory = yield->category, .cut = mark});
		rowOf[name] = library.workRows[row.index].id;
		EXPECT_NE(rowOf[name], "gathering") << name << " is cut under no row of its own";
	}
	EXPECT_GE(kindOf.size(), 29U);
	EXPECT_EQ(kindOf["Flora_TreeOak"], "chop");
	EXPECT_EQ(kindOf["Granite"], "mine");
	EXPECT_EQ(kindOf["Flora_BerryBush"], "harvest");
	EXPECT_EQ(kindOf["HoleInTheGroundSite"], "dig");
	EXPECT_EQ(rowOf["Flora_TreeOak"], "fell_trees");
	EXPECT_EQ(rowOf["Granite"], "mine");
	EXPECT_EQ(rowOf["Flora_BerryBush"], "foraging");
	EXPECT_EQ(rowOf["Flora_Reed"], "gather_plants") << "fiber is no food";
}

// Every shipped work entry's rows, by what its task is: a new entry fails here until it says where it falls.
TEST_F(ShippedEntriesTest, EveryShippedWorkEntryFallsUnderTheRowItsTaskBelongsTo) {
	const std::filesystem::path config = test_support::repoRoot() / "assets" / "config";
	ASSERT_TRUE(PriorityConfig::Get().loadFromFile(config / "arbitration", "priority-tuning.xml"));
	const EntryLoad loaded = loadEntries(assets::testing::shippedEntrySources(PriorityConfig::Get().rungs()).sources);
	ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
	const EntryLibrary& library = loaded.library;
	const auto			station = [](std::string_view name) { return assets::testing::shippedDefinitionNames().find(name)->second; };

	RecipeDef woodwork;
	woodwork.skillDefName = "Woodworking";
	RecipeDef weaving;
	weaving.skillDefName = "Tailoring";
	const RecipeDef unskilled;
	const auto		chop = library.findMark("chop");
	const auto		mine = library.findMark("mine");
	const auto		harvest = library.findMark("harvest");
	struct Expected {
		std::vector<std::string> work;
		WorkTask				 task;
		std::string				 row;
	};
	const std::vector<std::string> hauls = {"haul_pile", "carry_in", "pull_from_container"};
	const std::vector<Expected>	   expected = {
		{{"build"}, {.root = WorkRoot::Build}, "raise_structures"},
		{{"deconstruct"}, {}, "deconstruct"},
		{{"till", "sow"}, {.root = WorkRoot::Field}, "plant"},
		{{"harvest_crops"}, {.root = WorkRoot::Field}, "harvest_crops"},
		{{"gather_seed"}, {.root = WorkRoot::Field, .itemCategory = ItemCategory::Food, .cut = harvest}, "foraging"},
		{{"gather_seed"}, {.root = WorkRoot::Field, .itemCategory = ItemCategory::RawMaterial, .cut = harvest}, "foraging"},
		{{"place_packaged"}, {}, "furniture_install"},
		{{"hunt_marked"}, {.cut = library.findMark("hunt")}, "hunting"},
		{{"dig_marked"}, {.cut = library.findMark("dig")}, "dig"},
		{{"craft"}, {.root = WorkRoot::Craft, .recipe = &woodwork}, "woodworking"},
		{{"craft"}, {.root = WorkRoot::Craft, .recipe = &weaving}, "tailoring"},
		{{"craft"}, {.root = WorkRoot::Craft, .recipe = &unskilled}, "crafting"},
		{{"chop_marked"}, {.itemCategory = ItemCategory::RawMaterial, .cut = chop}, "fell_trees"},
		{{"mine_marked"}, {.itemCategory = ItemCategory::RawMaterial, .cut = mine}, "mine"},
		{{"harvest_marked"}, {.itemCategory = ItemCategory::Food, .cut = harvest}, "foraging"},
		{{"harvest_marked"}, {.itemCategory = ItemCategory::RawMaterial, .cut = harvest}, "gather_plants"},
		{{"chop_marked"}, {.root = WorkRoot::Build, .itemCategory = ItemCategory::RawMaterial, .cut = chop}, "clear_site"},
		{{"mine_marked"}, {.root = WorkRoot::Build, .itemCategory = ItemCategory::RawMaterial, .cut = mine}, "clear_site"},
		{{"harvest_marked"}, {.root = WorkRoot::Build, .itemCategory = ItemCategory::Food, .cut = harvest}, "clear_site"},
		{{"carry_off_marked"}, {.root = WorkRoot::Build, .itemCategory = ItemCategory::Food, .cut = library.findMark("carry_off")}, "clear_site"},
		{{"carry_off_crate"}, {.root = WorkRoot::Build, .itemCategory = ItemCategory::Furniture, .cut = library.findMark("carry_off")}, "clear_site"},
		{{"carry_off_crate"}, {.itemCategory = ItemCategory::Furniture, .cut = library.findMark("carry_off")}, "hauling"},
		{hauls, {.root = WorkRoot::Storage, .itemCategory = ItemCategory::Food}, "stock_food"},
		{hauls, {.root = WorkRoot::Storage, .itemCategory = ItemCategory::RawMaterial}, "stock_materials"},
		{hauls, {.root = WorkRoot::Storage, .itemCategory = ItemCategory::Tool}, "stock_tools"},
		{hauls, {.root = WorkRoot::Storage, .itemCategory = ItemCategory::Clothing}, "stock_clothing"},
		{hauls, {.root = WorkRoot::Storage, .itemCategory = ItemCategory::Furniture}, "stock"},
		{hauls, {.root = WorkRoot::Build, .itemCategory = ItemCategory::RawMaterial}, "supply_build_sites"},
		{hauls, {.root = WorkRoot::Craft, .station = station("CraftingArea"), .itemCategory = ItemCategory::RawMaterial}, "supply_crafting_area"},
		{hauls, {.root = WorkRoot::Craft, .station = station("Workbench"), .itemCategory = ItemCategory::RawMaterial}, "supply_workbench"},
		{hauls, {.root = WorkRoot::Craft, .station = station("Loom"), .itemCategory = ItemCategory::RawMaterial}, "supply_loom"},
		{hauls, {.root = WorkRoot::Craft, .station = station("TestPartsStation"), .itemCategory = ItemCategory::RawMaterial}, "supply_workbenches"},
	};
	std::set<std::string> listed = {"cut_for_goal"};
	const auto			  rowOf = [&](const std::string& work, WorkTask task) {
		task.work = library.findWork(work);
		return task.work.valid() ? library.workRows[workRowOf(library, task).index].id : "no work entry";
	};
	for (const Expected& one : expected) {
		for (const std::string& work : one.work) {
			EXPECT_EQ(rowOf(work, one.task), one.row) << work;
			listed.insert(work);
		}
	}
	// What a cut is for never makes it hauling.
	for (const WorkRoot root : {WorkRoot::Build, WorkRoot::Craft, WorkRoot::Storage}) {
		EXPECT_EQ(rowOf("cut_for_goal", {.root = root, .itemCategory = ItemCategory::RawMaterial, .cut = chop}), "fell_trees");
		EXPECT_EQ(rowOf("cut_for_goal", {.root = root, .itemCategory = ItemCategory::RawMaterial, .cut = mine}), "mine");
		EXPECT_EQ(rowOf("cut_for_goal", {.root = root, .itemCategory = ItemCategory::RawMaterial, .cut = harvest}), "gather_plants");
		EXPECT_EQ(rowOf("cut_for_goal", {.root = root, .itemCategory = ItemCategory::Food, .cut = harvest}), "foraging");
	}
	for (const WorkEntry& work : library.work) {
		EXPECT_TRUE(listed.contains(work.id)) << work.id << " has no row expected of it";
	}

	const auto needRow = [&](std::string_view need, std::string_view chain) {
		const EntryHandle<WorkRow> row = needRowOf(library, *library.findNeed(need), library.findChain(chain));
		return row.valid() ? library.workRows[row.index].id : "none";
	};
	ASSERT_TRUE(library.findChain("human/enjoy_nature").valid());
	EXPECT_EQ(needRow("recreation", "human/enjoy_nature"), "enjoy_nature");
	EXPECT_EQ(needRow("recreation", "none"), "recreation") << "another recreation";
	EXPECT_EQ(needRow("hunger", "none"), "none") << "eating is no row of the table";
}
