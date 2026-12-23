// Tests for ConstructionRegistry, its ConfigValidator extension,
// and the mm-quantization helpers.

#include "assets/ConstructionRegistry.h"
#include "assets/AssetRegistry.h"
#include "assets/ConfigValidator.h"

#include <gtest/gtest.h>
#include <pugixml.hpp>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <utility>

using namespace assets;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

namespace {

	std::filesystem::path constructionConfigFolder() {
		return test_support::repoRoot() / "assets" / "config" / "construction";
	}

} // namespace

// ---------------------------------------------------------------------------
// Test fixture
// ---------------------------------------------------------------------------

class ConstructionRegistryTest : public ::testing::Test {
  protected:
	void SetUp() override {
		ConstructionRegistry::Get().clear();
		ConfigValidator::clearErrors();
	}

	void TearDown() override {
		ConstructionRegistry::Get().clear();
		ConfigValidator::clearErrors();
	}

	std::string writeTempFile(const std::string& content, const std::string& suffix) {
		const std::filesystem::path path = temporary.path() / ("file-" + std::to_string(filesWritten++) + suffix);
		std::ofstream(path) << content;
		return path.string();
	}

	// Loads the real materials and constraints with `snappingXml` as snapping.xml.
	bool validateWithSnapping(const std::string& snappingXml) {
		ConstructionRegistry::Get().clear(); // a second materials load is all duplicates
		EXPECT_TRUE(ConstructionRegistry::Get().loadSnapping(writeTempFile(snappingXml, ".xml")));

		const std::filesystem::path folder = constructionConfigFolder();
		ConstructionRegistry::Get().loadMaterials((folder / "materials.xml").string());
		ConstructionRegistry::Get().loadConstraints((folder / "constraints.xml").string());
		return ConfigValidator::validateConstruction();
	}

	// True when some validation error's message mentions `text` (a config key, a bad token).
	static bool errorMentions(const std::string& text) {
		for (const ValidationError& error : ConfigValidator::getErrors()) {
			if (error.message.find(text) != std::string::npos) {
				return true;
			}
		}
		return false;
	}

	// Validation must fail with an error naming `key`; leaves the error list clean.
	void expectSnappingRejected(const std::string& element, const std::string& key) {
		const std::string xml = "<?xml version=\"1.0\"?>\n<ConstructionSnapping>" + element + "</ConstructionSnapping>";
		EXPECT_FALSE(validateWithSnapping(xml)) << key;
		EXPECT_TRUE(errorMentions(key)) << "no validation error names " << key;
		ConfigValidator::clearErrors();
	}

	// Loads the real files, then `element` inside the `section` block of rendering.xml, which must be refused with
	// the running look kept; validation must then name `key`.
	void expectLookRejected(const std::string& element, const std::string& key, const std::string& section = "Preview") {
		ConstructionRegistry::Get().clear();
		ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
		const std::uint64_t revision = ConstructionRegistry::Get().renderingRevision();
		const std::string	xml = "<?xml version=\"1.0\"?>\n<ConstructionRendering><" + section + ">" + element + "</" + section +
								">" + "</ConstructionRendering>";
		EXPECT_FALSE(ConstructionRegistry::Get().loadRendering(writeTempFile(xml, ".xml")).applied()) << key;
		EXPECT_EQ(ConstructionRegistry::Get().renderingRevision(), revision) << key;
		EXPECT_FALSE(ConfigValidator::validateConstruction()) << key;
		EXPECT_TRUE(errorMentions(key)) << "no validation error names " << key;
		ConfigValidator::clearErrors();
	}

	// The shipped Wood floor pattern's children, but for its palette.
	static constexpr const char* kWoodFloor =
		"<emitter>Floorboards</emitter><seed>1001</seed><jointColor>#7A5536FF</jointColor><boardWidthMeters>0.25</boardWidthMeters>"
		"<boardLengthMeters>1.8</boardLengthMeters><jointWidthMeters>0.01</jointWidthMeters><rowStaggerFraction>0.4</rowStaggerFraction>"
		"<rowJitterFraction>0.1</rowJitterFraction>";

	// A materials file of one Wood floor and one Wood wall, with the floor pattern's children, the floor palette's
	// colour, and the wall palette's (none when empty) as given.
	static std::string woodPatterns(const std::string& floorChildren, const std::string& floorColor = "#A8764BFF", const std::string& wallColor = "#C8915AFF") {
		const std::string wallPalette = wallColor.empty() ? std::string() : "<palette><color>" + wallColor + "</color></palette>";
		return "<?xml version=\"1.0\"?>\n<ConstructionMaterials><Foundation><Material name=\"Wood\"><pattern>" + floorChildren +
			   "<palette><color>" + floorColor + "</color></palette></pattern></Material></Foundation><Wall><Material name=\"Wood\"><pattern>" +
			   wallPalette + "</pattern></Material></Wall></ConstructionMaterials>";
	}

	// Loads the real files, then the pattern blocks of `xml`, which must be refused naming `key` with the running
	// patterns kept.
	void expectPatternRejected(const std::string& xml, const std::string& key) {
		ConstructionRegistry::Get().clear();
		ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
		const std::uint64_t		   revision = ConstructionRegistry::Get().renderingRevision();
		const assets::PatternsLoad load = ConstructionRegistry::Get().loadPatterns(writeTempFile(xml, ".xml"));
		EXPECT_FALSE(load.applied()) << key;
		bool named = false;
		for (const assets::ConfigParseError& problem : load.problems) {
			named = named || problem.message.find(key) != std::string::npos;
		}
		EXPECT_TRUE(named) << "no problem names " << key;
		EXPECT_EQ(ConstructionRegistry::Get().renderingRevision(), revision) << key;
		EXPECT_EQ(ConstructionRegistry::Get().getMaterial("Wood")->floorPattern.palette.front().r, 0xA8) << key;
	}

	// Loads the real files but for the door and window thickness presets, which are `thicknesses` (the
	// <Thickness> children) under an <Opening> with `defaultThickness`. It must be refused naming `key`.
	void expectOpeningThicknessRejected(const std::string& defaultThickness, const std::string& thicknesses, const std::string& key) {
		const std::filesystem::path folder = constructionConfigFolder();
		std::ifstream				shipped(folder / "materials.xml");
		std::string					xml((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
		const std::size_t			opening = xml.find("<Opening");
		const std::size_t			firstType = xml.find("<Type", opening);
		ASSERT_NE(opening, std::string::npos) << key;
		ASSERT_NE(firstType, std::string::npos) << key;
		xml.replace(opening, firstType - opening, "<Opening defaultThickness=\"" + defaultThickness + "\">" + thicknesses);

		ConstructionRegistry::Get().clear();
		ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(writeTempFile(xml, ".xml"))) << key;
		ConstructionRegistry::Get().loadConstraints((folder / "constraints.xml").string());
		ConstructionRegistry::Get().loadSnapping((folder / "snapping.xml").string());
		EXPECT_FALSE(ConfigValidator::validateConstruction()) << key;
		EXPECT_TRUE(errorMentions(key)) << "no validation error names " << key;
		ConfigValidator::clearErrors();
	}

	test_support::TempFolder temporary{"construction-registry"};
	int						 filesWritten = 0;
};

// ---------------------------------------------------------------------------
// Real-file load tests
// ---------------------------------------------------------------------------

TEST_F(ConstructionRegistryTest, Load_RealFiles_Succeeds) {
	std::string folder = constructionConfigFolder().string();
	ASSERT_TRUE(ConstructionRegistry::Get().load(folder)) << "Failed to load from: " << folder;

	EXPECT_TRUE(ConstructionRegistry::Get().materialsLoaded());
	EXPECT_TRUE(ConstructionRegistry::Get().constraintsLoaded());
	EXPECT_TRUE(ConstructionRegistry::Get().snappingLoaded());
	EXPECT_TRUE(ConstructionRegistry::Get().renderingLoaded());
}

// ---------------------------------------------------------------------------
// Rendering style
// ---------------------------------------------------------------------------

TEST_F(ConstructionRegistryTest, Rendering_RealFileValues) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	ASSERT_TRUE(ConstructionRegistry::Get().renderingLoaded());

	const auto& r = ConstructionRegistry::Get().rendering();
	EXPECT_FLOAT_EQ(r.foundation.progressAlphaMin, 0.4F);
	EXPECT_FLOAT_EQ(r.foundation.progressAlphaMax, 0.9F);
	EXPECT_FLOAT_EQ(r.blueprint.lineAlpha, 0.65F);
	EXPECT_FLOAT_EQ(r.blueprint.lineWidth, 1.5F);
	EXPECT_FLOAT_EQ(r.opening.jambWidth, 0.11F);
	EXPECT_FLOAT_EQ(r.opening.mullionSpacingMeters, 0.7F);
	EXPECT_FLOAT_EQ(r.roomShade.fillAlpha, 0.05F);
	EXPECT_FLOAT_EQ(r.preview.vertexRadiusPx, 4.0F);

	EXPECT_EQ(r.preview.guideLineStyle, GuideLineStyle::Dotted);
	EXPECT_FLOAT_EQ(r.preview.guideWidth, 1.5F);
	EXPECT_FLOAT_EQ(r.preview.guideDashPx, 1.0F);
	EXPECT_FLOAT_EQ(r.preview.guideGapPx, 4.5F);
	EXPECT_FLOAT_EQ(r.preview.guideOpacity, 0.6F);
	EXPECT_FLOAT_EQ(r.preview.markerOpacity, 0.9F);
	EXPECT_EQ(r.preview.guideColorMode, GuideColorMode::One);
	EXPECT_NEAR(r.preview.guideColor.r, 0x5F / 255.0F, 0.001F);
	EXPECT_NEAR(r.preview.guideColor.g, 0xB3 / 255.0F, 0.001F);
	EXPECT_NEAR(r.preview.guideColor.b, 0xC8 / 255.0F, 0.001F);
	EXPECT_FLOAT_EQ(r.preview.guideColor.a, 1.0F);
	EXPECT_NEAR(r.preview.guideColorShape.r, 0x8C / 255.0F, 0.001F);
	EXPECT_NEAR(r.preview.guideColorNearby.g, 0xAD / 255.0F, 0.001F);
	EXPECT_NEAR(r.preview.guideColorWorld.b, 0xA6 / 255.0F, 0.001F);
	EXPECT_NEAR(r.preview.guideColorLength.g, 0x9A / 255.0F, 0.001F);
	EXPECT_EQ(r.preview.guideDistanceDecimals, 2);
	EXPECT_FLOAT_EQ(r.preview.guideLabelPx, 11.0F);
	EXPECT_EQ(r.preview.angleReadoutDecimals, 1);
	EXPECT_FLOAT_EQ(r.preview.rightAngleMarkerPx, 8.0F);
	EXPECT_FLOAT_EQ(r.preview.guideCrossingDotPx, 3.0F);
	EXPECT_FLOAT_EQ(r.preview.cursorRadiusPx, 6.0F);
	EXPECT_NEAR(r.preview.subtractColor.r, 0xB4 / 255.0F, 0.001F);
	EXPECT_NEAR(r.preview.subtractColor.g, 0x8C / 255.0F, 0.001F);
	EXPECT_FLOAT_EQ(r.preview.subtractColor.a, 1.0F);
	EXPECT_FLOAT_EQ(r.preview.removalFillAlpha, 0.45F);

