// The loading scene's config load: a broken or incomplete human folder stops it before either loader.

#include "GameConfig.h"

#include <assets/AssetRegistry.h>
#include <assets/ConfigValidator.h>
#include <assets/ConstructionRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/MoodConfig.h>
#include <assets/PriorityConfig.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace {

	/// A copy of the shipped human's folder under a fresh temp root, removed with the fixture.
	class GameConfigTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			human = root / "creatures" / "Human";
			std::filesystem::create_directories(human);
			std::filesystem::copy(shippedHuman(), human, std::filesystem::copy_options::recursive);
			// A marker: loadWorkConfig clears the mood config first and, given a config root that does not exist,
			// fails without loading it again, so it still being loaded after means loadWorkConfig never ran.
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(shippedHuman(), "mood.xml"));
		}

		void TearDown() override { assets::MoodConfig::Get().clear(); }

		static std::filesystem::path shippedHuman() { return test_support::repoRoot() / "assets" / "world" / "creatures" / "Human"; }

		/// The load with a config root that does not exist: any loader that runs adds an error of its own.
		[[nodiscard]] world_sim::GameConfigLoad load() const {
			return world_sim::loadGameConfig(root / "no-such-config", root / "creatures");
		}

		test_support::TempFolder temporary{"game-config"};
		std::filesystem::path	 root = temporary.path();
		std::filesystem::path human;
	};

} // namespace

TEST_F(GameConfigTest, ABrokenHumanFolderIsTheLoadsOnlyErrorsAndNeitherLoaderRuns) {
	std::ofstream(human / "herd.xml") << "<Herd/>";

	const world_sim::GameConfigLoad result = load();
	EXPECT_EQ(
		result.errors,
		std::vector<std::string>{
			"[creatures] herd.xml: the root element <Herd> is not one a creature folder holds (<Mood>, <Memory>, <Traits>, <Attributes>, "
			"<creature>, <behavior>)"
		}
	);
	EXPECT_TRUE(assets::MoodConfig::Get().loaded()) << "loadWorkConfig never ran";
	EXPECT_EQ(result.rules.traits, nullptr) << "nor did the colonist rules";
}

TEST_F(GameConfigTest, EachKindTheHumanLacksIsOneErrorAndNeitherLoaderRuns) {
	std::filesystem::remove(human / "attributes.xml");
	std::filesystem::remove(human / "memory.xml");

	const world_sim::GameConfigLoad result = load();
	EXPECT_EQ(
		result.errors,
		(std::vector<std::string>{
			"[creatures] creatures/Human: no file has a <Memory> root",
			"[creatures] creatures/Human: no file has a <Attributes> root",
		})
	);
	EXPECT_TRUE(assets::MoodConfig::Get().loaded()) << "loadWorkConfig never ran";
	EXPECT_EQ(result.rules.traits, nullptr) << "nor did the colonist rules";
}

namespace {

	/// The whole shipped config copied beside the human, so every loader runs; the work config's registries are
	/// cleared after, as the load fills them. The asset registry holds the definitions the shipped entries name.
	class GameConfigNamesTest : public GameConfigTest {
	  protected:
		void SetUp() override {
			GameConfigTest::SetUp();
			std::filesystem::copy(
				test_support::repoRoot() / "assets" / "config", root / "config", std::filesystem::copy_options::recursive
			);
			for (const char* defName : {"Misc_BioPile", "CraftingArea", "Workbench", "Loom"}) {
				assets::AssetDefinition definition;
				definition.defName = defName;
				assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
			}
		}

		void TearDown() override {
			GameConfigTest::TearDown();
			assets::AssetRegistry::Get().clearDefinitions();
			assets::PriorityConfig::Get() = priorities;
			assets::ConstructionRegistry::Get().clear();
			assets::MemoryConfig::Get().clear();
			assets::ConfigValidator::clearErrors();
		}

		/// Other tests load it once for the whole run.
		assets::PriorityConfig priorities = assets::PriorityConfig::Get();

