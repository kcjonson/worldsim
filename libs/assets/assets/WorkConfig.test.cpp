// Unit tests for Work Configuration System
// Tests PriorityConfig (the arbitration file), ConfigValidator, and loadWorkConfig.

#include "assets/WorkConfig.h"
#include "assets/ConfigValidator.h"
#include "assets/ConstructionRegistry.h"
#include "assets/MemoryConfig.h"
#include "assets/MoodConfig.h"
#include "assets/PriorityConfig.h"
#include "assets/TerrainConfig.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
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

	// Writes content to a file of its own in this test's temp folder and returns its path.
	std::string writeTempFile(const std::string& content, const std::string& suffix) {
		const std::filesystem::path path = temporary.path() / ("file-" + std::to_string(filesWritten++) + suffix);
		std::ofstream(path) << content;
		return path.string();
	}

	/// Loads the temp file at `path` into `config`, naming it by its file name.
	template <typename Config>
	static bool loadTemp(Config& config, const std::string& path) {
		const std::filesystem::path file(path);
		return config.loadFromFile(file.parent_path(), file.filename());
	}

	static std::string fileNameOf(const std::string& path) { return std::filesystem::path(path).filename().string(); }

	test_support::TempFolder temporary{"work-config"};
	int						 filesWritten = 0;
};

// ============================================================================
// PriorityConfig Tests
// ============================================================================

