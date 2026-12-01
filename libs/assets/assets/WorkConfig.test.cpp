// Unit tests for Work Configuration System
// Tests PriorityConfig (the arbitration file), ConfigValidator, and loadWorkConfig.

#include "assets/WorkConfig.h"
#include "assets/ConfigValidator.h"
#include "assets/ConstructionRegistry.h"
#include "assets/MemoryConfig.h"
#include "assets/MoodConfig.h"
#include "assets/PriorityConfig.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

using namespace assets;

// ============================================================================
// Test Helpers
// ============================================================================

class WorkConfigTest : public ::testing::Test {
  protected:
	void SetUp() override {
		// Clear all registries before each test
		PriorityConfig::Get().clear();
		ConstructionRegistry::Get().clear();
		ConfigValidator::clearErrors();
	}

	void TearDown() override {
		// Clean up temp files
		for (const auto& file : tempFiles) {
			std::remove(file.c_str());
		}
		tempFiles.clear();
	}

	// Write content to a temp file and return path. The name includes a
	// process-unique random token so test binaries ctest runs in parallel
	// don't collide, and so stale files from a prior crashed run aren't reused.
	std::string writeTempFile(const std::string& content, const std::string& suffix) {
		static const std::string token = [] {
			std::random_device rd;
			return std::to_string(rd()) + "_" + std::to_string(rd());
		}();
		static std::atomic<int> counter{0};
		std::filesystem::path	path =
			std::filesystem::temp_directory_path() / ("workconfig_" + token + "_" + std::to_string(counter++) + suffix);

		std::ofstream file(path);
		file << content;
		file.close();

		tempFiles.push_back(path.string());
		return path.string();
	}

	/// Loads the temp file at `path` into `config`, naming it by its file name.
	template <typename Config>
	static bool loadTemp(Config& config, const std::string& path) {
		const std::filesystem::path file(path);
		return config.loadFromFile(file.parent_path(), file.filename());
	}

	static std::string fileNameOf(const std::string& path) { return std::filesystem::path(path).filename().string(); }

	std::vector<std::string> tempFiles;
};

// ============================================================================
// PriorityConfig Tests
// ============================================================================

TEST_F(WorkConfigTest, PriorityConfig_LoadValidXML) {
	std::string xml = R"(<?xml version="1.0"?>
<arbitration>
  <ladder><rung name="survival"/><rung name="critical_need"/><rung name="idle"/></ladder>
  <Bonuses>
    <DistanceFactor><maxDistance>60</maxDistance><maxFactor>300</maxFactor></DistanceFactor>
    <InProgress>
      <bonus>40</bonus>
    </InProgress>
    <TaskAge><bonusPerMinute>1</bonusPerMinute><maxBonus>100</maxBonus></TaskAge>
    <StoragePriority><weight>300</weight></StoragePriority>
  </Bonuses>
</arbitration>)";

	std::string path = writeTempFile(xml, ".xml");
	bool		loaded = loadTemp(PriorityConfig::Get(), path);

	EXPECT_TRUE(loaded);
	EXPECT_EQ(PriorityConfig::Get().getInProgressBonus(), 40);
	EXPECT_EQ(PriorityConfig::Get().rungs(), (std::vector<std::string>{"survival", "critical_need", "idle"}));
}

// ============================================================================
// loadWorkConfig
// ============================================================================

namespace {
	std::filesystem::path shippedConfigRoot() {
		// <root>/libs/assets/assets/WorkConfig.test.cpp -> <root>/assets/config
		return std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path() / "assets" / "config";
	}

	std::filesystem::path shippedHumanFolder() {
		return shippedConfigRoot().parent_path() / "world" / "creatures" / "Human";
	}

	/// The shipped human's files; a broken shipped folder stops the run, as the sim tests' shippedHumanConfig does.
	CreatureConfigFiles shippedHuman() {
		CreatureConfigFiles			   human = creatureConfigFiles(shippedHumanFolder());
		std::vector<std::string>	   errors = human.errors;
		const std::vector<std::string> missing = missingKinds(human);
		errors.insert(errors.end(), missing.begin(), missing.end());
		for (const std::string& error : errors) {
			std::fprintf(stderr, "shipped human config: %s\n", error.c_str());
		}
		if (!errors.empty()) {
			std::abort();
		}
		return human;
	}
} // namespace