		/// A behavior naming `kind` in a query, `trait` in a scale row, and `thought` in a think step.
		void behaviorNaming(const std::string& kind, const std::string& trait, const std::string& thought) const {
			std::filesystem::create_directories(root / "config" / "behaviors" / "test");
			std::ofstream(root / "config" / "behaviors" / "test" / "names.xml") << R"(<behavior id="names"><idle chain="look"/>
  <chain id="look"><go query="near"/><think thought=")" << thought << R"(" to="self"/></chain>
  <query id="near"><from kind=")" << kind << R"("/><weigh fact="distance" by="-1"/><scale trait=")"
																				<< trait << R"(" fact="distance" by="2"/></query>
</behavior>)";
		}

		[[nodiscard]] world_sim::GameConfigLoad loadAll() const { return world_sim::loadGameConfig(root / "config", root / "creatures"); }
	};

} // namespace

TEST_F(GameConfigNamesTest, EntriesNamingAnUnknownKindTraitOrThoughtFailTheLoad) {
	behaviorNaming("food", "night_owl", "ate_good_meal");
	const world_sim::GameConfigLoad known = loadAll();
	EXPECT_TRUE(known.errors.empty()) << ::testing::PrintToString(known.errors);
	EXPECT_TRUE(known.entries.findChain("test/look").valid()) << "a known kind, trait, and thought load clean";

	behaviorNaming("fod", "night_owel", "ate_god_meal");
	const world_sim::GameConfigLoad unknown = loadAll();
	EXPECT_EQ(
		unknown.errors,
		(std::vector<std::string>{
			"[behaviors] test/names.xml: <query id=\"near\"> row 1 <from> kind \"fod\" names no kind",
			"[behaviors] test/names.xml: <query id=\"near\"> row 3 <scale> trait \"night_owel\" names no trait",
			"[behaviors] test/names.xml: <chain id=\"look\"> step 2 <think> thought \"ate_god_meal\" names no thought type",
		})
	);
	EXPECT_FALSE(unknown.entries.findChain("test/look").valid()) << "a failed load leaves the library empty";
}

// A low-mood target query's <from kind> decides what its rows' facts may read, so a kind that names nothing is the name
// check's one error, and the facts are checked only once every name is known.
TEST_F(GameConfigNamesTest, AnUnknownKindInALowMoodTargetIsOneError) {
	const auto lowMoodDrawing = [this](const std::string& kind, const std::string& trait) {
		std::filesystem::create_directories(root / "config" / "behaviors" / "test");
		std::ofstream(root / "config" / "behaviors" / "test" / "sulking.xml") << R"(<behavior id="sulking">
  <lowMood base="6" cooldownHours="4" announce="idle_musing" toast="warn" tendency="Sulks" card="Sulking"><target query="drawn"/><weight when="human_mood(target) &lt; 0.3" multiply="2"/>
    <effect chain="sulk"/><ends after="task"/><relief amount="none"/>
    <affinity attribute="civility" from="10" to="0" add="0.5"/><affinity trait=")"
																		  << trait << R"("/></lowMood>
  <query id="drawn" pick="weighted"><from kind=")" << kind << R"("/><exclude fact="distance" above="5"/><scale trait=")"
																		  << trait << R"(" fact="distance" by="2"/></query>
  <chain id="sulk"><leave_colony/></chain>
</behavior>)";
	};
	lowMoodDrawing("colonist", "night_owl");
	const world_sim::GameConfigLoad known = loadAll();
	EXPECT_TRUE(known.errors.empty()) << ::testing::PrintToString(known.errors);

	lowMoodDrawing("colonst", "night_owl");
	EXPECT_EQ(
		loadAll().errors,
		std::vector<std::string>{"[behaviors] test/sulking.xml: <query id=\"drawn\"> row 1 <from> kind \"colonst\" names no kind"}
	);

	// The facts read only the kinds, so a wrong trait leaves them checked: a bed draws no mover, and the trait is named
	// twice, three errors.
	lowMoodDrawing("bed", "night_owel");
	EXPECT_EQ(
		loadAll().errors,
		(std::vector<std::string>{
			"[behaviors] test/sulking.xml: <query id=\"drawn\"> row 3 <scale> trait \"night_owel\" names no trait",
			"[behaviors] test/sulking.xml: <behavior id=\"sulking\"> <lowMood> row 2 <affinity> trait \"night_owel\" names no trait",
			"[behaviors] test/sulking.xml: <behavior id=\"sulking\"> <lowMood> row 1 <weight> reads human_mood(target), which describes "
			"movers, and query \"test/drawn\" draws none of them",
		})
	);
}

