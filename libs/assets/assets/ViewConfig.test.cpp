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
#include <limits>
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
	EXPECT_FLOAT_EQ(config.outlineMinimumPixels, 1.0F);
	EXPECT_FLOAT_EQ(config.outlineHeldFromPixelsPerMeter, 24.0F);
	EXPECT_FLOAT_EQ(config.depthStripMergeMeters, 0.02F);
	EXPECT_EQ(
		config.walls, (WallViewConfig{
						  .shortLift = 0.08F,
						  .taperFraction = 0.2F,
						  .heightStepMeters = 0.05F,
						  .faceMinimumPixels = 1.0F,
						  .capMinimumPixels = 1.0F,
						  .notchMinimumPixels = 1.0F,
						  .lineOutlineMix = 0.60F,
						  .strokeWallFraction = 0.11F,
						  .detailLevels = {2.0F, 4.0F, 8.0F, 16.0F, 24.0F, 48.0F, 96.0F, 160.0F},
						  .highlightWidthFraction = 0.25F,
						  .highlightInsetFraction = 0.3F,
						  .highlightLighten = 0.18F,
					  })
	);
	EXPECT_FLOAT_EQ(config.night.color.r, 10.0F / 255.0F);
	EXPECT_FLOAT_EQ(config.night.color.b, 48.0F / 255.0F);
	EXPECT_FLOAT_EQ(config.night.darkestOpacity, 0.6F);
	EXPECT_FLOAT_EQ(config.night.nightElevationDegrees, -12.0F);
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
	const std::string kLevelsRule =
		"<walls> detailLevels must be 1 to 8 pixels-a-meter densities above 0, strictly ascending, comma separated";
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
		{" minimumPixels=\"1\"", " minimumPixels=\"0.5\"", "<partOutline> minimumPixels must be from 1 to 16, got \"0.5\""},
		{" minimumPixels=\"1\"", "", "<partOutline> minimumPixels is missing"},
		{"heldFromPixelsPerMeter=\"24\"", "heldFromPixelsPerMeter=\"-1\"", "<partOutline> heldFromPixelsPerMeter must be from 0 to 1000, got \"-1\""},
		{"shortLift=\"0.08\"", "shortLift=\"0\"", "<walls> shortLift must be above 0 and at most heightRatio, got \"0\""},
		{"shortLift=\"0.08\"", "shortLift=\"0.4\"", "<walls> shortLift must be above 0 and at most heightRatio, got \"0.4\""},
		{"taperFraction=\"0.2\"", "taperFraction=\"0.6\"", "<walls> taperFraction must be above 0 and at most 0.45, got \"0.6\""},
		{"taperFraction=\"0.2\"", "taperFraction=\"0\"", "<walls> taperFraction must be above 0 and at most 0.45, got \"0\""},
		{"heightStepMeters=\"0.05\"", "heightStepMeters=\"0.005\"", "<walls> heightStepMeters must be from 0.01 to 1, got \"0.005\""},
		{"heightStepMeters=\"0.05\"", "heightStepMeters=\"1.5\"", "<walls> heightStepMeters must be from 0.01 to 1, got \"1.5\""},
		{"heightStepMeters=\"0.05\"", "", "<walls> heightStepMeters is missing"},
		{"faceMinimumPixels=\"1\"", "faceMinimumPixels=\"0.5\"", "<walls> faceMinimumPixels must be from 1 to 16, got \"0.5\""},
		{"capMinimumPixels=\"1\"", "capMinimumPixels=\"17\"", "<walls> capMinimumPixels must be from 1 to 16, got \"17\""},
		{"notchMinimumPixels=\"1\"", "notchMinimumPixels=\"0.5\"", "<walls> notchMinimumPixels must be from 1 to 16, got \"0.5\""},
		{"notchMinimumPixels=\"1\"", "notchMinimumPixels=\"17\"", "<walls> notchMinimumPixels must be from 1 to 16, got \"17\""},
		{"lineOutlineMix=\"0.60\"", "lineOutlineMix=\"1.2\"", "<walls> lineOutlineMix must be from 0 to 1, got \"1.2\""},
		{"strokeWallFraction=\"0.11\"", "strokeWallFraction=\"0\"", "<walls> strokeWallFraction must be above 0 and at most 0.5, got \"0\""},
		{"detailLevels=\"2, 4, 8, 16, 24, 48, 96, 160\"", "", "<walls> detailLevels is missing"},
		{"detailLevels=\"2, 4, 8, 16, 24, 48, 96, 160\"", "detailLevels=\"\"", kLevelsRule + ", got \"\""},
		{"detailLevels=\"2, 4, 8, 16, 24, 48, 96, 160\"", "detailLevels=\"0, 24\"", kLevelsRule + ", got \"0, 24\""},
		{"detailLevels=\"2, 4, 8, 16, 24, 48, 96, 160\"", "detailLevels=\"24, 24\"", kLevelsRule + ", got \"24, 24\""},
		{"detailLevels=\"2, 4, 8, 16, 24, 48, 96, 160\"", "detailLevels=\"24, 16\"", kLevelsRule + ", got \"24, 16\""},
		{"detailLevels=\"2, 4, 8, 16, 24, 48, 96, 160\"", "detailLevels=\"1, 2, 4, 8, 16, 24, 48, 96, 160\"", kLevelsRule + ", got \"1, 2, 4, 8, 16, 24, 48, 96, 160\""},
		{"detailLevels=\"2, 4, 8, 16, 24, 48, 96, 160\"", "detailLevels=\"8, near, 48\"", kLevelsRule + ", got \"8, near, 48\""},
		{"widthFraction=\"0.25\"", "widthFraction=\"0\"", "<wallHighlight> widthFraction must be above 0, with insetFraction + widthFraction / 2 at most 0.5, got \"0\""},
		{"insetFraction=\"0.3\"", "insetFraction=\"0.4\"", "<wallHighlight> insetFraction must be above 0, with insetFraction + widthFraction / 2 at most 0.5, got \"0.4\""},
		{"lighten=\"0.18\"", "lighten=\"1.5\"", "<wallHighlight> lighten must be from 0 to 1, got \"1.5\""},
		{"<wallHighlight widthFraction=\"0.25\" insetFraction=\"0.3\" lighten=\"0.18\"/>", "", "wallHighlight"},
		{"boardMinimumPixels=\"4\"", "boardMinimumPixels=\"1\"",
		 "<floors> boardMinimumPixels must be at least twice partOutline minimumPixels and at most 32, got \"1\""},
		{"boardMinimumPixels=\"4\"", "boardMinimumPixels=\"33\"",
		 "<floors> boardMinimumPixels must be at least twice partOutline minimumPixels and at most 32, got \"33\""},
		{"color=\"#0A1430\"", "color=\"navy\"", "<night> color must be a colour, #RRGGBB"},
		{"darkestOpacity=\"0.6\"", "darkestOpacity=\"0.95\"", "<night> darkestOpacity must be from 0 to 0.9, got \"0.95\""},
		{"darkestOpacity=\"0.6\"", "", "<night> darkestOpacity is missing"},
		{"nightElevationDegrees=\"-12\"", "nightElevationDegrees=\"0\"", "<night> nightElevationDegrees must be from -18 to below 0, got \"0\""},
		{"nightElevationDegrees=\"-12\"", "nightElevationDegrees=\"-20\"", "<night> nightElevationDegrees must be from -18 to below 0, got \"-20\""},
		{"<night color=\"#0A1430\" darkestOpacity=\"0.6\" nightElevationDegrees=\"-12\"/>", "", "<night> darkestOpacity is missing"},
	};
	for (const auto& [from, to, expected] : rows) {
		const std::string problems = problemsWith(from, to);
		EXPECT_NE(problems.find(expected), std::string::npos) << expected << "\n" << problems;
	}
	EXPECT_EQ(GameViewConfig::Get().revision(), revision) << "none of them ran";
}