TEST_F(WorkConfigTest, LoadWorkConfig_ShippedConfigLoadsClean) {
	for (const auto& error : loadWorkConfig(shippedConfigRoot(), shippedHuman())) {
		ADD_FAILURE() << error;
	}
	EXPECT_FALSE(PriorityConfig::Get().rungs().empty());
	EXPECT_TRUE(ConstructionRegistry::Get().materialsLoaded());
}

namespace {
	/// Every bonus an <arbitration> file must give, at the shipped values.
	const std::string kBonuses = "<Bonuses><DistanceFactor><maxDistance>60</maxDistance><maxFactor>300</maxFactor></DistanceFactor>"
								 "<InProgress><bonus>50</bonus></InProgress><TaskAge><bonusPerMinute>1</bonusPerMinute>"
								 "<maxBonus>100</maxBonus></TaskAge><StoragePriority><weight>300</weight></StoragePriority></Bonuses>";

	std::string priorityTuningWith(const std::string& maxDistance, const std::string& extra = "") {
		return "<arbitration><ladder><rung name=\"survival\"/></ladder>" + extra + "<Bonuses>" + "<DistanceFactor>" + maxDistance +
			   "<maxFactor>300</maxFactor></DistanceFactor>" + "<InProgress><bonus>50</bonus></InProgress>" +
			   "<TaskAge><bonusPerMinute>1</bonusPerMinute><maxBonus>100</maxBonus></TaskAge>" +
			   "<StoragePriority><weight>300</weight></StoragePriority></Bonuses></arbitration>";
	}

	std::string moodWith(const std::string& easing) {
		return "<Mood>" + easing +
			   "<NeedPenalty comfortable=\"70\" warning=\"30\" penaltyAtWarning=\"0.3\"/>"
			   "<Bands><Band name=\"Content\" from=\"0\"/></Bands></Mood>";
	}
} // namespace

TEST_F(WorkConfigTest, PriorityConfig_ShippedValuesArePinned) {
	ASSERT_TRUE(PriorityConfig::Get().loadFromFile(shippedConfigRoot(), "arbitration/priority-tuning.xml"));
	const PriorityConfig& config = PriorityConfig::Get();
	EXPECT_TRUE(config.problems().empty());
	EXPECT_EQ(
		config.rungs(),
		(std::vector<std::string>{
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
		})
	);
	EXPECT_FLOAT_EQ(config.getDistanceFactorConfig().maxDistance, 60.0F);
	EXPECT_FLOAT_EQ(config.getDistanceFactorConfig().maxFactor, 300.0F);
	EXPECT_EQ(config.getInProgressBonus(), 50);
	EXPECT_EQ(config.getStoragePriorityWeight(), 300);
	EXPECT_EQ(config.getTaskAgeConfig().bonusPerMinute, 1);
	EXPECT_EQ(config.getTaskAgeConfig().maxBonus, 100);
	EXPECT_TRUE(config.decisionRungProblems().empty());
	const DecisionRungs& rungs = config.decisionRungs();
	EXPECT_LT(rungs.criticalNeed, rungs.playerOrder);
	EXPECT_LT(rungs.playerOrder, rungs.committedWork);
	EXPECT_LT(rungs.committedWork, rungs.ordinaryNeed);
	EXPECT_LT(rungs.ordinaryNeed, rungs.opportunisticWork);
	EXPECT_LT(rungs.opportunisticWork, rungs.idle);
	EXPECT_EQ(config.rungs()[config.decisionRungs().ordinaryNeed], "ordinary_need");
	EXPECT_EQ(config.rungs()[config.decisionRungs().committedWork], "committed_work");
	EXPECT_EQ(config.rungs()[config.decisionRungs().opportunisticWork], "opportunistic_work");
	EXPECT_EQ(config.rungs()[config.decisionRungs().idle], "idle");
	EXPECT_EQ(config.rungs()[config.decisionRungs().criticalNeed], "critical_need");
	EXPECT_EQ(config.rungs()[config.decisionRungs().playerOrder], "player_order");
}

TEST_F(WorkConfigTest, MoodConfig_ShippedValuesArePinned) {
	MoodConfig config;
	ASSERT_TRUE(config.loadFromFile(shippedHumanFolder(), "mood.xml"));
	EXPECT_TRUE(config.problems().empty());
	EXPECT_FLOAT_EQ(config.pointsPerGameHour(), 5.0F);
	EXPECT_FLOAT_EQ(config.needPenaltyCurve().comfortable, 70.0F);
	EXPECT_FLOAT_EQ(config.needPenaltyCurve().warning, 30.0F);
	EXPECT_FLOAT_EQ(config.needPenaltyCurve().penaltyAtWarning, 0.3F);
	ASSERT_EQ(config.bands().size(), 4U);
	EXPECT_FLOAT_EQ(config.bands().front().from, 55.0F);
}