// The vocabulary checks names the library supplies, so a library that fails leaves them unknown, not wrong: its error is
// the load's only one, and no task group reports the chains it names as missing.
TEST_F(GameConfigNamesTest, AFailedLibraryOrWorkConfigIsTheLoadsOnlyError) {
	std::ofstream(root / "config" / "work" / "stray.xml") << R"(<colonyWork><chain id="go"><go query="nowhere"/></chain></colonyWork>)";
	EXPECT_EQ(loadAll().errors, std::vector<std::string>{"[work] stray.xml: <chain id=\"go\"> step 1 <go> query \"nowhere\" names no query"});
	// A conditions file's own mistake needs no library to find, so it is reported beside the library's.
	std::ofstream(root / "config" / "conditions" / "stray.xml") << "<ConditionVocabulary><Bogus/></ConditionVocabulary>";
	const world_sim::GameConfigLoad both = loadAll();
	ASSERT_EQ(both.errors.size(), 2U) << ::testing::PrintToString(both.errors);
	EXPECT_EQ(both.errors[0], "[work] stray.xml: <chain id=\"go\"> step 1 <go> query \"nowhere\" names no query");
	EXPECT_EQ(both.errors[1].rfind("[conditions] ", 0), 0U) << both.errors[1];
	EXPECT_NE(both.errors[1].find("unknown element <Bogus>"), std::string::npos) << both.errors[1];
	std::filesystem::remove(root / "config" / "conditions" / "stray.xml");
	std::filesystem::remove(root / "config" / "work" / "stray.xml");

	std::ofstream(root / "config" / "arbitration" / "rungs.xml") << "<arbitration/>";
	EXPECT_EQ(
		loadAll().errors,
		std::vector<std::string>{
			"[arbitration] arbitration: 2 files; one file declares the ladder and the bonuses (priority-tuning.xml, rungs.xml)"
		}
	);
}

TEST_F(GameConfigNamesTest, ATaskGroupNamingNoChainIsOneError) {
	std::ofstream(root / "config" / "conditions" / "tidying.xml")
		<< R"(<ConditionVocabulary><TaskGroup name="tidying">haul_from_pile</TaskGroup></ConditionVocabulary>)";
	const world_sim::GameConfigLoad known = loadAll();
	EXPECT_TRUE(known.errors.empty()) << ::testing::PrintToString(known.errors);

	std::ofstream(root / "config" / "conditions" / "tidying.xml")
		<< R"(<ConditionVocabulary><TaskGroup name="tidying">haul_from_pyle</TaskGroup></ConditionVocabulary>)";
	EXPECT_EQ(loadAll().errors, std::vector<std::string>{"[conditions] task group 'tidying': no chain is called 'haul_from_pyle'"});
}

TEST_F(GameConfigNamesTest, ARowConditionTheVocabularyCannotParseFailsTheLoad) {
	// The config load compiles the rows' conditions once the vocabulary is frozen; what a condition that does not parse
	// reads like is the row conditions' own test.
	const auto behaviorWhen = [this](const std::string& idleWhen) {
		std::filesystem::create_directories(root / "config" / "behaviors" / "test");
		std::ofstream(root / "config" / "behaviors" / "test" / "rows.xml")
			<< "<behavior id=\"rows\"><idle chain=\"look\" when=\"" << idleWhen << "\"/>\n"
			<< "  <chain id=\"look\"><go query=\"near\"/></chain>\n"
			<< "  <query id=\"near\"><from kind=\"food\"/><weigh fact=\"distance\" by=\"-1\"/></query>\n</behavior>";
	};
	behaviorWhen("need(hunger) &lt; 50");
	const world_sim::GameConfigLoad known = loadAll();
	EXPECT_TRUE(known.errors.empty()) << ::testing::PrintToString(known.errors);
	EXPECT_TRUE(known.rowConditions.compiledFrom(known.entries)) << "compiled with the load";

	behaviorWhen("pocket_food &lt; 1");
	const world_sim::GameConfigLoad unknown = loadAll();
	ASSERT_EQ(unknown.errors.size(), 1U) << ::testing::PrintToString(unknown.errors);
	EXPECT_EQ(unknown.errors[0].rfind("[behaviors] test/rows.xml: <behavior id=\"rows\"> row 1 <idle>: ", 0), 0U) << unknown.errors[0];
	EXPECT_FALSE(unknown.entries.findBehavior("test/rows").valid()) << "a failed load leaves the library empty";
	EXPECT_TRUE(unknown.rowConditions.compiledFrom(unknown.entries)) << "and its row conditions with it";
}