TEST_F(WorkConfigTest, PriorityConfig_LoadValidXML) {
	std::string xml = R"(<?xml version="1.0"?>
<arbitration>
  <ladder><rung name="survival"/><rung name="critical_need"/><rung name="idle"/></ladder>
  <Bonuses>
    <DistanceFactor><factor>300</factor><scale>60</scale></DistanceFactor>
    <InProgress>
      <bonus>40</bonus>
    </InProgress>
    <StoragePriority><weight>300</weight></StoragePriority>
    <BelowMinimum><bonus>900</bonus><missing>150</missing></BelowMinimum><RefillAgainstWork><bonus>60</bonus><missing>465</missing><startsAt>0.25</startsAt></RefillAgainstWork><Stocking><withinMeters>50</withinMeters></Stocking><SameGoods><bonus>150</bonus></SameGoods><BoundGoods><bonus>1500</bonus></BoundGoods>
    <Waiting><bonusPerHour>10</bonusPerHour><maxBonus>200</maxBonus></Waiting>
    <AddedWalk><tripSaved>425</tripSaved><hurry>2</hurry></AddedWalk>
    <OwnContainer><weight>1000</weight></OwnContainer><MarkBonus><bonus>60</bonus></MarkBonus><DoorwayBonus><bonus>600</bonus></DoorwayBonus>
    <HarvestedLean><share>0.2</share></HarvestedLean>
    <WorkPriority><pointsPerStep>60</pointsPerStep><valuePerStep>100</valuePerStep><onLevel>5</onLevel><seekPerStep>8</seekPerStep></WorkPriority>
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
		return test_support::repoRoot() / "assets" / "config";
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

TEST_F(WorkConfigTest, LoadWorkConfig_ReportsWhatIsWrongInAConstructionFile) {
	const std::filesystem::path root = temporary.path() / "broken-construction";
	std::filesystem::copy(shippedConfigRoot(), root, std::filesystem::copy_options::recursive);
	std::ofstream(root / "construction" / "constraints.xml") << "<ConstructionConstraint/>";
	EXPECT_EQ(
		loadWorkConfig(root, shippedHuman()),
		std::vector<std::string>{"[construction] constraints.xml: the root element is not <ConstructionConstraints>"}
	);
}

// The look is told of beside the rest, and beside a materials.xml refused for its rates too.
TEST_F(WorkConfigTest, LoadWorkConfig_ReportsEveryConstructionFileTogether) {
	const std::filesystem::path root = temporary.path() / "all-broken-construction";
	std::filesystem::copy(shippedConfigRoot(), root, std::filesystem::copy_options::recursive);
	const auto drop = [&](const char* file, const std::string& element) {
		const std::filesystem::path path = root / "construction" / file;
		std::ifstream				shipped(path);
		std::string					xml((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
		shipped.close();
		const std::size_t found = xml.find(element);
		ASSERT_NE(found, std::string::npos) << element;
		std::ofstream(path) << xml.erase(found, element.size());
	};
	drop("materials.xml", "<hp>40.0</hp>");
	drop("materials.xml", "<boardWidthMeters>0.25</boardWidthMeters>");
	drop("rendering.xml", "<progressAlphaMax>0.9</progressAlphaMax>");
	std::ofstream(root / "construction" / "snapping.xml") << "<ConstructionSnap/>";
	const std::uint64_t floorRevision = ConstructionRegistry::Get().floorPatternRevision();
	EXPECT_EQ(
		loadWorkConfig(root, shippedHuman()),
		(std::vector<std::string>{
			"[construction] materials.xml: <Foundation> <Material name=\"Wood\"> hp is missing",
			"[construction] snapping.xml: the root element is not <ConstructionSnapping>",
			"[ConstructionMaterials] materials.xml: <Foundation> <Material name=\"Wood\"> <pattern> boardWidthMeters is missing",
			"[ConstructionRendering] rendering.xml: <Foundation> progressAlphaMax is missing",
		})
	);
	EXPECT_TRUE(ConstructionRegistry::Get().getAllMaterials().empty());
	EXPECT_FALSE(ConstructionRegistry::Get().renderingLoaded());
	EXPECT_EQ(ConstructionRegistry::Get().floorPatternRevision(), floorRevision + 1) << "loadWorkConfig's clear alone moves it";
}

namespace {
	/// What makes up a haul's score, at the shipped values.
	const std::string kHauling = "<BelowMinimum><bonus>900</bonus><missing>150</missing></BelowMinimum><RefillAgainstWork><bonus>60</bonus><missing>465</missing><startsAt>0.25</startsAt></RefillAgainstWork><Stocking><withinMeters>50</withinMeters></Stocking><SameGoods><bonus>150</bonus></SameGoods><BoundGoods><bonus>1500</bonus></BoundGoods>"
								 "<Waiting><bonusPerHour>10</bonusPerHour><maxBonus>200</maxBonus></Waiting>"
								 "<AddedWalk><tripSaved>425</tripSaved><hurry>2</hurry></AddedWalk>";

	/// Every bonus an <arbitration> file must give, at the shipped values.
	const std::string kBonuses = "<Bonuses><DistanceFactor><factor>300</factor><scale>60</scale></DistanceFactor>"
								 "<InProgress><bonus>50</bonus></InProgress><StoragePriority><weight>300</weight></StoragePriority>" +
								 kHauling + "<OwnContainer><weight>1000</weight></OwnContainer><MarkBonus><bonus>60</bonus></MarkBonus><DoorwayBonus><bonus>600</bonus></DoorwayBonus><HarvestedLean><share>0.2</share></HarvestedLean>"
		"<WorkPriority><pointsPerStep>60</pointsPerStep><valuePerStep>100</valuePerStep><onLevel>5</onLevel><seekPerStep>8</seekPerStep></WorkPriority></Bonuses>";

	std::string priorityTuningWith(const std::string& scale, const std::string& extra = "") {
		return "<arbitration><ladder><rung name=\"survival\"/></ladder>" + extra + "<Bonuses>" + "<DistanceFactor>" + scale +
			   "<factor>300</factor></DistanceFactor>" + "<InProgress><bonus>50</bonus></InProgress>" + kHauling +
			   "<StoragePriority><weight>300</weight></StoragePriority><OwnContainer><weight>1000</weight></OwnContainer><MarkBonus><bonus>60</bonus></MarkBonus><DoorwayBonus><bonus>600</bonus></DoorwayBonus><HarvestedLean><share>0.2</share></HarvestedLean>"
		"<WorkPriority><pointsPerStep>60</pointsPerStep><valuePerStep>100</valuePerStep><onLevel>5</onLevel><seekPerStep>8</seekPerStep></WorkPriority></Bonuses></arbitration>";
	}

	std::string moodWith(const std::string& easing) {
		return "<Mood>" + easing +
			   "<NeedPenalty comfortable=\"70\" warning=\"30\" penaltyAtWarning=\"0.3\"/>"
			   "<Bands quietGameHours=\"6\" edgeHold=\"2\"><Band name=\"Content\" from=\"0\"/></Bands></Mood>";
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
	EXPECT_FLOAT_EQ(config.getDistanceFactorConfig().scale, 60.0F);
	EXPECT_FLOAT_EQ(config.getDistanceFactorConfig().factor, 300.0F);
	EXPECT_EQ(config.getInProgressBonus(), 50);
	EXPECT_EQ(config.getStoragePriorityWeight(), 300);
	EXPECT_EQ(config.getOwnContainerWeight(), 1000);
	EXPECT_EQ(config.getMarkBonus(), 60);
	EXPECT_EQ(config.getDoorwayBonus(), 600);
	EXPECT_FLOAT_EQ(config.getHarvestedLean(), 0.2F);
	EXPECT_EQ(config.workValueAt(1), 900);
	EXPECT_EQ(config.workValueOn(), 500);
	EXPECT_EQ(config.workValueAt(9), 100);
	EXPECT_EQ(config.workLevelOf(860), 1);
	EXPECT_EQ(config.workLevelOf(0), 9);
	EXPECT_EQ(config.calculateWorkPriorityBonus(config.workValueOn()), 0.0F);
	EXPECT_EQ(config.calculateWorkPriorityBonus(config.workValueAt(4)), 60.0F);
	EXPECT_EQ(config.calculateWorkPriorityBonus(config.workValueAt(9)), -240.0F);
	EXPECT_EQ(config.calculateSeekShift(config.workValueOn()), 0.0F);
	EXPECT_EQ(config.calculateSeekShift(config.workValueAt(1)), 32.0F);
	EXPECT_EQ(config.calculateSeekShift(config.workValueAt(9)), -32.0F);
	EXPECT_EQ(config.getSameGoodsBonus(), 150);
	EXPECT_EQ(config.getBoundGoodsBonus(), 1500);
	EXPECT_NEAR(config.calculateMostAddedMeters(0.0F), 100.2F, 0.1F);
	EXPECT_TRUE(config.decisionRungProblems().empty());
	const DecisionRungs& rungs = config.decisionRungs();
	EXPECT_LT(rungs.criticalNeed, rungs.lowMood);
	EXPECT_LT(rungs.lowMood, rungs.playerOrder);
	EXPECT_LT(rungs.playerOrder, rungs.committedWork);
	EXPECT_LT(rungs.committedWork, rungs.ordinaryNeed);
	EXPECT_LT(rungs.ordinaryNeed, rungs.opportunisticWork);
	EXPECT_LT(rungs.opportunisticWork, rungs.idle);
	EXPECT_EQ(config.rungs()[config.decisionRungs().ordinaryNeed], "ordinary_need");
	EXPECT_EQ(config.rungs()[config.decisionRungs().committedWork], "committed_work");
	EXPECT_EQ(config.rungs()[config.decisionRungs().opportunisticWork], "opportunistic_work");
	EXPECT_EQ(config.rungs()[config.decisionRungs().idle], "idle");
	EXPECT_EQ(config.rungs()[config.decisionRungs().criticalNeed], "critical_need");
	EXPECT_EQ(config.rungs()[config.decisionRungs().lowMood], "low_mood");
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
	EXPECT_FLOAT_EQ(config.bandQuietGameHours(), 6.0F);
	EXPECT_FLOAT_EQ(config.bandEdgeHold(), 2.0F);
	EXPECT_EQ(config.bands()[2].toast, ToastLevel::Warn) << "Very low warns";
	EXPECT_EQ(config.bands()[3].toast, ToastLevel::Warn) << "Collapsing warns";
	// The design's roll curve, relief table, and affinity, with the plan's drift and the owner's slide of the curve and
	// baseline shifts.
	const MoodEpisodes& episodes = config.episodes();
	EXPECT_FLOAT_EQ(episodes.roll.below, 45.0F);
	EXPECT_FLOAT_EQ(episodes.roll.span, 40.0F);
	EXPECT_FLOAT_EQ(episodes.roll.exponent, 2.0F);
	EXPECT_FLOAT_EQ(episodes.roll.maxChance, 0.3F);
	EXPECT_FLOAT_EQ(episodes.shift.most, 10.0F);
	ASSERT_EQ(episodes.shift.attributes.size(), 1U);
	EXPECT_EQ(episodes.shift.attributes[0].attribute, "sanity");
	EXPECT_FLOAT_EQ(episodes.shift.attributes[0].at, 10.0F);
	EXPECT_FLOAT_EQ(episodes.shift.attributes[0].pointsPerLevel, -1.0F);
	ASSERT_EQ(episodes.shift.traits.size(), 1U);
	EXPECT_EQ(episodes.shift.traits[0].trait, "volatile");
	EXPECT_FLOAT_EQ(episodes.shift.traits[0].points, 5.0F);
	EXPECT_EQ(episodes.reliefEnds, "bottled_up");
	EXPECT_FLOAT_EQ(episodes.relief[0].mood, 0.0F);
	EXPECT_FLOAT_EQ(episodes.relief[1].mood, 3.0F);
	EXPECT_FLOAT_EQ(episodes.relief[1].gameHours, 6.0F);
	EXPECT_FLOAT_EQ(episodes.relief[2].mood, 8.0F);
	EXPECT_FLOAT_EQ(episodes.relief[2].gameHours, 12.0F);
	EXPECT_FLOAT_EQ(episodes.relief[3].mood, 15.0F);
	EXPECT_FLOAT_EQ(episodes.relief[3].gameHours, 24.0F);
	EXPECT_FLOAT_EQ(episodes.affinity.start, 1.0F);
	EXPECT_FLOAT_EQ(episodes.affinity.rise, 0.15F);
	EXPECT_FLOAT_EQ(episodes.affinity.most, 3.0F);
	EXPECT_FLOAT_EQ(episodes.affinity.driftPerGameHour, 0.002F);
	EXPECT_FLOAT_EQ(episodes.affinity.traitShift, 0.5F);
	EXPECT_FLOAT_EQ(episodes.affinity.baselineMost, 1.5F);
	EXPECT_FLOAT_EQ(episodes.affinity.tendencyAt, 2.0F);
	EXPECT_EQ(episodes.refusalText, "Needs a moment before taking orders");
}

TEST_F(WorkConfigTest, MoodConfig_EpisodeMistakesNameTheElementAndAttribute) {
	const auto problemsFor = [this](const std::string& episodes) {
		const std::string path = writeTempFile(
			"<Mood><Easing pointsPerGameHour=\"5\"/><NeedPenalty comfortable=\"70\" warning=\"30\" penaltyAtWarning=\"0.3\"/>"
			"<Bands quietGameHours=\"6\" edgeHold=\"2\"><Band name=\"Content\" from=\"0\"/></Bands>" +
				episodes + "</Mood>",
			".xml"
		);
		MoodConfig config;
		EXPECT_FALSE(loadTemp(config, path));
		std::vector<std::string> problems = config.problems();
		for (std::string& problem : problems) {
			problem.erase(0, fileNameOf(path).size() + 2);
		}
		return problems;
	};
	const std::string roll = "<Roll below=\"45\" span=\"40\" exponent=\"2\" maxChance=\"0.3\"/>";
	const std::string rest = "<Start withinGameHours=\"1\"/><Shift most=\"10\"/><Relief ends=\"bottled_up\"><Small mood=\"3\" gameHours=\"6\"/>"
							 "<Medium mood=\"8\" gameHours=\"12\"/><Large mood=\"15\" gameHours=\"24\"/></Relief>"
							 "<Affinity start=\"1\" rise=\"0.15\" most=\"3\" driftPerGameHour=\"0.002\" traitShift=\"0.5\" baselineMost=\"1.5\" tendencyAt=\"2\"/>"
							 "<Refusal text=\"Not now\"/>";
	EXPECT_EQ(problemsFor(""), std::vector<std::string>{"<Mood> has 0 <Episodes>; it takes exactly one"});
	EXPECT_EQ(problemsFor("<Episodes>" + rest + "</Episodes>"), std::vector<std::string>{"<Episodes> has 0 <Roll>; it takes exactly one"});
	EXPECT_EQ(
		problemsFor("<Episodes><Roll below=\"45\" span=\"0\" exponent=\"2\" maxChance=\"1.5\" odds=\"2\"/>" + rest + "</Episodes>"),
		(std::vector<std::string>{
			"<Roll>: unknown attribute 'odds'", "<Roll> span must be above 0, got \"0\"", "<Roll> maxChance must be at most 1, got \"1.5\""
		})
	);
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + rest + "<Moods/></Episodes>"), std::vector<std::string>{"<Episodes>: unknown element <Moods>"}
	);
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + "<Cooldown gameHours=\"4\"/>" + rest + "</Episodes>"),
		std::vector<std::string>{"<Episodes>: unknown element <Cooldown>"}
	) << "the cooldown is each behavior's own";
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + rest.substr(rest.find("<Shift")) + "</Episodes>"),
		std::vector<std::string>{"<Episodes> has 0 <Start>; it takes exactly one"}
	) << "the most a picked episode waits to start";
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + "<Start withinGameHours=\"0\"/>" + rest.substr(rest.find("<Shift")) + "</Episodes>"),
		std::vector<std::string>{"<Start> withinGameHours must be above 0, got \"0\""}
	) << "none would end every pick an action holds off";
	const auto replaced = [&rest](const std::string& from, const std::string& to) {
		std::string text = rest;
		text.replace(text.find(from), from.size(), to);
		return text;
	};
	EXPECT_EQ(
		problemsFor(
			"<Episodes>" + roll +
			replaced(
				"<Shift most=\"10\"/>",
				"<Shift most=\"10\"><Attribute name=\"sanity\" at=\"10\" pointsPerLevel=\"-1\"/><Attribute name=\"sanity\" at=\"10\" "
				"pointsPerLevel=\"-1\"/><Trait id=\"volatile\" points=\"5\"/><Trait id=\"volatile\" points=\"5\"/><Trait points=\"5\"/></Shift>"
			) +
			"</Episodes>"
		),
		(std::vector<std::string>{
			"<Shift> <Attribute name=\"sanity\"> is given twice", "<Shift> <Trait id=\"volatile\"> is given twice", "<Trait> id is missing"
		})
	) << "a shift row twice, and one naming nothing";
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + replaced("<Relief ends=\"bottled_up\">", "<Relief>") + "</Episodes>"),
		std::vector<std::string>{"<Relief> ends is missing"}
	);
	// A baseline lies between the start and the cap on the whole affinity.
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + replaced("baselineMost=\"1.5\"", "baselineMost=\"0.5\"") + "</Episodes>"),
		std::vector<std::string>{"<Affinity> baselineMost must be at least start, got \"0.5\""}
	);
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + replaced("baselineMost=\"1.5\"", "baselineMost=\"4\"") + "</Episodes>"),
		std::vector<std::string>{"<Affinity> most must be at least baselineMost, got \"3\""}
	);
	// A tendency is learned: above any baseline, and below the cap so an affinity can rise past it.
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + replaced("tendencyAt=\"2\"", "tendencyAt=\"1.5\"") + "</Episodes>"),
		std::vector<std::string>{"<Affinity> tendencyAt must be above baselineMost, got \"1.5\""}
	);
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + replaced("tendencyAt=\"2\"", "tendencyAt=\"3.5\"") + "</Episodes>"),
		std::vector<std::string>{"<Affinity> most must be above tendencyAt, got \"3\""}
	);
	EXPECT_EQ(
		problemsFor("<Episodes>" + roll + replaced("tendencyAt=\"2\"", "tendencyAt=\"3\"") + "</Episodes>"),
		std::vector<std::string>{"<Affinity> most must be above tendencyAt, got \"3\""}
	) << "a tendency at the cap itself";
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

	EXPECT_NE(errorsFor(priorityTuningWith("")).find("<DistanceFactor> scale is missing"), std::string::npos);
	for (const char* text : {"30abc", "abc", "", "nan"}) {
		const std::string joined = errorsFor(priorityTuningWith(std::string("<scale>") + text + "</scale>"));
		EXPECT_NE(joined.find(std::string("<DistanceFactor> scale must be a number, got \"") + text + "\""), std::string::npos)
			<< text << ": " << joined;
	}
	EXPECT_TRUE(loadTemp(PriorityConfig::Get(), writeTempFile(priorityTuningWith("<scale>0</scale>"), ".xml")));
	EXPECT_FALSE(ConfigValidator::validatePriorityConfig()) << "a scale of 0 divides by it";
	const std::string taskTiers =
		errorsFor(priorityTuningWith("<scale>60</scale>", "<TaskTiers><Task name=\"Craft\" tier=\"4\"/></TaskTiers>"));
	EXPECT_NE(taskTiers.find("<arbitration>: unknown element <TaskTiers>"), std::string::npos)
		<< "tiers come from the ladder, so a tier table is not read: " << taskTiers;
}