	// Glass color parsed from "#8FCCF2B8" (0x8F/255 ~= 0.56, 0xB8/255 ~= 0.72).
	EXPECT_NEAR(r.opening.glassColor.r, 0.56F, 0.01F);
	EXPECT_NEAR(r.opening.glassColor.a, 0.72F, 0.01F);
}

TEST_F(ConstructionRegistryTest, Rendering_MissingFile_KeepsDefaults) {
	// A missing/unreadable file is tolerated: the built-in defaults are a complete,
	// valid style, so the renderer always has something to draw with.
	EXPECT_TRUE(ConstructionRegistry::Get().loadRendering("/no/such/path/rendering.xml").applied());
	EXPECT_TRUE(ConstructionRegistry::Get().renderingLoaded());

	const auto& r = ConstructionRegistry::Get().rendering();
	EXPECT_FLOAT_EQ(r.foundation.progressAlphaMax, 0.85F);
	EXPECT_FLOAT_EQ(r.opening.jambWidth, 0.11F);
}

TEST_F(ConstructionRegistryTest, Rendering_ParsesOverridesKeepsOtherDefaults) {
	const std::string xml = "<?xml version=\"1.0\"?>\n"
							"<ConstructionRendering>\n"
							"  <Blueprint>\n"
							"    <lineColor>#FF0000FF</lineColor>\n"
							"    <lineWidth>3.5</lineWidth>\n"
							"  </Blueprint>\n"
							"  <Opening>\n"
							"    <jambWidth>0.20</jambWidth>\n"
							"  </Opening>\n"
							"  <RoomShade>\n"
							"    <fillAlpha>0.3</fillAlpha>\n"
							"  </RoomShade>\n"
							"</ConstructionRendering>\n";
	const std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadRendering(path).applied());

	const auto& r = ConstructionRegistry::Get().rendering();
	// Overridden fields take the file's values.
	EXPECT_FLOAT_EQ(r.blueprint.lineWidth, 3.5F);
	EXPECT_NEAR(r.blueprint.lineColor.r, 1.0F, 0.01F);
	EXPECT_NEAR(r.blueprint.lineColor.g, 0.0F, 0.01F);
	EXPECT_FLOAT_EQ(r.opening.jambWidth, 0.20F);
	EXPECT_FLOAT_EQ(r.roomShade.fillAlpha, 0.3F);
	// Unspecified fields keep their built-in defaults.
	EXPECT_FLOAT_EQ(r.foundation.progressAlphaMax, 0.85F);
	EXPECT_FLOAT_EQ(r.blueprint.lineAlpha, 0.65F);
	EXPECT_FLOAT_EQ(r.preview.vertexRadiusPx, 4.0F);
}

TEST_F(ConstructionRegistryTest, Rendering_MalformedRoot_Fails) {
	const std::string path = writeTempFile("<NotTheRoot/>\n", ".xml");
	EXPECT_FALSE(ConstructionRegistry::Get().loadRendering(path).applied());
}

TEST_F(ConstructionRegistryTest, Rendering_MalformedColor_IsRefusedNamingTheKey) {
	expectLookRejected("<lineColor>not-a-color</lineColor>", "lineColor must be a colour", "Blueprint");
	// The running look is the real file's: the blueprint line stays #99C7FF, not black.
	const auto& r = ConstructionRegistry::Get().rendering();
	EXPECT_NEAR(r.blueprint.lineColor.r, 0x99 / 255.0F, 0.001F);
	EXPECT_NEAR(r.blueprint.lineColor.b, 1.0F, 0.001F);
}

TEST_F(ConstructionRegistryTest, Rendering_RevisionMovesOnlyWhenAValueChanges) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	const std::string	realFile = (constructionConfigFolder() / "rendering.xml").string();
	const std::uint64_t loaded = ConstructionRegistry::Get().renderingRevision();

	const RenderingLoad again = ConstructionRegistry::Get().loadRendering(realFile);
	EXPECT_TRUE(again.applied());
	EXPECT_TRUE(again.changed.empty());
	EXPECT_EQ(ConstructionRegistry::Get().renderingRevision(), loaded);

	const std::string	changedXml = "<?xml version=\"1.0\"?>\n<ConstructionRendering><Blueprint><lineWidth>3</lineWidth>"
									 "</Blueprint></ConstructionRendering>";
	const RenderingLoad changed = ConstructionRegistry::Get().loadRendering(writeTempFile(changedXml, ".xml"));
	ASSERT_TRUE(changed.applied());
	EXPECT_NE(std::find(changed.changed.begin(), changed.changed.end(), "Blueprint lineWidth"), changed.changed.end());
	EXPECT_EQ(ConstructionRegistry::Get().renderingRevision(), loaded + 1);
}

TEST_F(ConstructionRegistryTest, Constraints_WallHeight) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	EXPECT_FLOAT_EQ(ConstructionRegistry::Get().constraints().wallHeightMeters, 2.5F);
	EXPECT_EQ(ConstructionRegistry::Get().constraints().wallHeightMm, 2500);
}

TEST_F(ConstructionRegistryTest, Materials_WoodPresentStoneAbsent) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* wood = ConstructionRegistry::Get().getMaterial("Wood");
	ASSERT_NE(wood, nullptr);
	EXPECT_EQ(wood->name, "Wood");

	// Stone is omitted this slice: no Stone item asset / source exists yet, so a
	// Stone foundation would never finish. Re-add when that economy lands.
	EXPECT_EQ(ConstructionRegistry::Get().getMaterial("Stone"), nullptr);
}

TEST_F(ConstructionRegistryTest, Materials_SaneValues) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* wood = ConstructionRegistry::Get().getMaterial("Wood");
	ASSERT_NE(wood, nullptr);
	EXPECT_GT(wood->costRatePerSquareMeter, 0.0F);
	EXPECT_GT(wood->workRatePerSquareMeter, 0.0F);
	EXPECT_GT(wood->hp, 0.0F);
	EXPECT_GE(wood->flammability, 0.0F);
	EXPECT_LE(wood->flammability, 1.0F);
	EXPECT_GT(wood->speedModifier, 0.0F);
}

TEST_F(ConstructionRegistryTest, FloorAndWallPatternsAreSeparate) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* wood = ConstructionRegistry::Get().getMaterial("Wood");
	ASSERT_NE(wood, nullptr);
	EXPECT_EQ(wood->floorPattern.emitter, assets::kFloorboardsEmitter);
	EXPECT_EQ(wood->floorPattern.seed, 1001U);
	ASSERT_EQ(wood->floorPattern.palette.size(), 1U);
	EXPECT_EQ(wood->floorPattern.palette.front().r, 0xA8);
	EXPECT_EQ(wood->floorPattern.palette.front().g, 0x76);
	EXPECT_EQ(wood->floorPattern.palette.front().b, 0x4B);
	ASSERT_TRUE(wood->floorPattern.floorboards.has_value());
	EXPECT_EQ(wood->floorPattern.floorboards->boardWidthMm, 250);
	EXPECT_EQ(wood->floorPattern.floorboards->boardLengthMm, 1800);
	EXPECT_FLOAT_EQ(wood->floorPattern.floorboards->jointWidthMeters, 0.01F);

	EXPECT_TRUE(wood->wallPattern.emitter.empty());
	EXPECT_FALSE(wood->wallPattern.floorboards.has_value());
	ASSERT_FALSE(wood->wallPattern.palette.empty());
	EXPECT_EQ(wood->wallPattern.palette.front().r, 0xC8);
	EXPECT_EQ(wood->wallPattern.palette.front().g, 0x91);
	EXPECT_EQ(wood->wallPattern.palette.front().b, 0x5A);
}

// A floor pattern's value moves the floors' revision and a wall pattern's the walls', each alone.
TEST_F(ConstructionRegistryTest, PatternsReloadMovesTheRevisionOnlyWhenAValueChanges) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	const std::string	shipped = (constructionConfigFolder() / "materials.xml").string();
	const std::uint64_t revision = ConstructionRegistry::Get().renderingRevision();
	const std::uint64_t floorRevision = ConstructionRegistry::Get().floorPatternRevision();

	const assets::PatternsLoad same = ConstructionRegistry::Get().loadPatterns(shipped);
	EXPECT_TRUE(same.applied());
	EXPECT_TRUE(same.changed.empty());
	EXPECT_EQ(ConstructionRegistry::Get().renderingRevision(), revision);
	EXPECT_EQ(ConstructionRegistry::Get().floorPatternRevision(), floorRevision);

	const assets::PatternsLoad blue = ConstructionRegistry::Get().loadPatterns(writeTempFile(woodPatterns(kWoodFloor, "#3060C0FF"), ".xml"));
	ASSERT_TRUE(blue.applied());
	EXPECT_EQ(blue.changed, std::vector<std::string>{"Wood floor palette"});
	EXPECT_EQ(ConstructionRegistry::Get().renderingRevision(), revision);
	EXPECT_EQ(ConstructionRegistry::Get().floorPatternRevision(), floorRevision + 1);
	EXPECT_EQ(ConstructionRegistry::Get().getMaterial("Wood")->floorPattern.palette.front().b, 0xC0);
	EXPECT_EQ(ConstructionRegistry::Get().getMaterial("Wood")->wallPattern.palette.front().r, 0xC8);

	const assets::PatternsLoad wall =
		ConstructionRegistry::Get().loadPatterns(writeTempFile(woodPatterns(kWoodFloor, "#3060C0FF", "#404040FF"), ".xml"));
	ASSERT_TRUE(wall.applied());
	EXPECT_EQ(wall.changed, std::vector<std::string>{"Wood wall palette"});
	EXPECT_EQ(ConstructionRegistry::Get().renderingRevision(), revision + 1);
	EXPECT_EQ(ConstructionRegistry::Get().floorPatternRevision(), floorRevision + 1);
}

TEST_F(ConstructionRegistryTest, UnknownEmitterIsRefused) {
	expectPatternRejected(woodPatterns("<emitter>Pattern1</emitter>"), "Wood floor emitter must be empty or Floorboards, got 'Pattern1'");
}

