// Tests for the view config (assets/config/rendering/view.xml, rotatable-placed-items.md sections 10 and 18): the
// shipped file loads, and a missing file, a missing key, an out-of-range value, and a malformed colour each land in the
// registry's validation report naming what is wrong, the running config kept; a running game's reload refuses a bad
// file the same way.

#include "assets/AssetBootstrap.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/ViewConfig.h"

#include <gtest/gtest.h>

#include <string>

using namespace assets;

namespace {

	// Loads the asset system from an empty definitions folder with `config` as the config root, and returns the
	// report's view problems joined.
	std::string viewProblems(const std::filesystem::path& config) {
		const TempAssetFolder definitions;
		loadAssetSystem({.definitions = definitions.root.string(), .sharedScripts = "", .recipes = "", .config = config.string()}, false, assets::AssetChecks::Game);
		std::string joined;
		for (const ValidationIssue& issue : AssetRegistry::Get().getValidationReport().issues) {
			if (issue.field == "view" && issue.severity == Severity::Error) {
				joined += issue.message + "\n";
			}
		}
		AssetRegistry::Get().clearDefinitions();
		return joined;
	}

	// kTestViewXml with `from` replaced by `to`.
	std::string viewXmlWith(const std::string& from, const std::string& to) {
		std::string text = kTestViewXml;
		const size_t at = text.find(from);
		EXPECT_NE(at, std::string::npos) << from;
		return text.replace(at, from.size(), to);
	}

} // namespace

TEST(ViewConfigTest, TheShippedFileLoadsWithoutProblems) {
	EXPECT_EQ(viewProblems(shippedConfigFolder()), "");
	EXPECT_TRUE(GameViewConfig::Get().loaded());
	EXPECT_GT(GameViewConfig::Get().config().heightRatio, 0.0F);
}

TEST(ViewConfigTest, ATestFileLoadsItsValues) {
	ASSERT_TRUE(loadTestViewConfig());
	const ViewConfig& config = GameViewConfig::Get().config();
	EXPECT_FLOAT_EQ(config.heightRatio, 0.35F);
	EXPECT_FLOAT_EQ(config.lightAzimuthDegrees, 315.0F);
	EXPECT_FLOAT_EQ(config.outlineTopColor.a, 0.8F);
	EXPECT_FLOAT_EQ(config.outlineHalfWidthMeters(), 0.015F);
	EXPECT_FLOAT_EQ(config.depthStripMergeMeters, 0.02F);
}

// A load's file that can't be read is reported, and the config running before it stays (the asset manager's Reload).
TEST(ViewConfigTest, AMissingFileIsReportedAndTheRunningConfigStays) {
	ASSERT_TRUE(loadTestViewConfig());
	const uint64_t		  revision = GameViewConfig::Get().revision();
	const TempAssetFolder empty;
	const std::string	  problems = viewProblems(empty.root);
	EXPECT_NE(problems.find("rendering/view.xml: not readable XML"), std::string::npos) << problems;
	EXPECT_TRUE(GameViewConfig::Get().loaded());
	EXPECT_EQ(GameViewConfig::Get().revision(), revision);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().heightRatio, 0.35F);
}

TEST(ViewConfigTest, AMissingKeyAnOutOfRangeValueAndAMalformedColourAreEachReportedByName) {
	ASSERT_TRUE(loadTestViewConfig());
	const uint64_t revision = GameViewConfig::Get().revision();
	const auto	   problemsWith = [](const std::string& from, const std::string& to) {
		const TempAssetFolder config;
		config.write(kViewConfigFile, viewXmlWith(from, to));
		return viewProblems(config.root);
	};
	const std::string missing = problemsWith("<depthStripRiseMeters>0.1</depthStripRiseMeters>", "");
	EXPECT_NE(missing.find("depthStripRiseMeters is missing"), std::string::npos) << missing;
	const std::string outOfRange = problemsWith("elevationDegrees=\"40\"", "elevationDegrees=\"95\"");
	EXPECT_NE(outOfRange.find("elevationDegrees must be from 0 to 90, got \"95\""), std::string::npos) << outOfRange;
	const std::string notPositive = problemsWith("<heightRatio>0.35</heightRatio>", "<heightRatio>0</heightRatio>");
	EXPECT_NE(notPositive.find("heightRatio must be above 0"), std::string::npos) << notPositive;
	const std::string colour = problemsWith("topColor=\"#33241A\"", "topColor=\"brown\"");
	EXPECT_NE(colour.find("topColor must be a colour, #RRGGBB"), std::string::npos) << colour;
	EXPECT_EQ(GameViewConfig::Get().revision(), revision) << "none of them ran";
}