TEST_F(WorkConfigTest, PriorityConfig_ElementTextIsTrimmedAndALeadingPlusIsRead) {
	const std::string path = writeTempFile(
		"<arbitration><ladder><rung name=\"survival\"/></ladder><Bonuses><DistanceFactor><scale>\n  60\n</scale>"
		"<factor>+300</factor></DistanceFactor>"
		"<InProgress><bonus>-32768</bonus></InProgress><BelowMinimum><bonus>900</bonus><missing>150</missing></BelowMinimum>"
		"<RefillAgainstWork><bonus>60</bonus><missing>465</missing><startsAt>0.25</startsAt></RefillAgainstWork><Stocking><withinMeters>50</withinMeters></Stocking>"
		"<SameGoods><bonus> 150 </bonus></SameGoods><BoundGoods><bonus>1500</bonus></BoundGoods><Waiting><bonusPerHour>10</bonusPerHour><maxBonus>200</maxBonus></Waiting>"
		"<AddedWalk><tripSaved>425</tripSaved><hurry>2</hurry></AddedWalk>"
		"<StoragePriority><weight>32767</weight></StoragePriority><OwnContainer><weight>1000</weight></OwnContainer><MarkBonus><bonus>60</bonus></MarkBonus><DoorwayBonus><bonus>600</bonus></DoorwayBonus><HarvestedLean><share>0.2</share></HarvestedLean>"
		"<WorkPriority><pointsPerStep>60</pointsPerStep><valuePerStep>100</valuePerStep><onLevel>5</onLevel><seekPerStep>8</seekPerStep></WorkPriority></Bonuses></arbitration>",
		".xml"
	);
	ASSERT_TRUE(loadTemp(PriorityConfig::Get(), path));
	const PriorityConfig& config = PriorityConfig::Get();
	EXPECT_FLOAT_EQ(config.getDistanceFactorConfig().scale, 60.0F);
	EXPECT_FLOAT_EQ(config.getDistanceFactorConfig().factor, 300.0F);
	EXPECT_EQ(config.getSameGoodsBonus(), 150);
	EXPECT_EQ(config.getStoragePriorityWeight(), 32767);
	EXPECT_TRUE(config.problems().empty());
}