TEST_F(ConstructionRegistryTest, PatternRejectionRows) {
	const auto boards = [](const std::string& key, const std::string& value) {
		std::string pattern = kWoodFloor;
		const std::string open = "<" + key + ">";
		const std::size_t from = pattern.find(open) + open.size();
		pattern.replace(from, pattern.find("</" + key + ">") - from, value);
		return pattern;
	};
	const auto both = [&](const std::string& stagger, const std::string& jitter) {
		std::string pattern = boards("rowStaggerFraction", stagger);
		const std::string open = "<rowJitterFraction>";
		const std::size_t from = pattern.find(open) + open.size();
		pattern.replace(from, pattern.find("</rowJitterFraction>") - from, jitter);
		return pattern;
	};
	// A floor palette of two colours, and a wall material with no palette.
	expectPatternRejected(woodPatterns(kWoodFloor, "#A8764BFF</color><color>#B07E52FF"), "Wood floor palette must hold exactly one colour");
	expectPatternRejected(woodPatterns(kWoodFloor, "#A8764BFF", ""), "Wood wall palette must hold one or more colours");
	expectPatternRejected(woodPatterns(boards("seed", "-1")), "Wood floor seed");
	expectPatternRejected(woodPatterns(boards("seed", "abc")), "Wood floor seed");
	expectPatternRejected(woodPatterns(boards("jointColor", "#7A55")), "Wood floor jointColor");
	expectPatternRejected(woodPatterns(both("0.2", "0.15")), "Wood floor rowJitterFraction");
	expectPatternRejected(woodPatterns(both("0.8", "0.15")), "Wood floor rowJitterFraction");
	expectPatternRejected(woodPatterns(boards("boardWidthMeters", "0.04")), "Wood floor boardWidthMeters");
	expectPatternRejected(woodPatterns(boards("boardLengthMeters", "0.4")), "Wood floor boardLengthMeters");
	expectPatternRejected(woodPatterns(boards("jointWidthMeters", "0.07")), "Wood floor jointWidthMeters");
	expectPatternRejected(woodPatterns(boards("rowStaggerFraction", "0.9")), "Wood floor rowStaggerFraction");
	expectPatternRejected(woodPatterns(boards("rowJitterFraction", "0.35")), "Wood floor rowJitterFraction");
}

TEST_F(ConstructionRegistryTest, Validation_RejectsFloorConstraintsOutOfRange) {
	const std::pair<const char*, const char*> rows[] = {
		{"foundationHeightMeters", "0"},
		{"foundationHeightMeters", "0.31"},
		{"floorDirectionToleranceMeters", "1.1"},
		{"floorDirectionMinimumRunMeters", "-1"},
	};
	for (const auto& [key, value] : rows) {
		ConstructionRegistry::Get().clear();
		const std::string xml =
			std::string("<?xml version=\"1.0\"?>\n<ConstructionConstraints><") + key + ">" + value + "</" + key + "></ConstructionConstraints>";
		ASSERT_TRUE(ConstructionRegistry::Get().loadConstraints(writeTempFile(xml, ".xml")));
		const std::filesystem::path folder = constructionConfigFolder();
		ConstructionRegistry::Get().loadMaterials((folder / "materials.xml").string());
		ConstructionRegistry::Get().loadSnapping((folder / "snapping.xml").string());
		EXPECT_FALSE(ConfigValidator::validateConstruction()) << key << " " << value;
		EXPECT_TRUE(errorMentions(key)) << key << " " << value;
		ConfigValidator::clearErrors();
	}
}

// A site counts what it is brought, so a material whose item stacks to 1 is refused.
TEST_F(ConstructionRegistryTest, Materials_StackPastOne) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	for (const uint32_t stackSize : {1U, 40U}) {
		AssetDefinition wood;
		wood.defName = "Wood";
		wood.itemProperties = ItemProperties{};
		wood.itemProperties->stackSize = stackSize;
		AssetRegistry::Get().registerTestDefinition(std::move(wood));
		EXPECT_EQ(ConfigValidator::validateConstruction(), stackSize > 1);
		EXPECT_EQ(errorMentions("stackSize"), stackSize == 1);
		ConfigValidator::clearErrors();
	}
	AssetRegistry::Get().clearDefinitions();
}

TEST_F(ConstructionRegistryTest, Constraints_Parsed) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto& c = ConstructionRegistry::Get().constraints();
	EXPECT_FLOAT_EQ(c.pathingClearanceMeters, 0.7F);
	EXPECT_GT(c.minCornerAngleDegrees, 0.0F);
	EXPECT_GT(c.minVertexSpacingMeters, 0.0F);
	EXPECT_GT(c.segmentClearanceMeters, 0.0F);
	EXPECT_GT(c.minAreaSquareMeters, 0.0F);
	EXPECT_GT(c.maxAreaSquareMeters, c.minAreaSquareMeters);
	EXPECT_GE(c.maxPoints, 3);
	EXPECT_GT(c.openingMarginMeters, 0.0F);
	EXPECT_GE(c.refundPercent, 0.0F);
	EXPECT_LE(c.refundPercent, 100.0F);
	EXPECT_GE(c.builderCapBase, 1);
	EXPECT_GT(c.builderCapPerSquareMeter, 0.0F);
	EXPECT_FLOAT_EQ(c.builderSpotMinSpacingMeters, 1.0F);
}

TEST_F(ConstructionRegistryTest, Snapping_Parsed) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto& s = ConstructionRegistry::Get().snapping();
	// The catch distances are screen pixels: the prototype's metres at its 40 px per metre.
	EXPECT_FLOAT_EQ(s.vertexSnapRadiusPx, 16.0F);
	EXPECT_FLOAT_EQ(s.edgeSnapRadiusPx, 12.0F);
	EXPECT_FLOAT_EQ(s.angleIncrementDegrees, 15.0F);
	EXPECT_FLOAT_EQ(s.originCloseRadiusPx, 20.0F);
	EXPECT_FLOAT_EQ(s.itemAlignRangeMeters, 2.0F);

	EXPECT_FLOAT_EQ(s.guideRangeMeters, 8.0F);
	EXPECT_FLOAT_EQ(s.guideTolerancePx, 12.0F);
	EXPECT_FLOAT_EQ(s.guideCrossingRadiusPx, 40.0F);
	EXPECT_FLOAT_EQ(s.guideDirectionToleranceDegrees, 1.0F);
	EXPECT_EQ(s.nearbyGuideDirectionLimit, 4);
	EXPECT_EQ(s.guideCornerLimit, 16);

	EXPECT_TRUE(s.tieAngleWindowToStep);
	EXPECT_FLOAT_EQ(s.guideAngleWindowDegrees, 7.5F);
	EXPECT_TRUE(s.tieCrossingAngleToStep);
	EXPECT_FLOAT_EQ(s.guideCrossingMinAngleDegrees, 15.0F);
	EXPECT_FLOAT_EQ(s.effectiveGuideAngleWindowDegrees(), 7.5F);
	EXPECT_FLOAT_EQ(s.effectiveGuideCrossingMinAngleDegrees(), 15.0F);

	EXPECT_EQ(s.priorityRule, GuidePriorityRule::SourceFirst);

	EXPECT_TRUE(s.commonLengthSourceBuildings);
	EXPECT_TRUE(s.commonLengthSourceShape);
	EXPECT_FLOAT_EQ(s.commonLengthRangeMeters, 30.0F);
	EXPECT_FALSE(s.commonLengthAllBuildings);
	EXPECT_FLOAT_EQ(s.commonLengthCatchPx, 12.0F);
	EXPECT_FLOAT_EQ(s.commonLengthMergeMeters, 0.05F);
	EXPECT_EQ(s.commonLengthMaxCount, 6);
	EXPECT_FLOAT_EQ(s.commonLengthMinimumMeters, 0.5F);
	EXPECT_TRUE(s.commonLengthAfterRawCursor);
	EXPECT_FALSE(s.commonLengthBeatsCrossing);
	EXPECT_TRUE(s.commonLengthWallsReadInsetFoundation);

	ASSERT_EQ(s.lengthIncrementBandCount, 4U);
	const std::array<std::pair<float, float>, 4> bands{{{5.0F, 0.0F}, {1.0F, 6.0F}, {0.5F, 16.0F}, {0.1F, 48.0F}}};
	for (std::size_t index = 0; index < bands.size(); ++index) {
		EXPECT_FLOAT_EQ(s.lengthIncrementBands[index].incrementMeters, bands[index].first) << index;
		EXPECT_FLOAT_EQ(s.lengthIncrementBands[index].fromPixelsPerMeter, bands[index].second) << index;
	}
	EXPECT_EQ(s.lengthRoundingOnGuides, GuideRounding::GuideDistance);
	EXPECT_FLOAT_EQ(s.doubleClickSeconds, 0.4F);
	EXPECT_FLOAT_EQ(s.doubleClickDistancePx, 4.0F);

	// The shipped XML and the in-code defaults are two copies of the player's starting settings; they must not drift.
	const DrawingSettingsDefaults& d = s.drawingSettingsDefaults;
	const DrawingSettingsDefaults  inCode;
	EXPECT_EQ(d.angleSteps, inCode.angleSteps);
	EXPECT_EQ(d.guidesFromShape, inCode.guidesFromShape);
	EXPECT_EQ(d.alignToExistingBuildings, inCode.alignToExistingBuildings);
	EXPECT_EQ(d.guidesFromWorldAxes, inCode.guidesFromWorldAxes);
	EXPECT_EQ(d.guideCrossings, inCode.guideCrossings);
	EXPECT_EQ(d.commonLengths, inCode.commonLengths);
	EXPECT_EQ(d.guideDistances, inCode.guideDistances);
	EXPECT_EQ(d.angleReadout, inCode.angleReadout);
	EXPECT_EQ(d.roundLengths, inCode.roundLengths);
	EXPECT_EQ(d.showKeyGuide, inCode.showKeyGuide);
	EXPECT_EQ(d.foundationTool, inCode.foundationTool);
}

// The click limits are the designer's to tune in the file: the shipped snapping.xml sets them, so
// the values in use are the file's and not the loader's defaults.
TEST_F(ConstructionRegistryTest, Snapping_ShipsTheClickLimitsInTheFile) {
	pugi::xml_document shipped;
	ASSERT_TRUE(shipped.load_file((constructionConfigFolder() / "snapping.xml").c_str()));
	const pugi::xml_node seconds = shipped.child("ConstructionSnapping").child("doubleClickSeconds");
	const pugi::xml_node distance = shipped.child("ConstructionSnapping").child("doubleClickDistancePx");
	ASSERT_TRUE(seconds) << "snapping.xml sets doubleClickSeconds";
	ASSERT_TRUE(distance) << "snapping.xml sets doubleClickDistancePx";
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	EXPECT_FLOAT_EQ(ConstructionRegistry::Get().snapping().doubleClickSeconds, seconds.text().as_float());
	EXPECT_FLOAT_EQ(ConstructionRegistry::Get().snapping().doubleClickDistancePx, distance.text().as_float());
}