TEST_F(WorkConfigTest, PriorityConfig_BadNumbersAreErrorsNamingFileElementAndAttribute) {
	const auto errorsFor = [this](const std::string& xml) {
		const std::string path = writeTempFile(xml, ".xml");
		PriorityConfig::Get().clear();
		EXPECT_FALSE(loadTemp(PriorityConfig::Get(), path));
		EXPECT_TRUE(PriorityConfig::Get().rungs().empty()) << "a bad file leaves no rung behind";
		ConfigValidator::clearErrors();
		EXPECT_FALSE(ConfigValidator::validatePriorityConfig()) << xml;
		std::string joined;
		for (const ValidationError& error : ConfigValidator::getErrors()) {
			joined += error.message + "\n";
		}
		EXPECT_NE(joined.find(fileNameOf(path) + ": "), std::string::npos) << joined;
		return joined;
	};

	EXPECT_NE(errorsFor(priorityTuningWith("")).find("<DistanceFactor> maxDistance is missing"), std::string::npos);
	for (const char* text : {"30abc", "abc", "", "nan"}) {
		const std::string joined = errorsFor(priorityTuningWith(std::string("<maxDistance>") + text + "</maxDistance>"));
		EXPECT_NE(joined.find(std::string("<DistanceFactor> maxDistance must be a number, got \"") + text + "\""), std::string::npos)
			<< text << ": " << joined;
	}
	const std::string taskTiers =
		errorsFor(priorityTuningWith("<maxDistance>60</maxDistance>", "<TaskTiers><Task name=\"Craft\" tier=\"4\"/></TaskTiers>"));
	EXPECT_NE(taskTiers.find("<arbitration>: unknown element <TaskTiers>"), std::string::npos)
		<< "tiers come from the ladder, so a tier table is not read: " << taskTiers;
}

TEST_F(WorkConfigTest, PriorityConfig_ElementTextIsTrimmedAndALeadingPlusIsRead) {
	const std::string path = writeTempFile(
		"<arbitration><ladder><rung name=\"survival\"/></ladder><Bonuses><DistanceFactor><maxDistance>\n  60\n</maxDistance>"
		"<maxFactor>+300</maxFactor></DistanceFactor>"
		"<InProgress><bonus>-32768</bonus></InProgress><TaskAge><bonusPerMinute> 1 </bonusPerMinute><maxBonus>32767</maxBonus></TaskAge>"
		"<StoragePriority><weight>32767</weight></StoragePriority></Bonuses></arbitration>",
		".xml"
	);
	ASSERT_TRUE(loadTemp(PriorityConfig::Get(), path));
	const PriorityConfig& config = PriorityConfig::Get();
	EXPECT_FLOAT_EQ(config.getDistanceFactorConfig().maxDistance, 60.0F);
	EXPECT_FLOAT_EQ(config.getDistanceFactorConfig().maxFactor, 300.0F);
	EXPECT_EQ(config.getTaskAgeConfig().bonusPerMinute, 1);
	EXPECT_EQ(config.getStoragePriorityWeight(), 32767);
	EXPECT_TRUE(config.problems().empty());
}

TEST_F(WorkConfigTest, PriorityConfig_NumbersInSixteenBitFieldsAreRangeChecked) {
	const std::string path = writeTempFile(
		"<arbitration><ladder><rung name=\"survival\"/></ladder><Bonuses><DistanceFactor><maxDistance>\n  60\n</maxDistance>"
		"<maxFactor>+300</maxFactor></DistanceFactor>"
		"<InProgress><bonus>40000</bonus></InProgress><TaskAge><bonusPerMinute> 1 </bonusPerMinute><maxBonus>-32769</maxBonus></TaskAge>"
		"<StoragePriority><weight>32767</weight></StoragePriority></Bonuses></arbitration>",
		".xml"
	);
	EXPECT_FALSE(loadTemp(PriorityConfig::Get(), path));
	const PriorityConfig& config = PriorityConfig::Get();
	ASSERT_EQ(config.problems().size(), 2U);
	EXPECT_NE(config.problems()[0].find("<InProgress> bonus must be a whole number from -32768 to 32767, got \"40000\""), std::string::npos)
		<< config.problems()[0];
	EXPECT_NE(
		config.problems()[1].find("<TaskAge> maxBonus must be a whole number from -32768 to 32767, got \"-32769\""), std::string::npos
	) << config.problems()[1];
}