TEST_F(WorkConfigTest, PriorityConfig_NumbersInSixteenBitFieldsAreRangeChecked) {
	const std::string path = writeTempFile(
		"<arbitration><ladder><rung name=\"survival\"/></ladder><Bonuses><DistanceFactor><scale>\n  60\n</scale>"
		"<factor>+300</factor></DistanceFactor>"
		"<InProgress><bonus>40000</bonus></InProgress><BelowMinimum><bonus>900</bonus><missing>150</missing></BelowMinimum>"
		"<RefillAgainstWork><bonus>60</bonus><missing>465</missing><startsAt>0.25</startsAt></RefillAgainstWork><Stocking><withinMeters>50</withinMeters></Stocking>"
		"<SameGoods><bonus>150</bonus></SameGoods><BoundGoods><bonus>1500</bonus></BoundGoods><Waiting><bonusPerHour>10</bonusPerHour><maxBonus>-1</maxBonus></Waiting>"
		"<AddedWalk><tripSaved>425</tripSaved><hurry>2</hurry></AddedWalk>"
		"<StoragePriority><weight>32767</weight></StoragePriority><OwnContainer><weight>1000</weight></OwnContainer><MarkBonus><bonus>60</bonus></MarkBonus><DoorwayBonus><bonus>600</bonus></DoorwayBonus><HarvestedLean><share>0.2</share></HarvestedLean>"
		"<WorkPriority><pointsPerStep>60</pointsPerStep><valuePerStep>100</valuePerStep><onLevel>5</onLevel><seekPerStep>8</seekPerStep></WorkPriority></Bonuses></arbitration>",
		".xml"
	);
	EXPECT_FALSE(loadTemp(PriorityConfig::Get(), path));
	const PriorityConfig& config = PriorityConfig::Get();
	ASSERT_EQ(config.problems().size(), 2U);
	EXPECT_NE(config.problems()[0].find("<InProgress> bonus must be a whole number from -32768 to 32767, got \"40000\""), std::string::npos)
		<< config.problems()[0];
	EXPECT_NE(
		config.problems()[1].find("<Waiting> maxBonus must be a whole number from 0 to 32767, got \"-1\""), std::string::npos
	) << config.problems()[1];
}