// place_to_sleep takes any sleepable thing over the ground, so one that sleeps no better than the ground (0.5) fails the
// load.
TEST_F(GameConfigNamesTest, ASleepableThingNoBetterThanTheGroundFailsTheLoad) {
	assets::AssetDefinition bed;
	bed.defName = "Test_Bed";
	bed.capabilities.sleepable = assets::SleepableCapability{.quality = 51.0F};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(bed));
	const world_sim::GameConfigLoad better = loadAll();
	EXPECT_TRUE(better.errors.empty()) << ::testing::PrintToString(better.errors);

	assets::AssetDefinition mat;
	mat.defName = "Test_Mat";
	mat.capabilities.sleepable = assets::SleepableCapability{.quality = 40.0F};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(mat));
	EXPECT_EQ(
		loadAll().errors, std::vector<std::string>{"[assets] Test_Mat: its sleepable quality 40 sleeps no better than the ground (50)"}
	);
}

// A harvestable names the kind of mark that takes it (colony-orders.md) and the noun the order tools count it by: one
// naming no kind, or a kind marks.xml lacks, or with no noun, fails the load.
TEST_F(GameConfigNamesTest, AHarvestableNamingNoMarkKindOrNoNounFailsTheLoad) {
	const assets::Noun		rocks{.one = "rock", .other = "rocks"};
	assets::AssetDefinition rock;
	rock.defName = "Test_Rock";
	rock.noun = rocks;
	rock.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "mine"};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(rock));
	const world_sim::GameConfigLoad named = loadAll();
	EXPECT_TRUE(named.errors.empty()) << ::testing::PrintToString(named.errors);

	assets::AssetDefinition unnamed;
	unnamed.defName = "Test_Bush";
	unnamed.noun = rocks;
	unnamed.capabilities.harvestable = assets::HarvestableCapability{};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(unnamed));
	assets::AssetDefinition unknown;
	unknown.defName = "Test_Stump";
	unknown.noun = rocks;
	unknown.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "fish"};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(unknown));
	assets::AssetDefinition uncounted;
	uncounted.defName = "Test_Boulder";
	uncounted.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "mine"};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(uncounted));
	std::vector<std::string> errors = loadAll().errors;
	std::ranges::sort(errors);
	EXPECT_EQ(
		errors,
		(std::vector<std::string>{
			"[assets] Test_Boulder: a harvestable or huntable needs a <noun one other>",
			"[assets] Test_Bush: its harvestable order \"\" names no mark kind that takes harvestables",
			"[assets] Test_Stump: its harvestable order \"fish\" names no mark kind that takes harvestables",
		})
	);
}

// What a harvestable becomes stands in its place, so it has to be an asset.
TEST_F(GameConfigNamesTest, AHarvestableBecomingNoAssetFailsTheLoad) {
	const auto site = [](const char* becomes) {
		assets::AssetDefinition definition;
		definition.defName = "Test_Site";
		definition.noun = {.one = "hole", .other = "holes"};
		definition.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "mine", .becomes = becomes};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
	};
	assets::AssetDefinition hole;
	hole.defName = "Test_Hole";
	assets::AssetRegistry::Get().registerTestDefinition(std::move(hole));
	site("Test_Hole");
	const world_sim::GameConfigLoad named = loadAll();
	EXPECT_TRUE(named.errors.empty()) << ::testing::PrintToString(named.errors);

	site("Test_Pit");
	EXPECT_EQ(loadAll().errors, std::vector<std::string>{"[assets] Test_Site: its harvestable becomes \"Test_Pit\", which is no asset"});
}