// A running game's reload (rotatable-placed-items 10): a malformed file, or one changing a key a running game takes only
// at an asset load, is refused with the reason, the running config untouched; a file the same as the running config
// changes nothing; and a shading change runs, naming the keys.
TEST(ViewConfigTest, AReloadRefusesABadFileAndKeepsTheRunningConfig) {
	ASSERT_TRUE(loadTestViewConfig());
	const uint64_t revision = GameViewConfig::Get().revision();
	const auto	   reloadWith = [](const std::string& text) {
		  const TempAssetFolder config;
		  config.write(kViewConfigFile, text);
		  return reloadViewConfig("restart the game to take it", config.root);
	};
	const auto refusedFor = [](const ViewConfigReload& reload, const std::string& part) {
		return reload.refusals.size() == 1U && reload.refusals.front().find(part) != std::string::npos;
	};

	const ViewConfigReload malformed = reloadWith(viewXmlWith("ambient=\"0.66\"", "ambient=\"dim\""));
	EXPECT_TRUE(refusedFor(malformed, "ambient")) << ::testing::PrintToString(malformed.refusals);
	const ViewConfigReload loadOnly = reloadWith(viewXmlWith("<depthStripWidthMeters>0.25", "<depthStripWidthMeters>0.3"));
	EXPECT_TRUE(refusedFor(loadOnly, "depthStripWidthMeters changes only at an asset load, since it moves where depth strips are cut; restart the game"))
		<< ::testing::PrintToString(loadOnly.refusals);
	const ViewConfigReload drawings = reloadWith(viewXmlWith("curveToleranceMeters=\"0.002\"", "curveToleranceMeters=\"0.003\""));
	EXPECT_TRUE(refusedFor(drawings, "curveToleranceMeters changes only at an asset load, since it acts as definitions load"))
		<< ::testing::PrintToString(drawings.refusals);
	EXPECT_EQ(reloadWith("<WorldView>").refusals.size(), 1U) << "not readable XML";
	EXPECT_TRUE(refusedFor(reloadWith(viewXmlWith("<heightRatio>0.35", "<heightRatio>35")), "heightRatio must be above 0 and at most 2"));
	// A misspelt attribute or element is named, not passed over.
	EXPECT_TRUE(refusedFor(reloadWith(viewXmlWith("ambient=\"0.66\"", "ambient=\"0.66\" ambiant=\"0.3\"")), "<sideShading>: unknown attribute 'ambiant'"));
	EXPECT_TRUE(refusedFor(reloadWith(viewXmlWith("<heightRatio>", "<heightRatios>1</heightRatios><heightRatio>")), "unknown element <heightRatios>"));
	// A shading change beside a refused key: nothing of it runs.
	const ViewConfigReload mixed =
		reloadWith(viewXmlWith("<depthStripWidthMeters>0.25", "<depthStripWidthMeters>0.3").replace(std::string(kTestViewXml).find("diffuse=\"0.6\""), 13, "diffuse=\"0.5\""));
	EXPECT_EQ(mixed.refusals.size(), 1U) << ::testing::PrintToString(mixed.refusals);
	EXPECT_TRUE(mixed.changed.empty());
	EXPECT_EQ(GameViewConfig::Get().revision(), revision);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().ambient, 0.66F);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().diffuse, 0.6F);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().depthStripWidthMeters, 0.25F);

	const ViewConfigReload same = reloadWith(kTestViewXml);
	EXPECT_TRUE(same.refusals.empty());
	EXPECT_TRUE(same.changed.empty());
	EXPECT_EQ(GameViewConfig::Get().revision(), revision);

	const ViewConfigReload shaded = reloadWith(viewXmlWith("diffuse=\"0.6\"", "diffuse=\"0.5\""));
	EXPECT_TRUE(shaded.refusals.empty());
	EXPECT_EQ(shaded.changed, std::vector<std::string>{"sideShading diffuse"});
	EXPECT_NE(GameViewConfig::Get().revision(), revision);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().diffuse, 0.5F);
	ASSERT_TRUE(loadTestViewConfig());
}