TEST_F(WorkConfigTest, PriorityConfig_TheHarvestedLeanIsAShareBelowOne) {
	const auto loadWith = [this](const std::string& share) {
		std::string xml = priorityTuningWith("<scale>60</scale>");
		xml.replace(xml.find("<share>0.2") + 7, 3, share);
		return loadTemp(PriorityConfig::Get(), writeTempFile(xml, ".xml"));
	};
	for (const char* share : {"0", "0.99"}) {
		EXPECT_TRUE(loadWith(share)) << share;
	}
	for (const char* share : {"1", "-0.1"}) {
		EXPECT_FALSE(loadWith(share));
		ASSERT_EQ(PriorityConfig::Get().problems().size(), 1U) << share;
		EXPECT_NE(
			PriorityConfig::Get().problems()[0].find(std::string("<HarvestedLean> share must be from 0 to below 1, got \"") + share + "\""),
			std::string::npos
		) << PriorityConfig::Get().problems()[0];
	}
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
	const auto memoryWith = [](const std::string& recent, const std::string& inSight) {
		return "<Memory><RecentSighting gameMinutes=\"" + recent + "\"/><InSight gameMinutes=\"" + inSight + "\"/></Memory>";
	};
	for (const char* window : {"30", "0.5", "+30"}) {
		MemoryConfig config;
		ASSERT_TRUE(loadTemp(config, writeTempFile(memoryWith(window, "0.5"), ".xml")));
		ConfigValidator::clearErrors();
		EXPECT_TRUE(ConfigValidator::validateMemory(config)) << window;
	}

	for (const char* window : {"0", "-5"}) {
		MemoryConfig config;
		ASSERT_TRUE(loadTemp(config, writeTempFile(memoryWith(window, "0.5"), ".xml")));
		ConfigValidator::clearErrors();
		EXPECT_FALSE(ConfigValidator::validateMemory(config)) << window;
		EXPECT_EQ(ConfigValidator::getErrorCount(), 1);
	}

	// In sight now is a sighting recent enough to be company too.
	for (const char* inSight : {"0", "-1", "31"}) {
		MemoryConfig config;
		ASSERT_TRUE(loadTemp(config, writeTempFile(memoryWith("30", inSight), ".xml")));
		ConfigValidator::clearErrors();
		EXPECT_FALSE(ConfigValidator::validateMemory(config)) << inSight;
		EXPECT_EQ(ConfigValidator::getErrorCount(), 1);
	}

	const auto problemFor = [this](const std::string& sighting) {
		const std::string path = writeTempFile("<Memory>" + sighting + "<InSight gameMinutes=\"1\"/></Memory>", ".xml");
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

	const auto inSightProblemFor = [this](const std::string& inSight) {
		const std::string path = writeTempFile("<Memory><RecentSighting gameMinutes=\"30\"/>" + inSight + "</Memory>", ".xml");
		MemoryConfig	  config;
		EXPECT_FALSE(loadTemp(config, path)) << inSight;
		EXPECT_FALSE(config.loaded());
		return config.problems().size() == 1 ? config.problems().front().substr(fileNameOf(path).size()) : std::string("several problems");
	};
	EXPECT_EQ(inSightProblemFor(""), ": <InSight> gameMinutes is missing");
	EXPECT_EQ(inSightProblemFor("<InSight/>"), ": <InSight> gameMinutes is missing");
	for (const char* window : {"abc", "1abc", "", "nan"}) {
		EXPECT_EQ(
			inSightProblemFor(std::string("<InSight gameMinutes=\"") + window + "\"/>"),
			std::string(": <InSight> gameMinutes must be a number, got \"") + window + "\""
		);
	}
}

TEST_F(WorkConfigTest, ConfigValidator_WadingSpeedModifierMustBePositive) {
	const auto validFor = [this](const std::string& modifier) {
		TerrainConfig config;
		EXPECT_TRUE(loadTemp(
			config, writeTempFile("<Terrain><wadingSpeedModifier>" + modifier + "</wadingSpeedModifier></Terrain>", ".xml")
		)) << modifier;
		ConfigValidator::clearErrors();
		return ConfigValidator::validateTerrain(config);
	};
	EXPECT_TRUE(validFor("0.5"));
	EXPECT_FALSE(validFor("0"));
	EXPECT_FALSE(validFor("-0.5"));

	TerrainConfig config;
	EXPECT_FALSE(loadTemp(config, writeTempFile("<Terrain/>", ".xml"))) << "the wading pace is required";
}

TEST_F(WorkConfigTest, LoadWorkConfig_ShippedValuesArePinned) {
	ASSERT_TRUE(loadWorkConfig(shippedConfigRoot(), shippedHuman()).empty());

	EXPECT_EQ(MemoryConfig::Get().recentSightingGameMinutes(), 30.0F);
	EXPECT_EQ(TerrainConfig::Get().wadingSpeedModifier(), 0.5F);
	// Bumping is the low_mood rung's alone, so a mood episode bumps and nothing else does.
	const PriorityConfig& priorities = PriorityConfig::Get();
	for (uint8_t rung = 0; rung < priorities.rungs().size(); ++rung) {
		EXPECT_EQ(priorities.bumps(rung), rung == priorities.decisionRungs().lowMood) << priorities.rungs()[rung];
	}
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
		problemsFor("<ladder><rung name=\"survival\"/><rung name=\"idle\" bumps=\"yes\"/></ladder>"),
		std::vector<std::string>{"<ladder> rung 2 bumps must be true or false, got \"yes\""}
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
			rung("critical_need") + rung("survival") + rung("low_mood") + rung("player_order") + rung("urgent_need") + rung("own_unfinished_work") + rung("committed_work") +
			rung("ordinary_need") + rung("opportunistic_work") + rung("idle") + rung("after_idle")
		)
			.empty()
	) << "other rungs may sit anywhere among the decision's";
	const std::string order = "; the decision ranks options on critical_need, low_mood, player_order, urgent_need, own_unfinished_work, committed_work, "
							  "ordinary_need, opportunistic_work, and idle, in that order";
	EXPECT_EQ(
		problemsFor(
			rung("survival") + rung("critical_need") + rung("low_mood") + rung("player_order") + rung("urgent_need") + rung("own_unfinished_work") + rung("committed_work") + rung("ordinary_need") +
			rung("idle") + rung("opportunistic_work")
		),
		std::vector<std::string>{"<ladder> has \"idle\" above \"opportunistic_work\"" + order}
	);
	EXPECT_EQ(
		problemsFor(
			rung("survival") + rung("ordinary_need") + rung("critical_need") + rung("low_mood") + rung("player_order") + rung("urgent_need") + rung("own_unfinished_work") + rung("committed_work") +
			rung("opportunistic_work") + rung("idle")
		),
		std::vector<std::string>{"<ladder> has \"ordinary_need\" above \"committed_work\"" + order}
	) << "one error, naming the first two out of order";
	EXPECT_EQ(
		problemsFor(
			rung("survival") + rung("critical_need") + rung("low_mood") + rung("urgent_need") + rung("player_order") + rung("own_unfinished_work") + rung("committed_work") + rung("ordinary_need") +
			rung("opportunistic_work") + rung("idle")
		),
		std::vector<std::string>{"<ladder> has \"urgent_need\" above \"player_order\"" + order}
	) << "an order outranks an urgent need";
	EXPECT_EQ(
		problemsFor(
			rung("survival") + rung("critical_need") + rung("player_order") + rung("low_mood") + rung("urgent_need") + rung("own_unfinished_work") + rung("committed_work") + rung("ordinary_need") +
			rung("opportunistic_work") + rung("idle")
		),
		std::vector<std::string>{"<ladder> has \"player_order\" above \"low_mood\"" + order}
	) << "an episode outranks an order, since the player cannot order a colonist in one";
}