// A new player meets the Rectangle tool and every helper on, as the prototype's Freeform with
// helpers has them, with Round lengths and Show key guide on (building-construction D14).
TEST_F(ConstructionRegistryTest, Snapping_ShipsTheDesignedPlayerDefaults) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	const DrawingSettingsDefaults& shipped = ConstructionRegistry::Get().snapping().drawingSettingsDefaults;
	EXPECT_TRUE(shipped.angleSteps);
	EXPECT_TRUE(shipped.guidesFromShape);
	EXPECT_TRUE(shipped.alignToExistingBuildings);
	EXPECT_TRUE(shipped.guidesFromWorldAxes);
	EXPECT_TRUE(shipped.guideCrossings);
	EXPECT_TRUE(shipped.commonLengths);
	EXPECT_TRUE(shipped.guideDistances);
	EXPECT_TRUE(shipped.angleReadout);
	EXPECT_TRUE(shipped.roundLengths);
	EXPECT_TRUE(shipped.showKeyGuide);
	EXPECT_EQ(shipped.foundationTool, FoundationTool::Rectangle);
}

// Every key the drawing-tools change added or renamed, set away from its default, so a
// misspelled tag in the loader or the shipped XML can't pass by keeping the default.
TEST_F(ConstructionRegistryTest, Snapping_EveryNewKeyParses) {
	const std::string xml = R"(<?xml version="1.0"?>
<ConstructionSnapping>
  <angleIncrementDegrees>10.0</angleIncrementDegrees>
  <vertexSnapRadiusPx>18</vertexSnapRadiusPx>
  <edgeSnapRadiusPx>14</edgeSnapRadiusPx>
  <originCloseRadiusPx>24</originCloseRadiusPx>
  <itemAlignRangeMeters>3.5</itemAlignRangeMeters>
  <guideRangeMeters>6.0</guideRangeMeters>
  <guideTolerancePx>16</guideTolerancePx>
  <guideCrossingRadiusPx>50</guideCrossingRadiusPx>
  <guideDirectionToleranceDegrees>2.0</guideDirectionToleranceDegrees>
  <nearbyGuideDirectionLimit>3</nearbyGuideDirectionLimit>
  <guideCornerLimit>12</guideCornerLimit>
  <tieAngleWindowToStep>false</tieAngleWindowToStep>
  <guideAngleWindowDegrees>30.0</guideAngleWindowDegrees>
  <tieCrossingAngleToStep>false</tieCrossingAngleToStep>
  <guideCrossingMinAngleDegrees>25.0</guideCrossingMinAngleDegrees>
  <priorityRule>closest</priorityRule>
  <commonLengthSourceBuildings>false</commonLengthSourceBuildings>
  <commonLengthSourceShape>false</commonLengthSourceShape>
  <commonLengthRangeMeters>20.0</commonLengthRangeMeters>
  <commonLengthAllBuildings>true</commonLengthAllBuildings>
  <commonLengthCatchPx>8</commonLengthCatchPx>
  <commonLengthMergeMeters>0.1</commonLengthMergeMeters>
  <commonLengthMaxCount>4</commonLengthMaxCount>
  <commonLengthMinimumMeters>0.4</commonLengthMinimumMeters>
  <commonLengthAfterRawCursor>false</commonLengthAfterRawCursor>
  <commonLengthBeatsCrossing>true</commonLengthBeatsCrossing>
  <commonLengthWallsReadInsetFoundation>false</commonLengthWallsReadInsetFoundation>
  <lengthIncrementBands>
    <band incrementMeters="1" fromPixelsPerMeter="0"/>
    <band incrementMeters="0.1" fromPixelsPerMeter="20"/>
  </lengthIncrementBands>
  <lengthRoundingOnGuides>segmentLength</lengthRoundingOnGuides>
  <doubleClickSeconds>0.25</doubleClickSeconds>
  <doubleClickDistancePx>6.0</doubleClickDistancePx>
  <DrawingSettingsDefaults>
    <angleSteps>true</angleSteps>
    <guidesFromShape>true</guidesFromShape>
    <alignToExistingBuildings>true</alignToExistingBuildings>
    <guidesFromWorldAxes>true</guidesFromWorldAxes>
    <guideCrossings>true</guideCrossings>
    <commonLengths>true</commonLengths>
    <guideDistances>true</guideDistances>
    <angleReadout>true</angleReadout>
    <roundLengths>false</roundLengths>
    <showKeyGuide>false</showKeyGuide>
    <foundationTool>freeform</foundationTool>
  </DrawingSettingsDefaults>
</ConstructionSnapping>)";
	ASSERT_TRUE(validateWithSnapping(xml)) << "a non-default set that fails validation proves nothing";

	const auto& s = ConstructionRegistry::Get().snapping();
	EXPECT_FLOAT_EQ(s.angleIncrementDegrees, 10.0F);
	EXPECT_FLOAT_EQ(s.vertexSnapRadiusPx, 18.0F);
	EXPECT_FLOAT_EQ(s.edgeSnapRadiusPx, 14.0F);
	EXPECT_FLOAT_EQ(s.originCloseRadiusPx, 24.0F);
	EXPECT_FLOAT_EQ(s.itemAlignRangeMeters, 3.5F);
	EXPECT_FLOAT_EQ(s.guideRangeMeters, 6.0F);
	EXPECT_FLOAT_EQ(s.guideTolerancePx, 16.0F);
	EXPECT_FLOAT_EQ(s.guideCrossingRadiusPx, 50.0F);
	EXPECT_FLOAT_EQ(s.guideDirectionToleranceDegrees, 2.0F);
	EXPECT_EQ(s.nearbyGuideDirectionLimit, 3);
	EXPECT_EQ(s.guideCornerLimit, 12);

	EXPECT_FALSE(s.tieAngleWindowToStep);
	EXPECT_FLOAT_EQ(s.guideAngleWindowDegrees, 30.0F);
	EXPECT_FLOAT_EQ(s.effectiveGuideAngleWindowDegrees(), 30.0F);
	EXPECT_FALSE(s.tieCrossingAngleToStep);
	EXPECT_FLOAT_EQ(s.guideCrossingMinAngleDegrees, 25.0F);
	EXPECT_FLOAT_EQ(s.effectiveGuideCrossingMinAngleDegrees(), 25.0F);

	EXPECT_EQ(s.priorityRule, GuidePriorityRule::Closest);

	EXPECT_FALSE(s.commonLengthSourceBuildings);
	EXPECT_FALSE(s.commonLengthSourceShape);
	EXPECT_FLOAT_EQ(s.commonLengthRangeMeters, 20.0F);
	EXPECT_TRUE(s.commonLengthAllBuildings);
	EXPECT_FLOAT_EQ(s.commonLengthCatchPx, 8.0F);
	EXPECT_FLOAT_EQ(s.commonLengthMergeMeters, 0.1F);
	EXPECT_EQ(s.commonLengthMaxCount, 4);
	EXPECT_FLOAT_EQ(s.commonLengthMinimumMeters, 0.4F);
	EXPECT_FALSE(s.commonLengthAfterRawCursor);
	EXPECT_TRUE(s.commonLengthBeatsCrossing);
	EXPECT_FALSE(s.commonLengthWallsReadInsetFoundation);

	ASSERT_EQ(s.lengthIncrementBandCount, 2U);
	EXPECT_FLOAT_EQ(s.lengthIncrementBands[0].incrementMeters, 1.0F);
	EXPECT_FLOAT_EQ(s.lengthIncrementBands[1].fromPixelsPerMeter, 20.0F);
	EXPECT_EQ(s.lengthRoundingOnGuides, GuideRounding::SegmentLength);
	EXPECT_FLOAT_EQ(s.doubleClickSeconds, 0.25F);
	EXPECT_FLOAT_EQ(s.doubleClickDistancePx, 6.0F);

	const DrawingSettingsDefaults& d = s.drawingSettingsDefaults;
	EXPECT_TRUE(d.angleSteps);
	EXPECT_TRUE(d.guidesFromShape);
	EXPECT_TRUE(d.alignToExistingBuildings);
	EXPECT_TRUE(d.guidesFromWorldAxes);
	EXPECT_TRUE(d.guideCrossings);
	EXPECT_TRUE(d.commonLengths);
	EXPECT_TRUE(d.guideDistances);
	EXPECT_TRUE(d.angleReadout);
	EXPECT_FALSE(d.roundLengths);
	EXPECT_FALSE(d.showKeyGuide);
	EXPECT_EQ(d.foundationTool, FoundationTool::Freeform);
}

TEST_F(ConstructionRegistryTest, Rendering_EveryNewPreviewKeyParses) {
	const std::string xml = R"(<?xml version="1.0"?>
<ConstructionRendering>
  <Preview>
    <guideWidth>2.5</guideWidth>
    <guideLineStyle>solid</guideLineStyle>
    <guideDashPx>3.0</guideDashPx>
    <guideGapPx>6.0</guideGapPx>
    <guideOpacity>0.35</guideOpacity>
    <markerOpacity>0.75</markerOpacity>
    <guideColorMode>bySource</guideColorMode>
    <guideColorShape>#10203080</guideColorShape>
    <guideColorNearby>#40506090</guideColorNearby>
    <guideColorWorld>#708090A0</guideColorWorld>
    <guideColorLength>#B0C0D0C0</guideColorLength>
    <guideDistanceDecimals>3</guideDistanceDecimals>
    <guideLabelPx>13.0</guideLabelPx>
    <angleReadoutDecimals>2</angleReadoutDecimals>
    <rightAngleMarkerPx>10.0</rightAngleMarkerPx>
    <guideCrossingDotPx>5.0</guideCrossingDotPx>
    <cursorRadiusPx>9.0</cursorRadiusPx>
  </Preview>
</ConstructionRendering>)";
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	ASSERT_TRUE(ConstructionRegistry::Get().loadRendering(writeTempFile(xml, ".xml")).applied());
	EXPECT_TRUE(ConfigValidator::validateConstruction()) << "a non-default set that fails validation proves nothing";

	const auto& p = ConstructionRegistry::Get().rendering().preview;
	const auto	expectColor = [](const StyleColor& c, int r, int g, int b, int a) {
		EXPECT_NEAR(c.r, r / 255.0F, 0.001F);
		EXPECT_NEAR(c.g, g / 255.0F, 0.001F);
		EXPECT_NEAR(c.b, b / 255.0F, 0.001F);
		EXPECT_NEAR(c.a, a / 255.0F, 0.001F);
	};

	EXPECT_FLOAT_EQ(p.guideWidth, 2.5F);
	EXPECT_EQ(p.guideLineStyle, GuideLineStyle::Solid);
	EXPECT_FLOAT_EQ(p.guideDashPx, 3.0F);
	EXPECT_FLOAT_EQ(p.guideGapPx, 6.0F);
	EXPECT_FLOAT_EQ(p.guideOpacity, 0.35F);
	EXPECT_FLOAT_EQ(p.markerOpacity, 0.75F);
	EXPECT_EQ(p.guideColorMode, GuideColorMode::BySource);
	expectColor(p.guideColorShape, 0x10, 0x20, 0x30, 0x80);
	expectColor(p.guideColorNearby, 0x40, 0x50, 0x60, 0x90);
	expectColor(p.guideColorWorld, 0x70, 0x80, 0x90, 0xA0);
	expectColor(p.guideColorLength, 0xB0, 0xC0, 0xD0, 0xC0);
	EXPECT_EQ(p.guideDistanceDecimals, 3);
	EXPECT_FLOAT_EQ(p.guideLabelPx, 13.0F);
	EXPECT_EQ(p.angleReadoutDecimals, 2);
	EXPECT_FLOAT_EQ(p.rightAngleMarkerPx, 10.0F);
	EXPECT_FLOAT_EQ(p.guideCrossingDotPx, 5.0F);
	EXPECT_FLOAT_EQ(p.cursorRadiusPx, 9.0F);
}

