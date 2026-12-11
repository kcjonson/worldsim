// Tests for the view config (assets/config/rendering/view.xml, rotatable-placed-items.md sections 10 and 18): the
// shipped file loads, and a missing file, a missing key, an out-of-range value, and a malformed colour each land in the
// registry's validation report naming what is wrong, the running config kept; a running game's reload refuses a bad
// file the same way.

#include "assets/AssetBootstrap.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/ViewConfig.h"

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <vector>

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
	EXPECT_FLOAT_EQ(config.toneReferenceAzimuthDegrees, 315.0F);
	EXPECT_EQ(
		config.toneAnchors, (std::vector<ToneAnchor>{
								{.bearingDegrees = 90.0F, .tone = 0.44F},
								{.bearingDegrees = 135.0F, .tone = 0.44F},
								{.bearingDegrees = 180.0F, .tone = 0.56F},
								{.bearingDegrees = 270.0F, .tone = 0.88F},
							})
	);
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
	// Each row: the text replaced, its replacement, and what the problem must say.
	const std::vector<std::array<std::string, 3>> rows = {
		{"<depthStripRiseMeters>0.1</depthStripRiseMeters>", "", "depthStripRiseMeters is missing"},
		{"azimuthDegrees=\"315\"", "azimuthDegrees=\"361\"", "<light> azimuthDegrees must be from 0 to 360, got \"361\""},
		{"<heightRatio>0.35</heightRatio>", "<heightRatio>0</heightRatio>", "heightRatio must be above 0"},
		{"topColor=\"#33241A\"", "topColor=\"brown\"", "topColor must be a colour, #RRGGBB"},
		{"referenceAzimuthDegrees=\"315\"", "referenceAzimuthDegrees=\"-1\"", "<faceTone> referenceAzimuthDegrees must be from 0 to 360, got \"-1\""},
		{"<anchor bearingDegrees=\"90\" tone=\"0.44\"/>\n    <anchor bearingDegrees=\"135\" tone=\"0.44\"/>\n    <anchor bearingDegrees=\"180\" tone=\"0.56\"/>", "",
		 "<faceTone> must have 2 to 16 <anchor> elements, has 1"},
		{"bearingDegrees=\"135\"", "bearingDegrees=\"80\"", "<faceTone> anchor 2 bearingDegrees must be above the anchor before it, got \"80\""},
		{"tone=\"0.88\"", "tone=\"1.2\"", "<faceTone> anchor 4 tone must be from 0 to 1, got \"1.2\""},
	};
	for (const auto& [from, to, expected] : rows) {
		const std::string problems = problemsWith(from, to);
		EXPECT_NE(problems.find(expected), std::string::npos) << expected << "\n" << problems;
	}
	EXPECT_EQ(GameViewConfig::Get().revision(), revision) << "none of them ran";
}

// A running game's reload (rotatable-placed-items 10): a malformed file, or one changing a key a running game takes only
// at an asset load, is refused with the reason, the running config untouched; a file the same as the running config
// changes nothing; and a tone change runs, naming the keys.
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

	const ViewConfigReload malformed = reloadWith(viewXmlWith("tone=\"0.56\"", "tone=\"dim\""));
	EXPECT_TRUE(refusedFor(malformed, "<faceTone> anchor 3 tone must be a number")) << ::testing::PrintToString(malformed.refusals);
	const ViewConfigReload loadOnly = reloadWith(viewXmlWith("<depthStripWidthMeters>0.25", "<depthStripWidthMeters>0.3"));
	EXPECT_TRUE(refusedFor(loadOnly, "depthStripWidthMeters changes only at an asset load, since it moves where depth strips are cut; restart the game"))
		<< ::testing::PrintToString(loadOnly.refusals);
	const ViewConfigReload drawings = reloadWith(viewXmlWith("curveToleranceMeters=\"0.002\"", "curveToleranceMeters=\"0.003\""));
	EXPECT_TRUE(refusedFor(drawings, "curveToleranceMeters changes only at an asset load, since it acts as definitions load"))
		<< ::testing::PrintToString(drawings.refusals);
	EXPECT_EQ(reloadWith("<WorldView>").refusals.size(), 1U) << "not readable XML";
	EXPECT_TRUE(refusedFor(reloadWith(viewXmlWith("<heightRatio>0.35", "<heightRatio>35")), "heightRatio must be above 0 and at most 2"));
	// A misspelt attribute or element is named, not passed over.
	EXPECT_TRUE(refusedFor(reloadWith(viewXmlWith("tone=\"0.56\"", "tone=\"0.56\" tones=\"0.3\"")), "<faceTone> <anchor>: unknown attribute 'tones'"));
	EXPECT_TRUE(refusedFor(
		reloadWith(viewXmlWith("<light azimuthDegrees=\"315\"/>", "<light azimuthDegrees=\"315\" elevationDegrees=\"40\"/>")),
		"<light>: unknown attribute 'elevationDegrees'"
	));
	EXPECT_TRUE(refusedFor(reloadWith(viewXmlWith("<heightRatio>", "<heightRatios>1</heightRatios><heightRatio>")), "unknown element <heightRatios>"));
	// A tone change beside a refused key: nothing of it runs.
	std::string mixedText = viewXmlWith("<depthStripWidthMeters>0.25", "<depthStripWidthMeters>0.3");
	mixedText.replace(mixedText.find("tone=\"0.56\""), 11, "tone=\"0.50\"");
	const ViewConfigReload mixed = reloadWith(mixedText);
	EXPECT_EQ(mixed.refusals.size(), 1U) << ::testing::PrintToString(mixed.refusals);
	EXPECT_TRUE(mixed.changed.empty());
	EXPECT_EQ(GameViewConfig::Get().revision(), revision);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().toneAnchors[2].tone, 0.56F);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().depthStripWidthMeters, 0.25F);

	const ViewConfigReload same = reloadWith(kTestViewXml);
	EXPECT_TRUE(same.refusals.empty());
	EXPECT_TRUE(same.changed.empty());
	EXPECT_EQ(GameViewConfig::Get().revision(), revision);

	std::string tonedText = viewXmlWith("tone=\"0.56\"", "tone=\"0.50\"");
	tonedText.replace(tonedText.find("referenceAzimuthDegrees=\"315\""), 29, "referenceAzimuthDegrees=\"300\"");
	const ViewConfigReload toned = reloadWith(tonedText);
	EXPECT_TRUE(toned.refusals.empty());
	EXPECT_EQ(toned.changed, (std::vector<std::string>{"faceTone referenceAzimuthDegrees", "faceTone anchor"}));
	EXPECT_NE(GameViewConfig::Get().revision(), revision);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().toneAnchors[2].tone, 0.50F);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().toneReferenceAzimuthDegrees, 300.0F);
	ASSERT_TRUE(loadTestViewConfig());
}