TEST_F(WorkConfigTest, PriorityConfig_EveryMetreCountsAndEachLessThanTheLast) {
	ASSERT_TRUE(loadTemp(PriorityConfig::Get(), writeTempFile(priorityTuningWith("<scale>60</scale>"), ".xml")));
	const PriorityConfig& config = PriorityConfig::Get();
	EXPECT_EQ(config.calculateDistanceFactor(0.0F), 0.0F);
	EXPECT_NEAR(config.calculateDistanceFactor(6.0F), -41.25F, 0.01F);
	EXPECT_NEAR(config.calculateDistanceFactor(15.0F), -96.58F, 0.01F);
	EXPECT_FLOAT_EQ(config.calculateDistanceFactor(60.0F), -300.0F);
	EXPECT_FLOAT_EQ(config.calculateDistanceFactor(180.0F), -600.0F);
	EXPECT_NEAR(config.calculateDistanceFactor(200.0F), -634.64F, 0.01F);
	EXPECT_NEAR(config.calculateDistanceFactor(500.0F), -966.72F, 0.01F);
	float last = 0.0F;
	float lastDrop = std::numeric_limits<float>::infinity();
	for (float meters = 10.0F; meters <= 2000.0F; meters += 10.0F) {
		const float factor = config.calculateDistanceFactor(meters);
		EXPECT_LT(factor, last) << meters;
		EXPECT_LT(last - factor, lastDrop) << meters;
		lastDrop = last - factor;
		last = factor;
	}
}