// An enum token naming no listed value keeps the default and fails validation, naming the
// key and the token; an absent element just takes the default.
TEST_F(ConstructionRegistryTest, Validation_RejectsUnknownEnumTokens) {
	expectSnappingRejected("<priorityRule>nearest</priorityRule>", "priorityRule has unknown value 'nearest'");
	EXPECT_EQ(ConstructionRegistry::Get().snapping().priorityRule, GuidePriorityRule::SourceFirst);
	expectSnappingRejected(
		"<lengthRoundingOnGuides>rounded</lengthRoundingOnGuides>", "lengthRoundingOnGuides has unknown value 'rounded'"
	);
	EXPECT_EQ(ConstructionRegistry::Get().snapping().lengthRoundingOnGuides, GuideRounding::GuideDistance);
	expectSnappingRejected(
		"<DrawingSettingsDefaults><foundationTool>wall</foundationTool></DrawingSettingsDefaults>",
		"foundationTool has unknown value 'wall'"
	);
	EXPECT_EQ(ConstructionRegistry::Get().snapping().drawingSettingsDefaults.foundationTool, FoundationTool::Rectangle);

	expectLookRejected("<guideLineStyle>wavy</guideLineStyle>", "guideLineStyle has unknown value 'wavy'");
	EXPECT_EQ(ConstructionRegistry::Get().rendering().preview.guideLineStyle, GuideLineStyle::Dotted);
	expectLookRejected("<guideColorMode>rainbow</guideColorMode>", "guideColorMode has unknown value 'rainbow'");
	EXPECT_EQ(ConstructionRegistry::Get().rendering().preview.guideColorMode, GuideColorMode::One);

	EXPECT_TRUE(validateWithSnapping("<?xml version=\"1.0\"?>\n<ConstructionSnapping></ConstructionSnapping>"));
	EXPECT_EQ(ConstructionRegistry::Get().snapping().priorityRule, GuidePriorityRule::SourceFirst);

	// A band list with no band keeps the default bands, so the finest increment Settings reads is still 0.1 m.
	EXPECT_TRUE(validateWithSnapping("<?xml version=\"1.0\"?>\n<ConstructionSnapping><lengthIncrementBands/></ConstructionSnapping>"));
	EXPECT_EQ(ConstructionRegistry::Get().snapping().lengthIncrementBandCount, 4U);
	EXPECT_FLOAT_EQ(lengthIncrementAt(ConstructionRegistry::Get().snapping(), std::numeric_limits<float>::infinity()), 0.1F);
}

TEST_F(ConstructionRegistryTest, MmConversions_Correct) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto& c = ConstructionRegistry::Get().constraints();
	// The spec's root constant is 0.7 m → 700 mm
	EXPECT_EQ(c.pathingClearanceMm, 700);

	// Verify the general rounding rule for the other quantized values
	EXPECT_EQ(c.minVertexSpacingMm, static_cast<int64_t>(std::llround(c.minVertexSpacingMeters * 1000.0)));
	EXPECT_EQ(c.segmentClearanceMm, static_cast<int64_t>(std::llround(c.segmentClearanceMeters * 1000.0)));
	EXPECT_EQ(c.openingMarginMm, static_cast<int64_t>(std::llround(c.openingMarginMeters * 1000.0)));
}

TEST_F(ConstructionRegistryTest, Validation_PassesForRealFiles) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	EXPECT_TRUE(ConfigValidator::validateConstruction());
	EXPECT_EQ(ConfigValidator::getErrorCount(), 0);
}

// ---------------------------------------------------------------------------
// Malformed XML rejection tests
// ---------------------------------------------------------------------------