// A hunt leaves its yield as an item (colony-orders.md, Animals and hunting), and the Hunt tool counts what it marks by
// its noun: a huntable whose yield is no item, or with no noun, fails the load.
TEST_F(GameConfigNamesTest, AHuntableWhoseYieldIsNoItemOrWithNoNounFailsTheLoad) {
	const assets::Noun deerNoun{.one = "deer", .other = "deer"};
	assets::AssetDefinition carcass;
	carcass.defName = "Test_Carcass";
	carcass.itemProperties = assets::ItemProperties{};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(carcass));
	assets::AssetDefinition deer;
	deer.defName = "Test_Deer";
	deer.noun = deerNoun;
	deer.capabilities.huntable = assets::HuntableCapability{.yieldDefName = "Test_Carcass"};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(deer));
	const world_sim::GameConfigLoad named = loadAll();
	EXPECT_TRUE(named.errors.empty()) << ::testing::PrintToString(named.errors);

	assets::AssetDefinition stag;
	stag.defName = "Test_Stag";
	stag.noun = deerNoun;
	stag.capabilities.huntable = assets::HuntableCapability{.yieldDefName = "Test_Antler"};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(stag));
	assets::AssetDefinition fawn;
	fawn.defName = "Test_Fawn";
	fawn.capabilities.huntable = assets::HuntableCapability{.yieldDefName = "Test_Carcass"};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(fawn));
	std::vector<std::string> errors = loadAll().errors;
	std::ranges::sort(errors);
	EXPECT_EQ(
		errors,
		(std::vector<std::string>{
			"[assets] Test_Fawn: a harvestable or huntable needs a <noun one other>",
			"[assets] Test_Stag: its huntable yield \"Test_Antler\" is no item",
		})
	);
}

TEST_F(GameConfigNamesTest, AThoughtSourceNamingNoActionEntryFailsTheLoad) {
	const world_sim::GameConfigLoad shipped = loadAll();
	EXPECT_TRUE(shipped.errors.empty()) << ::testing::PrintToString(shipped.errors);
	EXPECT_EQ(shipped.actions.of(shipped.entries.findAction("craft")).entry, shipped.entries.findAction("craft")) << "the action entries resolve with the load";

	std::ofstream(root / "config" / "thoughts" / "stray.xml") << R"(<thoughts>
  <thought id="stray" label="Stray" importance="trivial"><source trigger="actionFinishes" action="human/eats"/><feeling is="content"/></thought>
</thoughts>)";
	const world_sim::GameConfigLoad stray = loadAll();
	EXPECT_EQ(stray.errors, std::vector<std::string>{"[thoughts] stray.xml: thought 'stray' source 1: no action is called 'human/eats'"});
}

// A mark kind's badge draws its icon from the icon set in a theme colour: a name either lacks is one error, and no
// colour at all is one too.
TEST(MarkKindErrorsTest, AKindsIconAndColourMustBeTheThemes) {
	assets::EntryLibrary entries;
	entries.marks.push_back({.id = "chop", .label = "Chop", .icon = "axe", .colour = "mark-chop"});
	EXPECT_TRUE(world_sim::markKindErrors(entries).empty()) << ::testing::PrintToString(world_sim::markKindErrors(entries));

	entries.marks.push_back({.id = "dig", .label = "Dig", .icon = "shovel", .colour = "mark-mine"});
	entries.marks.push_back({.id = "fish", .label = "Fish", .icon = "hand", .colour = "mark-fish"});
	entries.marks.push_back({.id = "pick", .label = "Pick", .icon = "hand", .colour = ""});
	EXPECT_EQ(
		world_sim::markKindErrors(entries),
		(std::vector<std::string>{
			"[orders] mark dig: no icon named \"shovel\" in the icon set",
			"[orders] mark fish: no theme colour named \"mark-fish\"",
			"[orders] mark pick: no theme colour named \"\"",
		})
	);
}