TEST_F(WorkConfigTest, PriorityConfig_AHaulGainsByWhatIsMissingAndByHowLongItHasWaited) {
	ASSERT_TRUE(loadTemp(PriorityConfig::Get(), writeTempFile(priorityTuningWith("<scale>60</scale>"), ".xml")));
	const PriorityConfig& config = PriorityConfig::Get();
	EXPECT_FLOAT_EQ(config.calculateBelowMinimumBonus(0.0F), 900.0F) << "work begun for a minimum others have since filled";
	EXPECT_FLOAT_EQ(config.calculateBelowMinimumBonus(0.05F), 907.5F);
	EXPECT_FLOAT_EQ(config.calculateBelowMinimumBonus(1.0F), 1050.0F);
	EXPECT_FLOAT_EQ(config.calculateRefillAgainstWork(0.25F), 176.25F);
	EXPECT_FLOAT_EQ(config.calculateRefillAgainstWork(1.0F), 525.0F);
	EXPECT_FLOAT_EQ(config.getStockingMeters(), 50.0F);
	EXPECT_FLOAT_EQ(config.calculateWaitingBonus(0.0), 0.0F);
	EXPECT_FLOAT_EQ(config.calculateWaitingBonus(2.5), 25.0F);
	EXPECT_FLOAT_EQ(config.calculateWaitingBonus(20.0), 200.0F);
	EXPECT_FLOAT_EQ(config.calculateWaitingBonus(1.0e9), 200.0F);
}