TEST_F(ConstructionRegistryTest, Validation_RejectsMaterialWithEmptyPalette) {
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionMaterials>
  <Foundation>
    <Material name="BadWood">
      <costRatePerSquareMeter>2.0</costRatePerSquareMeter>
      <workRatePerSquareMeter>12.0</workRatePerSquareMeter>
      <hp>40.0</hp>
      <flammability>0.8</flammability>
      <beauty>1.0</beauty>
      <speedModifier>1.15</speedModifier>
      <pattern>
        <seed>999</seed>
        <!-- palette intentionally omitted -->
      </pattern>
    </Material>
  </Foundation>
</ConstructionMaterials>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(path));

	// Valid constraints and snapping, so the palette is the one problem.
	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadConstraints((std::filesystem::path(folder) / "constraints.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_TRUE(errorMentions("BadWood floor palette must hold exactly one colour"));
}

TEST_F(ConstructionRegistryTest, Validation_RejectsZeroWorkRate) {
	// workRatePerSquareMeter omitted -> parses as 0 -> workTotal 0 -> a free
	// instant building. The validator must reject this, not let it through.
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionMaterials>
  <Foundation>
    <Material name="FreeWood">
      <costRatePerSquareMeter>2.0</costRatePerSquareMeter>
      <!-- workRatePerSquareMeter intentionally omitted -->
      <hp>40.0</hp>
      <flammability>0.8</flammability>
      <beauty>1.0</beauty>
      <speedModifier>1.15</speedModifier>
      <pattern>
        <seed>999</seed>
        <palette>
          <color>#C8915AFF</color>
        </palette>
      </pattern>
    </Material>
  </Foundation>
</ConstructionMaterials>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(path));

	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadConstraints((std::filesystem::path(folder) / "constraints.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsInconsistentClearance) {
	// pathingClearance > segmentClearance is invalid
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionConstraints>
  <pathingClearanceMeters>1.5</pathingClearanceMeters>
  <minCornerAngleDegrees>30.0</minCornerAngleDegrees>
  <minVertexSpacingMeters>0.5</minVertexSpacingMeters>
  <segmentClearanceMeters>0.5</segmentClearanceMeters>
  <minAreaSquareMeters>4.0</minAreaSquareMeters>
  <maxAreaSquareMeters>2500.0</maxAreaSquareMeters>
  <maxPoints>32</maxPoints>
  <openingMarginMeters>0.3</openingMarginMeters>
  <refundPercent>50</refundPercent>
  <builderCapBase>1</builderCapBase>
  <builderCapPerSquareMeter>0.1</builderCapPerSquareMeter>
</ConstructionConstraints>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadConstraints(path));

	// Load valid materials and snapping
	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadMaterials((std::filesystem::path(folder) / "materials.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsMaxPointsTooLow) {
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionConstraints>
  <pathingClearanceMeters>0.7</pathingClearanceMeters>
  <minCornerAngleDegrees>30.0</minCornerAngleDegrees>
  <minVertexSpacingMeters>0.5</minVertexSpacingMeters>
  <segmentClearanceMeters>1.0</segmentClearanceMeters>
  <minAreaSquareMeters>4.0</minAreaSquareMeters>
  <maxAreaSquareMeters>2500.0</maxAreaSquareMeters>
  <maxPoints>2</maxPoints>
  <openingMarginMeters>0.3</openingMarginMeters>
  <refundPercent>50</refundPercent>
  <builderCapBase>1</builderCapBase>
  <builderCapPerSquareMeter>0.1</builderCapPerSquareMeter>
</ConstructionConstraints>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadConstraints(path));

	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadMaterials((std::filesystem::path(folder) / "materials.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsNonPositiveBuilderSpotSpacing) {
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionConstraints>
  <pathingClearanceMeters>0.7</pathingClearanceMeters>
  <minCornerAngleDegrees>30.0</minCornerAngleDegrees>
  <minVertexSpacingMeters>0.5</minVertexSpacingMeters>
  <segmentClearanceMeters>1.0</segmentClearanceMeters>
  <minAreaSquareMeters>4.0</minAreaSquareMeters>
  <maxAreaSquareMeters>2500.0</maxAreaSquareMeters>
  <maxPoints>32</maxPoints>
  <openingMarginMeters>0.3</openingMarginMeters>
  <refundPercent>50</refundPercent>
  <builderCapBase>1</builderCapBase>
  <builderCapPerSquareMeter>0.1</builderCapPerSquareMeter>
  <builderSpotMinSpacingMeters>0</builderSpotMinSpacingMeters>
</ConstructionConstraints>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadConstraints(path));

	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadMaterials((std::filesystem::path(folder) / "materials.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsWallHeightOutOfRange) {
	for (const char* height : {"0", "-1", "10.5"}) {
		ConstructionRegistry::Get().clear();
		const std::string xml =
			std::string("<?xml version=\"1.0\"?>\n<ConstructionConstraints><wallHeightMeters>") + height + "</wallHeightMeters></ConstructionConstraints>";
		ASSERT_TRUE(ConstructionRegistry::Get().loadConstraints(writeTempFile(xml, ".xml")));
		const std::filesystem::path folder = constructionConfigFolder();
		ConstructionRegistry::Get().loadMaterials((folder / "materials.xml").string());
		ConstructionRegistry::Get().loadSnapping((folder / "snapping.xml").string());
		EXPECT_FALSE(ConfigValidator::validateConstruction()) << height;
		EXPECT_TRUE(errorMentions("wallHeightMeters")) << height;
		ConfigValidator::clearErrors();
	}
}

TEST_F(ConstructionRegistryTest, Validation_RejectsNegativeSnapRadius) {
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionSnapping>
  <angleIncrementDegrees>15.0</angleIncrementDegrees>
  <vertexSnapRadiusPx>-4</vertexSnapRadiusPx>
  <edgeSnapRadiusPx>12</edgeSnapRadiusPx>
  <guideRangeMeters>8.0</guideRangeMeters>
  <originCloseRadiusPx>20</originCloseRadiusPx>
</ConstructionSnapping>)";

	EXPECT_FALSE(validateWithSnapping(xml));
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

// One rejection per kind of bound on the guide, length, and look keys.
TEST_F(ConstructionRegistryTest, Validation_RejectsOutOfRangeGuideAndLengthKeys) {
	expectSnappingRejected("<guideTolerancePx>0</guideTolerancePx>", "guideTolerancePx");
	expectSnappingRejected("<commonLengthCatchPx>-1</commonLengthCatchPx>", "commonLengthCatchPx");
	expectSnappingRejected(
		"<tieAngleWindowToStep>false</tieAngleWindowToStep><guideAngleWindowDegrees>90</guideAngleWindowDegrees>",
		"the angle catch window"
	);
	expectSnappingRejected("<guideCornerLimit>-1</guideCornerLimit>", "guideCornerLimit");
	expectSnappingRejected("<commonLengthMergeMeters>0.6</commonLengthMergeMeters>", "commonLengthMergeMeters");
	// Past the most lengths the snap engine reports, a kept length could catch with no label.
	expectSnappingRejected("<commonLengthMaxCount>17</commonLengthMaxCount>", "commonLengthMaxCount must be in [0, 16]");
	EXPECT_TRUE(validateWithSnapping(
		"<?xml version=\"1.0\"?>\n<ConstructionSnapping><commonLengthMaxCount>16</commonLengthMaxCount></ConstructionSnapping>"
	));
	ConfigValidator::clearErrors();
	// With the angle window tied to the 15 degree step it is 7.5, so 8 is not below it.
	expectSnappingRejected("<guideDirectionToleranceDegrees>8</guideDirectionToleranceDegrees>", "guideDirectionToleranceDegrees");
	expectSnappingRejected("<angleIncrementDegrees>100</angleIncrementDegrees>", "angleIncrementDegrees");
	expectSnappingRejected("<doubleClickDistancePx>-1</doubleClickDistancePx>", "doubleClickDistancePx");
	expectSnappingRejected("<itemAlignRangeMeters>-1</itemAlignRangeMeters>", "itemAlignRangeMeters");
	expectSnappingRejected("<doubleClickSeconds>0</doubleClickSeconds>", "doubleClickSeconds");
	expectSnappingRejected("<doubleClickSeconds>-0.25</doubleClickSeconds>", "doubleClickSeconds");
	// The rounding bands: out of order, coarser as the zoom closes in, an increment outside the set, and not ending on 0.1 m.
	const std::string bandsKey = "lengthIncrementBands must start from 0";
	expectSnappingRejected(
		"<lengthIncrementBands><band incrementMeters=\"5\" fromPixelsPerMeter=\"0\"/><band incrementMeters=\"0.1\" "
		"fromPixelsPerMeter=\"48\"/>"
		"<band incrementMeters=\"0.5\" fromPixelsPerMeter=\"16\"/></lengthIncrementBands>",
		bandsKey.c_str()
	);
	expectSnappingRejected(
		"<lengthIncrementBands><band incrementMeters=\"0.1\" fromPixelsPerMeter=\"0\"/><band incrementMeters=\"1\" "
		"fromPixelsPerMeter=\"16\"/></lengthIncrementBands>",
		bandsKey.c_str()
	);
	expectSnappingRejected(
		"<lengthIncrementBands><band incrementMeters=\"3\" fromPixelsPerMeter=\"0\"/><band incrementMeters=\"0.1\" "
		"fromPixelsPerMeter=\"16\"/></lengthIncrementBands>",
		bandsKey.c_str()
	);
	expectSnappingRejected(
		"<lengthIncrementBands><band incrementMeters=\"1\" fromPixelsPerMeter=\"0\"/><band incrementMeters=\"0.5\" "
		"fromPixelsPerMeter=\"16\"/></lengthIncrementBands>",
		bandsKey.c_str()
	);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsOutOfRangeLookKeys) {
	expectLookRejected("<guideOpacity>1.5</guideOpacity>", "guideOpacity");
	expectLookRejected("<guideLabelPx>0</guideLabelPx>", "guideLabelPx");
	expectLookRejected("<guideDistanceDecimals>9</guideDistanceDecimals>", "guideDistanceDecimals");
	expectLookRejected("<subtractColor>#B48CFF80</subtractColor>", "subtractColor");
	expectLookRejected("<removalFillAlpha>1.5</removalFillAlpha>", "removalFillAlpha");

	expectLookRejected("<outlineWidthBuilt>0</outlineWidthBuilt>", "Wall outlineWidthBuilt", "Wall");
	expectLookRejected("<lineWidth>17</lineWidth>", "Blueprint lineWidth", "Blueprint");
	expectLookRejected("<lineAlpha>-0.1</lineAlpha>", "Blueprint lineAlpha", "Blueprint");
	expectLookRejected("<lineAlpha>1.2</lineAlpha>", "Blueprint lineAlpha", "Blueprint");
	expectLookRejected("<fallbackColor>#12345</fallbackColor>", "fallbackColor must be a colour", "Wall");

	expectLookRejected("<outlineWidthBuilt>0</outlineWidthBuilt>", "Opening outlineWidthBuilt", "Opening");
	expectLookRejected("<fillAlpha>1.5</fillAlpha>", "Opening fillAlpha", "Opening");
	expectLookRejected("<outlineAlpha>-1</outlineAlpha>", "Opening outlineAlpha", "Opening");
	expectLookRejected("<outlineDarken>1.5</outlineDarken>", "Opening outlineDarken", "Opening");
	expectLookRejected("<jambWidth>0.5</jambWidth>", "Opening jambWidth", "Opening");
	expectLookRejected("<jambDarken>2</jambDarken>", "Opening jambDarken", "Opening");
	expectLookRejected("<jambAlpha>2</jambAlpha>", "Opening jambAlpha", "Opening");
	expectLookRejected("<glassInset>0</glassInset>", "Opening glassInset", "Opening");
	expectLookRejected("<mullionSpacingMeters>0</mullionSpacingMeters>", "Opening mullionSpacingMeters", "Opening");
	expectLookRejected("<mullionAlpha>1.1</mullionAlpha>", "Opening mullionAlpha", "Opening");
	expectLookRejected("<ghostAlpha>-0.5</ghostAlpha>", "Opening ghostAlpha", "Opening");
	expectLookRejected("<glassColor>blue</glassColor>", "glassColor must be a colour", "Opening");

	expectLookRejected("<fillAlpha>1.5</fillAlpha>", "RoomShade fillAlpha", "RoomShade");
}

TEST_F(ConstructionRegistryTest, LoadFromMissingFolder_ReturnsFalse) {
	EXPECT_FALSE(ConstructionRegistry::Get().load("/nonexistent/path/to/construction"));
}

TEST_F(ConstructionRegistryTest, Clear_ResetsState) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	EXPECT_TRUE(ConstructionRegistry::Get().materialsLoaded());

	ConstructionRegistry::Get().clear();
	EXPECT_FALSE(ConstructionRegistry::Get().materialsLoaded());
	EXPECT_FALSE(ConstructionRegistry::Get().constraintsLoaded());
	EXPECT_FALSE(ConstructionRegistry::Get().snappingLoaded());
	EXPECT_EQ(ConstructionRegistry::Get().getMaterial("Wood"), nullptr);
}

// ---------------------------------------------------------------------------
// Wall thickness preset tests
// ---------------------------------------------------------------------------

TEST_F(ConstructionRegistryTest, WallPresets_WoodHasThreePresets) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* wood = ConstructionRegistry::Get().getMaterial("Wood");
	ASSERT_NE(wood, nullptr);
	EXPECT_EQ(wood->wallThicknesses.size(), 3u);
}

TEST_F(ConstructionRegistryTest, WallPresets_StandardMmConversion) {
	// Standard preset is 0.20 m → 200 mm → 100 half
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* preset = ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	ASSERT_NE(preset, nullptr);
	EXPECT_FLOAT_EQ(preset->thicknessMeters, 0.20F);
	EXPECT_EQ(preset->thicknessMm, 200);
	EXPECT_EQ(preset->halfThicknessMm, 100);
}

TEST_F(ConstructionRegistryTest, WallPresets_LightMmConversion) {
	// Light preset is 0.15 m → 150 mm → 75 half
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* preset = ConstructionRegistry::Get().getThicknessPreset("Wood", "Light");
	ASSERT_NE(preset, nullptr);
	EXPECT_FLOAT_EQ(preset->thicknessMeters, 0.15F);
	EXPECT_EQ(preset->thicknessMm, 150);
	EXPECT_EQ(preset->halfThicknessMm, 75);
}

TEST_F(ConstructionRegistryTest, WallPresets_HeavyMmConversion) {
	// Heavy preset is 0.30 m → 300 mm → 150 half
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* preset = ConstructionRegistry::Get().getThicknessPreset("Wood", "Heavy");
	ASSERT_NE(preset, nullptr);
	EXPECT_FLOAT_EQ(preset->thicknessMeters, 0.30F);
	EXPECT_EQ(preset->thicknessMm, 300);
	EXPECT_EQ(preset->halfThicknessMm, 150);
}

TEST_F(ConstructionRegistryTest, WallPresets_MultipliersPositive) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* wood = ConstructionRegistry::Get().getMaterial("Wood");
	ASSERT_NE(wood, nullptr);
	for (const auto& preset : wood->wallThicknesses) {
		EXPECT_GT(preset.costMultiplier, 0.0F) << "preset: " << preset.name;
		EXPECT_GT(preset.workMultiplier, 0.0F) << "preset: " << preset.name;
		EXPECT_GT(preset.hpMultiplier, 0.0F) << "preset: " << preset.name;
		EXPECT_GE(preset.insulation, 0.0F) << "preset: " << preset.name;
	}
}

TEST_F(ConstructionRegistryTest, WallPresets_GetThicknessPreset_Hit) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* p = ConstructionRegistry::Get().getThicknessPreset("Wood", "Standard");
	EXPECT_NE(p, nullptr);
}

TEST_F(ConstructionRegistryTest, WallPresets_GetThicknessPreset_MissMaterial) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	EXPECT_EQ(ConstructionRegistry::Get().getThicknessPreset("Stone", "Standard"), nullptr);
}

TEST_F(ConstructionRegistryTest, WallPresets_GetThicknessPreset_MissPresetName) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	EXPECT_EQ(ConstructionRegistry::Get().getThicknessPreset("Wood", "NonExistent"), nullptr);
}

TEST_F(ConstructionRegistryTest, WallPresets_GetWallMaterial_Hit) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	EXPECT_NE(ConstructionRegistry::Get().getWallMaterial("Wood"), nullptr);
}

TEST_F(ConstructionRegistryTest, WallPresets_GetWallMaterial_MissNoPresets) {
	// Stone has no wall presets, so getWallMaterial should return nullptr.
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	EXPECT_EQ(ConstructionRegistry::Get().getWallMaterial("Stone"), nullptr);
}