// Rotatable-placed-items 6.5: the one rule a wall, a placed part, and a figure take a line's drawn width from. A line
// is never narrower than minimumPixels at a level that holds it; a part's and a figure's are held from
// heldFromPixelsPerMeter up and as wide as written under it; and a part's outline reaches past its footprint by half
// the widest its def's levels draw.
TEST(ViewConfigTest, OneRuleGivesALineItsLeastWidth) {
	ASSERT_TRUE(loadTestViewConfig());
	const ViewConfig& config = GameViewConfig::Get().config();
	EXPECT_FLOAT_EQ(config.lineMinimumMeters(24.0F), 1.0F / 24.0F);
	EXPECT_FLOAT_EQ(config.heldWidthMeters(0.03F, 24.0F), 1.0F / 24.0F) << "0.72 px by its key, held at one";
	EXPECT_FLOAT_EQ(config.heldWidthMeters(0.03F, 48.0F), 0.03F) << "1.44 px, over the least";
	EXPECT_FLOAT_EQ(config.heldWidthMeters(0.03F, 8.0F), 0.125F) << "a wall caps this itself";

	EXPECT_TRUE(config.holdsLines(24.0F));
	EXPECT_TRUE(config.holdsLines(160.0F));
	EXPECT_FALSE(config.holdsLines(16.0F));
	EXPECT_FLOAT_EQ(config.lineWidthMeters(0.03F, 24.0F), 1.0F / 24.0F);
	EXPECT_FLOAT_EQ(config.lineWidthMeters(0.025F, 24.0F), 1.0F / 24.0F) << "the top stroke too";
	EXPECT_FLOAT_EQ(config.lineWidthMeters(0.03F, 48.0F), 0.03F);
	EXPECT_FLOAT_EQ(config.lineWidthMeters(0.03F, 8.0F), 0.03F) << "as written under the holding levels";
	EXPECT_FLOAT_EQ(config.lineWidthMeters(0.03F, std::numeric_limits<float>::infinity()), 0.03F) << "a def with no levels";

	EXPECT_FLOAT_EQ(config.outlineReachMeters({}), 0.015F);
	EXPECT_FLOAT_EQ(config.outlineReachMeters(std::vector<float>{8.0F, 24.0F, 48.0F}), 0.5F / 24.0F) << "the 24 level's is the widest";
	EXPECT_FLOAT_EQ(config.outlineReachMeters(std::vector<float>{8.0F, 60.0F}), 0.015F) << "no level holds a wider line";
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
	// The least a line draws and where it holds widen a placed part's outline, which its strips are cut round.
	const ViewConfigReload least = reloadWith(viewXmlWith(" minimumPixels=\"1\"", " minimumPixels=\"2\""));
	EXPECT_TRUE(refusedFor(least, "partOutline minimumPixels changes only at an asset load, since it moves where depth strips are cut"))
		<< ::testing::PrintToString(least.refusals);
	const ViewConfigReload heldFrom = reloadWith(viewXmlWith("heldFromPixelsPerMeter=\"24\"", "heldFromPixelsPerMeter=\"48\""));
	EXPECT_TRUE(refusedFor(heldFrom, "partOutline heldFromPixelsPerMeter changes only at an asset load, since it moves where depth strips are cut"))
		<< ::testing::PrintToString(heldFrom.refusals);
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

	// Every wall key is taken live.
	std::string wallText = viewXmlWith("taperFraction=\"0.2\"", "taperFraction=\"0.3\"");
	wallText.replace(wallText.find("heightStepMeters=\"0.05\""), 23, "heightStepMeters=\"0.10\"");
	wallText.replace(wallText.find("lighten=\"0.18\""), 14, "lighten=\"0.25\"");
	wallText.replace(wallText.find("lineOutlineMix=\"0.60\""), 21, "lineOutlineMix=\"0.50\"");
	wallText.replace(wallText.find("strokeWallFraction=\"0.11\""), 25, "strokeWallFraction=\"0.20\"");
	const ViewConfigReload walls = reloadWith(wallText);
	EXPECT_TRUE(walls.refusals.empty()) << ::testing::PrintToString(walls.refusals);
	EXPECT_EQ(walls.changed, (std::vector<std::string>{"faceTone referenceAzimuthDegrees", "faceTone anchor", "walls taperFraction", "walls heightStepMeters", "walls lineOutlineMix", "walls strokeWallFraction", "wallHighlight lighten"}));
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().walls.taperFraction, 0.3F);

	// The night is taken live too.
	std::string nightText = wallText;
	nightText.replace(nightText.find("darkestOpacity=\"0.6\""), 20, "darkestOpacity=\"0.5\"");
	nightText.replace(nightText.find("nightElevationDegrees=\"-12\""), 27, "nightElevationDegrees=\"-10\"");
	nightText.replace(nightText.find("#0A1430"), 7, "#102040");
	const ViewConfigReload night = reloadWith(nightText);
	EXPECT_TRUE(night.refusals.empty()) << ::testing::PrintToString(night.refusals);
	EXPECT_EQ(night.changed, (std::vector<std::string>{"night color", "night darkestOpacity", "night nightElevationDegrees"}));
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().night.darkestOpacity, 0.5F);
	EXPECT_FLOAT_EQ(GameViewConfig::Get().config().night.nightElevationDegrees, -10.0F);
	ASSERT_TRUE(loadTestViewConfig());
}