TEST_F(WorkConfigTest, MoodConfig_BadNumbersAreErrorsNamingFileElementAndAttribute) {
	const auto errorsFor = [this](const std::string& xml) {
		const std::string path = writeTempFile(xml, ".xml");
		MoodConfig		  config;
		EXPECT_FALSE(loadTemp(config, path));
		ConfigValidator::clearErrors();
		EXPECT_FALSE(ConfigValidator::validateMood(config)) << xml;
		std::string joined;
		for (const ValidationError& error : ConfigValidator::getErrors()) {
			joined += error.message + "\n";
		}
		EXPECT_NE(joined.find(fileNameOf(path) + ": "), std::string::npos) << joined;
		return joined;
	};

	EXPECT_NE(errorsFor(moodWith("")).find("<Easing> pointsPerGameHour is missing"), std::string::npos);
	EXPECT_NE(errorsFor(moodWith("<Easing/>")).find("<Easing> pointsPerGameHour is missing"), std::string::npos);
	for (const char* text : {"30abc", "abc", "", "nan"}) {
		const std::string joined = errorsFor(moodWith(std::string("<Easing pointsPerGameHour=\"") + text + "\"/>"));
		EXPECT_NE(joined.find(std::string("<Easing> pointsPerGameHour must be a number, got \"") + text + "\""), std::string::npos)
			<< text << ": " << joined;
	}
}

TEST_F(WorkConfigTest, LoadWorkConfig_MissingFolderReportsError) {
	EXPECT_FALSE(loadWorkConfig(std::filesystem::temp_directory_path() / "no-such-work-config", shippedHuman()).empty());
}

TEST_F(WorkConfigTest, ConfigValidator_MemoryWindowMustBeAPositiveNumber) {
	for (const char* window : {"30", "0.5", "+30"}) {
		MemoryConfig config;
		ASSERT_TRUE(
			loadTemp(config, writeTempFile(std::string("<Memory><RecentSighting gameMinutes=\"") + window + "\"/></Memory>", ".xml"))
		);
		ConfigValidator::clearErrors();
		EXPECT_TRUE(ConfigValidator::validateMemory(config)) << window;
	}

	for (const char* window : {"0", "-5"}) {
		MemoryConfig config;
		ASSERT_TRUE(
			loadTemp(config, writeTempFile(std::string("<Memory><RecentSighting gameMinutes=\"") + window + "\"/></Memory>", ".xml"))
		);
		ConfigValidator::clearErrors();
		EXPECT_FALSE(ConfigValidator::validateMemory(config)) << window;
		EXPECT_EQ(ConfigValidator::getErrorCount(), 1);
	}

	const auto problemFor = [this](const std::string& sighting) {
		const std::string path = writeTempFile("<Memory>" + sighting + "</Memory>", ".xml");
		MemoryConfig	  config;
		EXPECT_FALSE(loadTemp(config, path)) << sighting;
		EXPECT_FALSE(config.loaded());
		return config.problems().size() == 1 ? config.problems().front().substr(fileNameOf(path).size()) : std::string("several problems");
	};
	EXPECT_EQ(problemFor(""), ": <RecentSighting> gameMinutes is missing");
	EXPECT_EQ(problemFor("<RecentSighting/>"), ": <RecentSighting> gameMinutes is missing");
	for (const char* window : {"abc", "30abc", "", " 30", "nan", "inf"}) {
		EXPECT_EQ(
			problemFor(std::string("<RecentSighting gameMinutes=\"") + window + "\"/>"),
			std::string(": <RecentSighting> gameMinutes must be a number, got \"") + window + "\""
		);
	}
}

TEST_F(WorkConfigTest, LoadWorkConfig_ShippedValuesArePinned) {
	ASSERT_TRUE(loadWorkConfig(shippedConfigRoot(), shippedHuman()).empty());

	EXPECT_EQ(MemoryConfig::Get().recentSightingGameMinutes(), 30.0F);
}