// ---------------------------------------------------------------------------
// Wall constraint tests
// ---------------------------------------------------------------------------

TEST_F(ConstructionRegistryTest, WallConstraints_Parsed) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto& c = ConstructionRegistry::Get().constraints();
	EXPECT_FLOAT_EQ(c.minSegmentLengthMeters, 0.5F);
	EXPECT_FLOAT_EQ(c.minWallJunctionAngleDegrees, 30.0F);
	EXPECT_FLOAT_EQ(c.minParallelClearanceMeters, 0.8F);
}

TEST_F(ConstructionRegistryTest, WallConstraints_MmMirrors) {
	// 0.5 m → 500 mm, 0.8 m → 800 mm
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto& c = ConstructionRegistry::Get().constraints();
	EXPECT_EQ(c.minSegmentLengthMm, 500);
	EXPECT_EQ(c.minParallelClearanceMm, 800);
}

TEST_F(ConstructionRegistryTest, WallConstraints_ParallelClearanceGePathingClearance) {
	// minParallelClearance must be >= pathingClearance (0.7) or else colonists can't pass.
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto& c = ConstructionRegistry::Get().constraints();
	EXPECT_GE(c.minParallelClearanceMeters, c.pathingClearanceMeters);
}

// ---------------------------------------------------------------------------
// Negative-path: malformed wall preset rejected by validateConstruction
// ---------------------------------------------------------------------------

TEST_F(ConstructionRegistryTest, Validation_RejectsWallPresetWithZeroThickness) {
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionMaterials>
  <Foundation>
    <Material name="Wood">
      <costRatePerSquareMeter>2.0</costRatePerSquareMeter>
      <workRatePerSquareMeter>12.0</workRatePerSquareMeter>
      <hp>40.0</hp>
      <flammability>0.8</flammability>
      <beauty>1.0</beauty>
      <speedModifier>1.15</speedModifier>
      <pattern>
        <seed>1001</seed>
        <palette>
          <color>#C8915AFF</color>
        </palette>
      </pattern>
    </Material>
  </Foundation>
  <Wall>
    <Material name="Wood">
      <pattern><palette><color>#C8915AFF</color></palette></pattern>
      <Preset name="BadPreset">
        <!-- thicknessMeters intentionally zero → invalid -->
        <thicknessMeters>0.0</thicknessMeters>
        <costMultiplier>1.0</costMultiplier>
        <workMultiplier>1.0</workMultiplier>
        <hpMultiplier>1.0</hpMultiplier>
        <insulation>0.4</insulation>
      </Preset>
    </Material>
  </Wall>
</ConstructionMaterials>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(path));

	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadConstraints((std::filesystem::path(folder) / "constraints.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsWallPresetWithNegativeMultiplier) {
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionMaterials>
  <Foundation>
    <Material name="Wood">
      <costRatePerSquareMeter>2.0</costRatePerSquareMeter>
      <workRatePerSquareMeter>12.0</workRatePerSquareMeter>
      <hp>40.0</hp>
      <flammability>0.8</flammability>
      <beauty>1.0</beauty>
      <speedModifier>1.15</speedModifier>
      <pattern>
        <seed>1001</seed>
        <palette>
          <color>#C8915AFF</color>
        </palette>
      </pattern>
    </Material>
  </Foundation>
  <Wall>
    <Material name="Wood">
      <pattern><palette><color>#C8915AFF</color></palette></pattern>
      <Preset name="BadMultiplier">
        <thicknessMeters>0.2</thicknessMeters>
        <!-- negative workMultiplier → invalid -->
        <costMultiplier>1.0</costMultiplier>
        <workMultiplier>-1.0</workMultiplier>
        <hpMultiplier>1.0</hpMultiplier>
        <insulation>0.4</insulation>
      </Preset>
    </Material>
  </Wall>
</ConstructionMaterials>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(path));

	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadConstraints((std::filesystem::path(folder) / "constraints.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

// ---------------------------------------------------------------------------
// Opening type tests
// ---------------------------------------------------------------------------

TEST_F(ConstructionRegistryTest, Openings_DoorAndWindowLoad) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto* door = ConstructionRegistry::Get().getOpeningType("Door");
	ASSERT_NE(door, nullptr);
	EXPECT_EQ(door->name, "Door");
	EXPECT_EQ(door->material, "Wood");
	EXPECT_FLOAT_EQ(door->widthMeters, 0.9F);
	EXPECT_EQ(door->widthMm, 900);
	EXPECT_TRUE(door->pathable);
	EXPECT_GT(door->costItems, 0.0F);
	EXPECT_GT(door->workUnits, 0.0F);
	EXPECT_FLOAT_EQ(door->sillMeters, 0.0F);
	EXPECT_EQ(door->sillMm, 0);
	EXPECT_FLOAT_EQ(door->headMeters, 2.0F);
	EXPECT_EQ(door->headMm, 2000);

	const auto* window = ConstructionRegistry::Get().getOpeningType("Window");
	ASSERT_NE(window, nullptr);
	EXPECT_FLOAT_EQ(window->widthMeters, 0.6F);
	EXPECT_EQ(window->widthMm, 600);
	EXPECT_FALSE(window->pathable);
	EXPECT_FLOAT_EQ(window->sillMeters, 0.9F);
	EXPECT_EQ(window->sillMm, 900);
	EXPECT_EQ(window->headMm, 2000);
}

// A head stands in its wall: a wall lower than a type's head is refused, as is a sill under the ground or a head not
// above its sill.
TEST_F(ConstructionRegistryTest, WallHeightUnderAHeadIsRefused) {
	const std::filesystem::path folder = constructionConfigFolder();
	const auto					refused = [&](const std::string& wallHeight, const std::string& before, const std::string& after, const std::string& key) {
		 std::ifstream shipped(folder / "materials.xml");
		 std::string   xml((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
		 if (!before.empty()) {
			 const std::size_t found = xml.find(before);
			 ASSERT_NE(found, std::string::npos) << before;
			 xml.replace(found, before.size(), after);
		 }
		 ConstructionRegistry::Get().clear();
		 ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(writeTempFile(xml, ".xml"))) << key;
		 ASSERT_TRUE(ConstructionRegistry::Get().loadConstraints(writeTempFile(
			 "<?xml version=\"1.0\"?>\n<ConstructionConstraints><wallHeightMeters>" + wallHeight + "</wallHeightMeters></ConstructionConstraints>", ".xml"
		 )));
		 ConstructionRegistry::Get().loadSnapping((folder / "snapping.xml").string());
		 EXPECT_FALSE(ConfigValidator::validateConstruction()) << key;
		 EXPECT_TRUE(errorMentions(key)) << "no validation error names " << key;
		 ConfigValidator::clearErrors();
	};
	refused("1.9", "", "", "'Door' headMeters must be at most wallHeightMeters");
	refused("1.9", "", "", "'Window' headMeters must be at most wallHeightMeters");
	refused("2.5", "<sillMeters>0.9</sillMeters>", "<sillMeters>-0.1</sillMeters>", "'Window' sillMeters must be 0 or more");
	refused("2.5", "<sillMeters>0.9</sillMeters>", "<sillMeters>2.0</sillMeters>", "'Window' headMeters must be above its sillMeters");
	refused("2.5", "<headMeters>2.0</headMeters>", "<headMeters>0</headMeters>", "'Door' headMeters must be above its sillMeters");
	// A type that leaves one out is refused, a door's sill of 0 included: a window with no sill would stand on the ground.
	refused("2.5", "<sillMeters>0.9</sillMeters>", "", "'Window' has no sillMeters");
	refused("2.5", "<sillMeters>0</sillMeters>", "", "'Door' has no sillMeters");
	refused("2.5", "<sillMeters>0</sillMeters>\n      <headMeters>2.0</headMeters>", "<sillMeters>0</sillMeters>", "'Door' has no headMeters");

	// A wall exactly as tall as the heads takes them.
	ConstructionRegistry::Get().clear();
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials((folder / "materials.xml").string()));
	ASSERT_TRUE(ConstructionRegistry::Get().loadConstraints(writeTempFile(
		"<?xml version=\"1.0\"?>\n<ConstructionConstraints><wallHeightMeters>2.0</wallHeightMeters></ConstructionConstraints>", ".xml"
	)));
	ConstructionRegistry::Get().loadSnapping((folder / "snapping.xml").string());
	EXPECT_TRUE(ConfigValidator::validateConstruction());
}

TEST_F(ConstructionRegistryTest, Openings_ListHasTwoTypesInOrder) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));

	const auto& types = ConstructionRegistry::Get().openingTypes();
	ASSERT_EQ(types.size(), 2u);
	// Load order is stable (matches XML order): Door first, Window second.
	EXPECT_EQ(types[0].name, "Door");
	EXPECT_EQ(types[1].name, "Window");
}

TEST_F(ConstructionRegistryTest, Openings_UnknownTypeIsNull) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	EXPECT_EQ(ConstructionRegistry::Get().getOpeningType("Skylight"), nullptr);
}

// The shipped door and window thicknesses: thinnest first, each no thicker than the thinnest wall, so
// every one of them fits every wall.
TEST_F(ConstructionRegistryTest, DefaultThicknessNamesAPreset) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	const ConstructionRegistry& registry = ConstructionRegistry::Get();

	const auto& thicknesses = registry.openingThicknesses();
	ASSERT_EQ(thicknesses.size(), 3u);
	EXPECT_EQ(thicknesses[0].name, "Thin");
	EXPECT_EQ(thicknesses[0].thicknessMm, 50);
	EXPECT_EQ(thicknesses[1].name, "Regular");
	EXPECT_FLOAT_EQ(thicknesses[1].thicknessMeters, 0.08F);
	EXPECT_EQ(thicknesses[1].thicknessMm, 80);
	EXPECT_EQ(thicknesses[1].halfThicknessMm, 40);
	EXPECT_EQ(thicknesses[2].name, "Thick");
	EXPECT_EQ(thicknesses[2].thicknessMm, 120);

	EXPECT_EQ(registry.defaultOpeningThickness(), "Regular");
	ASSERT_NE(registry.getOpeningThickness(registry.defaultOpeningThickness()), nullptr);
	EXPECT_EQ(registry.getOpeningThickness(registry.defaultOpeningThickness())->thicknessMm, 80);
	EXPECT_EQ(registry.getOpeningThickness("Standard"), nullptr);

	EXPECT_TRUE(ConfigValidator::validateConstruction());
	EXPECT_LE(thicknesses.back().thicknessMm, registry.getThicknessPreset("Wood", "Light")->thicknessMm);
}