TEST_F(WorkConfigTest, PriorityConfig_AHaulerGoesLessFarForMoreTheMoreOfAMinimumHisLoadCovers) {
	const auto loadWith = [this](const std::string& hurry) {
		std::string		  xml = priorityTuningWith("<scale>60</scale>");
		const std::string shipped = "<hurry>2</hurry>";
		xml.replace(xml.find(shipped), shipped.size(), "<hurry>" + hurry + "</hurry>");
		return loadTemp(PriorityConfig::Get(), writeTempFile(xml, ".xml"));
	};
	const PriorityConfig& config = PriorityConfig::Get();
	ASSERT_TRUE(loadWith("2"));
	EXPECT_NEAR(config.calculateMostAddedMeters(0.1F), 76.0F, 0.1F);
	EXPECT_NEAR(config.calculateMostAddedMeters(1.0F), 23.2F, 0.1F);
	for (const float share : {0.0F, 0.1F, 0.5F, 1.0F}) {
		EXPECT_NEAR(config.calculateDistanceFactor(config.calculateMostAddedMeters(share)) * (1.0F + (2.0F * share)), -425.0F, 0.01F) << share;
	}
	ASSERT_TRUE(loadWith("0"));
	EXPECT_EQ(config.calculateMostAddedMeters(1.0F), config.calculateMostAddedMeters(0.0F));
	EXPECT_FALSE(loadWith("-1"));
	ASSERT_EQ(config.problems().size(), 1U);
	EXPECT_NE(config.problems()[0].find("<AddedWalk> hurry must be 0 or more, got \"-1\""), std::string::npos) << config.problems()[0];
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