TEST_F(WorkConfigTest, PriorityConfig_LadderMistakesNameTheFileAndLoadNothing) {
	const auto problemsFor = [this](const std::string& ladder, const std::string& extra = "") {
		const std::string path = writeTempFile("<arbitration>" + ladder + extra + kBonuses + "</arbitration>", ".xml");
		EXPECT_FALSE(loadTemp(PriorityConfig::Get(), path));
		EXPECT_TRUE(PriorityConfig::Get().rungs().empty()) << "a file with any mistake loads no rung";
		std::vector<std::string> problems = PriorityConfig::Get().problems();
		for (std::string& problem : problems) {
			EXPECT_EQ(problem.rfind(fileNameOf(path) + ": ", 0), 0U) << problem;
			problem.erase(0, fileNameOf(path).size() + 2);
		}
		return problems;
	};

	EXPECT_EQ(problemsFor(""), std::vector<std::string>{"<arbitration> has 0 <ladder> elements; the ladder is declared once"});
	EXPECT_EQ(
		problemsFor("<ladder><rung name=\"idle\"/></ladder><ladder><rung name=\"idle\"/></ladder>"),
		std::vector<std::string>{"<arbitration> has 2 <ladder> elements; the ladder is declared once"}
	);
	EXPECT_EQ(problemsFor("<ladder/>"), std::vector<std::string>{"<ladder> has no <rung>"});
	EXPECT_EQ(
		problemsFor("<ladder><rung name=\"survival\"/><rung name=\"idle\"/><rung name=\"idle\"/></ladder>"),
		std::vector<std::string>{"<ladder> rung 3 name \"idle\" is given twice"}
	);
	EXPECT_EQ(
		problemsFor("<ladder><rung name=\"survival\"/><rung/></ladder>"), std::vector<std::string>{"<ladder> rung 2 name is missing"}
	);
	EXPECT_EQ(
		problemsFor("<ladder><rung name=\"survival\"/><rung name=\"idle\" tier=\"9\"/></ladder>"),
		std::vector<std::string>{"<ladder> rung 2: unknown attribute 'tier'"}
	);
	EXPECT_EQ(
		problemsFor("<ladder><step name=\"idle\"/></ladder>"),
		(std::vector<std::string>{"<ladder>: unknown element <step>", "<ladder> has no <rung>"})
	);
	EXPECT_EQ(
		problemsFor("<ladder><rung name=\"survival\"/></ladder>", "<Chains/>"),
		std::vector<std::string>{"<arbitration>: unknown element <Chains>"}
	);
	EXPECT_EQ(
		problemsFor("<ladder><rung name=\"idle\"/></ladder>"),
		std::vector<std::string>{"<ladder> has no rung named \"survival\", which is reserved for threats"}
	);
	EXPECT_EQ(problemsFor("<ladder><rung/></ladder>"), std::vector<std::string>{"<ladder> rung 1 name is missing"})
		<< "a nameless rung is the one error, not also the missing survival rung";
	std::string manyRungs = "<ladder><rung name=\"survival\"/>";
	for (int rung = 1; rung < 255; ++rung) {
		manyRungs += "<rung name=\"rung_" + std::to_string(rung) + "\"/>";
	}
	EXPECT_TRUE(
		loadTemp(PriorityConfig::Get(), writeTempFile("<arbitration>" + manyRungs + "</ladder>" + kBonuses + "</arbitration>", ".xml"))
	) << "255 rungs fit: position 255 is the unranked mark";
	EXPECT_EQ(PriorityConfig::Get().rungs().size(), 255U);
	manyRungs += "<rung name=\"rung_255\"/>";
	EXPECT_EQ(problemsFor(manyRungs + "</ladder>"), std::vector<std::string>{"<ladder> has 256 rungs; it holds at most 255"});
}