TEST_F(ConstructionRegistryTest, OpeningThicknessRejectionRows) {
	const auto thickness = [](const std::string& name, const std::string& meters) {
		return "<Thickness name=\"" + name + "\"><thicknessMeters>" + meters + "</thicknessMeters></Thickness>";
	};
	expectOpeningThicknessRejected("Regular", "", "Opening has no <Thickness> preset");
	expectOpeningThicknessRejected("Thin", thickness("Thin", "0.05") + thickness("Thin", "0.08"), "'Thin' is used more than once");
	expectOpeningThicknessRejected("Thin", thickness("Thin", "0.05") + thickness("Standard", "0.08"), "'Standard' is also a wall preset of material 'Wood'");
	expectOpeningThicknessRejected("Thin", thickness("Thin", "0"), "'Thin' thicknessMeters must be above 0 and at most the thickest wall preset");
	// The thickest shipped wall is Heavy, 0.30 m: a thicker door fits no wall.
	expectOpeningThicknessRejected("Thin", thickness("Thin", "0.05") + thickness("Vault", "0.31"), "'Vault' thicknessMeters must be above 0 and at most the thickest wall preset");
	expectOpeningThicknessRejected("Thin", thickness("Regular", "0.08") + thickness("Thin", "0.05"), "'Thin' thicknessMeters must be above the preset before it");
	expectOpeningThicknessRejected("Medium", thickness("Thin", "0.05"), "Opening defaultThickness 'Medium' names no <Thickness> preset");
	expectOpeningThicknessRejected("", thickness("Thin", "0.05"), "Opening defaultThickness '' names no <Thickness> preset");
}

TEST_F(ConstructionRegistryTest, Openings_ClearedOnClear) {
	ASSERT_TRUE(ConstructionRegistry::Get().load(constructionConfigFolder().string()));
	ASSERT_FALSE(ConstructionRegistry::Get().openingTypes().empty());

	ConstructionRegistry::Get().clear();
	EXPECT_TRUE(ConstructionRegistry::Get().openingTypes().empty());
	EXPECT_EQ(ConstructionRegistry::Get().getOpeningType("Door"), nullptr);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsOpeningWithMissingMaterial) {
	// An opening type referencing a material that does not exist must fail
	// validation (fail-fast on a dangling config reference).
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionMaterials>
  <Foundation>
    <Material name="Wood">
      <costRatePerSquareMeter>2.0</costRatePerSquareMeter>
      <workRatePerSquareMeter>12.0</workRatePerSquareMeter>
      <hp>40.0</hp>
      <flammability>0.8</flammability>
      <beauty>1.0</beauty>
      <speedModifier>1.15</speedModifier>
      <pattern>
        <seed>1001</seed>
        <palette>
          <color>#C8915AFF</color>
        </palette>
      </pattern>
    </Material>
  </Foundation>
  <Opening>
    <Type name="GhostDoor">
      <!-- references a material that was never defined -->
      <material>Adamantium</material>
      <widthMeters>0.9</widthMeters>
      <pathable>true</pathable>
      <costItems>3.0</costItems>
      <workUnits>60.0</workUnits>
    </Type>
  </Opening>
</ConstructionMaterials>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(path));

	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadConstraints((std::filesystem::path(folder) / "constraints.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsOpeningWithZeroWidth) {
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionMaterials>
  <Foundation>
    <Material name="Wood">
      <costRatePerSquareMeter>2.0</costRatePerSquareMeter>
      <workRatePerSquareMeter>12.0</workRatePerSquareMeter>
      <hp>40.0</hp>
      <flammability>0.8</flammability>
      <beauty>1.0</beauty>
      <speedModifier>1.15</speedModifier>
      <pattern>
        <seed>1001</seed>
        <palette>
          <color>#C8915AFF</color>
        </palette>
      </pattern>
    </Material>
  </Foundation>
  <Opening>
    <Type name="NoWidthDoor">
      <material>Wood</material>
      <!-- width omitted -> 0 -> invalid -->
      <pathable>true</pathable>
      <costItems>3.0</costItems>
      <workUnits>60.0</workUnits>
    </Type>
  </Opening>
</ConstructionMaterials>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(path));

	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadConstraints((std::filesystem::path(folder) / "constraints.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

TEST_F(ConstructionRegistryTest, Validation_RejectsDuplicateWallPresetNames) {
	std::string xml = R"(<?xml version="1.0"?>
<ConstructionMaterials>
  <Foundation>
    <Material name="Wood">
      <costRatePerSquareMeter>2.0</costRatePerSquareMeter>
      <workRatePerSquareMeter>12.0</workRatePerSquareMeter>
      <hp>40.0</hp>
      <flammability>0.8</flammability>
      <beauty>1.0</beauty>
      <speedModifier>1.15</speedModifier>
      <pattern>
        <seed>1001</seed>
        <palette>
          <color>#C8915AFF</color>
        </palette>
      </pattern>
    </Material>
  </Foundation>
  <Wall>
    <Material name="Wood">
      <pattern><palette><color>#C8915AFF</color></palette></pattern>
      <Preset name="Standard">
        <thicknessMeters>0.2</thicknessMeters>
        <costMultiplier>1.0</costMultiplier>
        <workMultiplier>1.0</workMultiplier>
        <hpMultiplier>1.0</hpMultiplier>
        <insulation>0.4</insulation>
      </Preset>
      <!-- Duplicate name: Standard appears twice → invalid -->
      <Preset name="Standard">
        <thicknessMeters>0.3</thicknessMeters>
        <costMultiplier>1.5</costMultiplier>
        <workMultiplier>1.5</workMultiplier>
        <hpMultiplier>1.4</hpMultiplier>
        <insulation>0.6</insulation>
      </Preset>
    </Material>
  </Wall>
</ConstructionMaterials>)";

	std::string path = writeTempFile(xml, ".xml");
	ASSERT_TRUE(ConstructionRegistry::Get().loadMaterials(path));

	std::string folder = constructionConfigFolder().string();
	ConstructionRegistry::Get().loadConstraints((std::filesystem::path(folder) / "constraints.xml").string());
	ConstructionRegistry::Get().loadSnapping((std::filesystem::path(folder) / "snapping.xml").string());

	EXPECT_FALSE(ConfigValidator::validateConstruction());
	EXPECT_GT(ConfigValidator::getErrorCount(), 0);
}

// The rounding increment comes from the zoom in discrete bands: inside each band and exactly on each
// band's start, the band's own increment, never one in between.
TEST(SnappingAtScale, TheLengthIncrementComesFromTheBandTheScaleIsIn) {
	const SnappingConfig snapping;
	const struct {
		float pixelsPerMeter;
		float increment;
	} cases[] = {
		{2.0F, 5.0F},
		{5.99F, 5.0F},
		{6.0F, 1.0F},
		{8.0F, 1.0F},
		{15.99F, 1.0F},
		{16.0F, 0.5F},
		{24.0F, 0.5F},
		{40.0F, 0.5F},
		{47.99F, 0.5F},
		{48.0F, 0.1F},
		{160.0F, 0.1F},
	};
	for (const auto& [pixelsPerMeter, increment] : cases) {
		EXPECT_FLOAT_EQ(lengthIncrementAt(snapping, pixelsPerMeter), increment) << pixelsPerMeter << " px per metre";
		EXPECT_FLOAT_EQ(snappingAtScale(snapping, pixelsPerMeter).lengthIncrementMeters, increment) << pixelsPerMeter;
	}
}

// Each catch distance is the same on screen at every zoom: its pixels over the scale. At the tuning
// scale the engine gets the prototype's metres exactly, the struct's own defaults.
TEST(SnappingAtScale, CatchDistancesAreTheSamePixelsAtEveryZoom) {
	const SnappingConfig snapping;
	for (const float pixelsPerMeter : {8.0F, 24.0F, 64.0F}) {
		SCOPED_TRACE(pixelsPerMeter);
		const SnappingConfig scaled = snappingAtScale(snapping, pixelsPerMeter);
		EXPECT_FLOAT_EQ(scaled.vertexSnapRadiusMeters * pixelsPerMeter, 16.0F);
		EXPECT_FLOAT_EQ(scaled.edgeSnapRadiusMeters * pixelsPerMeter, 12.0F);
		EXPECT_FLOAT_EQ(scaled.guideToleranceMeters * pixelsPerMeter, 12.0F);
		EXPECT_FLOAT_EQ(scaled.originCloseRadiusMeters * pixelsPerMeter, 20.0F);
		EXPECT_FLOAT_EQ(scaled.guideCrossingRadiusMeters * pixelsPerMeter, 40.0F);
		EXPECT_FLOAT_EQ(scaled.commonLengthCatchMeters * pixelsPerMeter, 12.0F);
		EXPECT_FLOAT_EQ(scaled.itemAlignRangeMeters, 2.0F) << "a world distance";
		EXPECT_FLOAT_EQ(scaled.guideRangeMeters, 8.0F) << "a world distance";
		EXPECT_FLOAT_EQ(scaled.commonLengthMergeMeters, 0.05F) << "a world distance";
	}
	const SnappingConfig tuned = snappingAtScale(snapping, kSnapTuningPixelsPerMeter);
	EXPECT_FLOAT_EQ(tuned.vertexSnapRadiusMeters, snapping.vertexSnapRadiusMeters);
	EXPECT_FLOAT_EQ(tuned.edgeSnapRadiusMeters, snapping.edgeSnapRadiusMeters);
	EXPECT_FLOAT_EQ(tuned.guideToleranceMeters, snapping.guideToleranceMeters);
	EXPECT_FLOAT_EQ(tuned.originCloseRadiusMeters, snapping.originCloseRadiusMeters);
	EXPECT_FLOAT_EQ(tuned.guideCrossingRadiusMeters, snapping.guideCrossingRadiusMeters);
	EXPECT_FLOAT_EQ(tuned.commonLengthCatchMeters, snapping.commonLengthCatchMeters);
}

// A scale with no meaning (zero, negative, NaN) reads as the tuning scale for the catches and the rounding alike.
TEST(SnappingAtScale, AScaleWithNoMeaningReadsAsTheTuningScale) {
	const SnappingConfig snapping;
	const SnappingConfig tuned = snappingAtScale(snapping, kSnapTuningPixelsPerMeter);
	for (const float pixelsPerMeter : {0.0F, -8.0F, std::numeric_limits<float>::quiet_NaN()}) {
		SCOPED_TRACE(pixelsPerMeter);
		const SnappingConfig scaled = snappingAtScale(snapping, pixelsPerMeter);
		EXPECT_FLOAT_EQ(scaled.vertexSnapRadiusMeters, tuned.vertexSnapRadiusMeters);
		EXPECT_FLOAT_EQ(scaled.originCloseRadiusMeters, tuned.originCloseRadiusMeters);
		EXPECT_FLOAT_EQ(scaled.lengthIncrementMeters, tuned.lengthIncrementMeters);
	}
}
