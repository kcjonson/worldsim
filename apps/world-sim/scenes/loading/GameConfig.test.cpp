// The loading scene's config load: a broken or incomplete human folder stops it before either loader.

#include "GameConfig.h"

#include <assets/AssetRegistry.h>
#include <assets/ConfigValidator.h>
#include <assets/ConstructionRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/MoodConfig.h>
#include <assets/PriorityConfig.h>
#include <assets/WorkTypeRegistry.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace {

	std::filesystem::path repoRoot() {
		// <root>/apps/world-sim/scenes/loading/GameConfig.test.cpp -> <root>
		return std::filesystem::path(__FILE__).lexically_normal().parent_path().parent_path().parent_path().parent_path().parent_path();
	}

} // namespace

namespace {

	/// A copy of the shipped human's folder under a fresh temp root, removed with the fixture.
	class GameConfigTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			root = std::filesystem::temp_directory_path() / ("worldsim-game-config-" + std::to_string(std::random_device{}()));
			human = root / "creatures" / "Human";
			std::filesystem::create_directories(human);
			std::filesystem::copy(shippedHuman(), human, std::filesystem::copy_options::recursive);
			// A marker: loadWorkConfig clears the mood config first and, given a config root that does not exist,
			// fails without loading it again, so it still being loaded after means loadWorkConfig never ran.
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(shippedHuman(), "mood.xml"));
		}

		void TearDown() override {
			std::filesystem::remove_all(root);
			assets::MoodConfig::Get().clear();
		}

		static std::filesystem::path shippedHuman() { return repoRoot() / "assets" / "world" / "creatures" / "Human"; }

		/// The load with a config root that does not exist: any loader that runs adds an error of its own.
		[[nodiscard]] world_sim::GameConfigLoad load() const {
			return world_sim::loadGameConfig(root / "no-such-config", root / "creatures");
		}

		std::filesystem::path root;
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
	/// cleared after, as the load fills them. The asset registry holds the one definition the shipped entries spawn.
	class GameConfigNamesTest : public GameConfigTest {
	  protected:
		void SetUp() override {
			GameConfigTest::SetUp();
			std::filesystem::copy(repoRoot() / "assets" / "config", root / "config", std::filesystem::copy_options::recursive);
			assets::AssetDefinition bioPile;
			bioPile.defName = "Misc_BioPile";
			assets::AssetRegistry::Get().registerTestDefinition(std::move(bioPile));
		}

		void TearDown() override {
			GameConfigTest::TearDown();
			assets::AssetRegistry::Get().clearDefinitions();
			assets::WorkTypeRegistry::Get().clear();
			assets::PriorityConfig::Get().clear();
			assets::ConstructionRegistry::Get().clear();
			assets::MemoryConfig::Get().clear();
			assets::ConfigValidator::clearErrors();
		}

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

TEST_F(GameConfigNamesTest, AHumanWithoutANeedTheSimTracksFailsTheLoad) {
	const world_sim::GameConfigLoad shipped = loadAll();
	ASSERT_TRUE(shipped.errors.empty()) << ::testing::PrintToString(shipped.errors);
	EXPECT_FLOAT_EQ(shipped.needLevels.drainOf(ecs::NeedType::Thirst), 0.12F) << "the human's need levels resolve with the load";

	// The needs file the human's folder once held is no root a creature folder holds.
	std::ofstream(human / "needs.xml") << R"(<Needs><Need name="Hunger" seek="50" urgent="25" critical="10" cost="25"/></Needs>)";
	EXPECT_EQ(
		loadAll().errors,
		std::vector<std::string>{
			"[creatures] needs.xml: the root element <Needs> is not one a creature folder holds (<Mood>, <Memory>, <Traits>, "
			"<Attributes>, <creature>, <behavior>)"
		}
	);
	std::filesystem::remove(human / "needs.xml");

	// The human stops including the behavior that brings hygiene, and stops giving its cost.
	const auto without = [this](const std::string& line) {
		std::ifstream	  in(human / "Human.xml");
		std::string		  text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		const std::size_t at = text.find(line);
		ASSERT_NE(at, std::string::npos) << line;
		in.close();
		text.erase(at, line.size());
		std::ofstream(human / "Human.xml") << text;
	};
	ASSERT_NO_FATAL_FAILURE(without(R"(<behavior id="human/washing"/>)"));
	ASSERT_NO_FATAL_FAILURE(without(R"(<moodCost need="hygiene" cost="15"/>)"));
	const world_sim::GameConfigLoad lacking = loadAll();
	EXPECT_EQ(
		lacking.errors,
		std::vector<std::string>{"[creatures] Human: has no need \"hygiene\", which the sim tracks for every colonist"}
	);
	EXPECT_FLOAT_EQ(lacking.needLevels.drainOf(ecs::NeedType::Thirst), 0.0F) << "a failed load keeps no need levels";
}

TEST_F(GameConfigNamesTest, AThoughtSourceNamingNoActionEntryFailsTheLoad) {
	const world_sim::GameConfigLoad shipped = loadAll();
	EXPECT_TRUE(shipped.errors.empty()) << ::testing::PrintToString(shipped.errors);
	EXPECT_EQ(shipped.actions.eat().entry, shipped.entries.findAction("human/eat")) << "the factories' entries resolve with the load";

	std::ofstream(root / "config" / "thoughts" / "stray.xml") << R"(<thoughts>
  <thought id="stray" label="Stray" importance="trivial"><source trigger="actionFinishes" action="human/eats"/><feeling is="content"/></thought>
</thoughts>)";
	const world_sim::GameConfigLoad stray = loadAll();
	EXPECT_EQ(stray.errors, std::vector<std::string>{"[thoughts] stray.xml: thought 'stray' source 1: no action is called 'human/eats'"});
}