TEST_F(WorkConfigTest, PriorityConfig_TheDecisionsRungsKeepTheirOrder) {
	const auto problemsFor = [this](const std::string& rungs) {
		const std::string path = writeTempFile("<arbitration><ladder>" + rungs + "</ladder>" + kBonuses + "</arbitration>", ".xml");
		EXPECT_TRUE(loadTemp(PriorityConfig::Get(), path)) << "the order is the work config's check, not the file's";
		std::vector<std::string> problems = PriorityConfig::Get().decisionRungProblems();
		for (std::string& problem : problems) {
			EXPECT_EQ(problem.rfind(fileNameOf(path) + ": ", 0), 0U) << problem;
			problem.erase(0, fileNameOf(path).size() + 2);
		}
		return problems;
	};
	const auto rung = [](const char* name) {
		return std::string("<rung name=\"") + name + "\"/>";
	};

	EXPECT_TRUE(
		problemsFor(
			rung("critical_need") + rung("survival") + rung("player_order") + rung("committed_work") + rung("low_mood") +
			rung("ordinary_need") + rung("opportunistic_work") + rung("idle") + rung("after_idle")
		)
			.empty()
	) << "other rungs may sit anywhere among the decision's";
	EXPECT_EQ(
		problemsFor(
			rung("survival") + rung("critical_need") + rung("player_order") + rung("committed_work") + rung("ordinary_need") +
			rung("idle") + rung("opportunistic_work")
		),
		std::vector<std::string>{
			"<ladder> has \"idle\" above \"opportunistic_work\"; the decision ranks options on critical_need, player_order, "
			"committed_work, ordinary_need, opportunistic_work, and idle, in that order"
		}
	);
	EXPECT_EQ(
		problemsFor(
			rung("survival") + rung("ordinary_need") + rung("critical_need") + rung("player_order") + rung("committed_work") +
			rung("opportunistic_work") + rung("idle")
		),
		std::vector<std::string>{
			"<ladder> has \"ordinary_need\" above \"committed_work\"; the decision ranks options on critical_need, player_order, "
			"committed_work, ordinary_need, opportunistic_work, and idle, in that order"
		}
	) << "one error, naming the first two out of order";
	EXPECT_EQ(
		problemsFor(
			rung("survival") + rung("critical_need") + rung("committed_work") + rung("player_order") + rung("ordinary_need") +
			rung("opportunistic_work") + rung("idle")
		),
		std::vector<std::string>{
			"<ladder> has \"committed_work\" above \"player_order\"; the decision ranks options on critical_need, player_order, "
			"committed_work, ordinary_need, opportunistic_work, and idle, in that order"
		}
	) << "an order outranks committed work";
}

TEST_F(WorkConfigTest, PriorityConfig_TaskAgeBonusIsCappedAtAnyAge) {
	ASSERT_TRUE(loadTemp(PriorityConfig::Get(), writeTempFile(priorityTuningWith("<maxDistance>60</maxDistance>"), ".xml")));
	const PriorityConfig& config = PriorityConfig::Get();
	EXPECT_EQ(config.calculateTaskAgeBonus(0.0F), 0);
	EXPECT_EQ(config.calculateTaskAgeBonus(30.0F * 60.0F), 30);
	EXPECT_EQ(config.calculateTaskAgeBonus(100.0F * 60.0F), 100);
	EXPECT_EQ(config.calculateTaskAgeBonus(40000.0F * 60.0F), 100) << "past the int16 range of minutes";
	EXPECT_EQ(config.calculateTaskAgeBonus(1.0e30F), 100);
}

TEST_F(WorkConfigTest, LoadWorkConfig_ErrorsNameFilesRelativeToTheConfigRoot) {
	const std::filesystem::path root = writeTempFile("", "_root");
	std::filesystem::remove(root);
	std::filesystem::copy(shippedConfigRoot(), root, std::filesystem::copy_options::recursive);
	const auto replaceIn = [&root](const std::filesystem::path& file, const std::string& from, const std::string& to) {
		std::ifstream in(root / file);
		std::string	  text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		in.close();
		ASSERT_NE(text.find(from), std::string::npos) << from;
		text.replace(text.find(from), from.size(), to);
		std::ofstream(root / file) << text;
	};
	replaceIn("arbitration/priority-tuning.xml", "<bonus>50</bonus>", "<bonus>fifty</bonus>");
	EXPECT_EQ(
		loadWorkConfig(root, shippedHuman()),
		std::vector<std::string>{
			"[arbitration] priority-tuning.xml: <InProgress> bonus must be a whole number from -32768 to 32767, got \"fifty\""
		}
	);
	EXPECT_TRUE(PriorityConfig::Get().rungs().empty());

	replaceIn("arbitration/priority-tuning.xml", "<bonus>fifty</bonus>", "<bonus>50</bonus>");
	replaceIn("arbitration/priority-tuning.xml", "<rung name=\"ordinary_need\"/>", "");
	EXPECT_EQ(
		loadWorkConfig(root, shippedHuman()),
		std::vector<std::string>{
			"[arbitration] priority-tuning.xml: <ladder> has no rung named \"ordinary_need\", which the decision ranks options on"
		}
	) << "a ladder without a rung the decision ranks on never reaches play";

	std::ofstream(root / "arbitration" / "more-rungs.xml") << "<arbitration/>";
	EXPECT_EQ(
		loadWorkConfig(root, shippedHuman()),
		std::vector<std::string>{
			"[arbitration] arbitration: 2 files; one file declares the ladder and the bonuses (more-rungs.xml, priority-tuning.xml)"
		}
	);
	std::filesystem::remove_all(root);
}
