// Tests for AssetValidator: load-time asset definition checks.

#include "assets/AssetValidator.h"

#include "assets/AssetRegistry.h"
#include "assets/NamedFiles.h"
#include "assets/SvgPaths.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace assets;
using svg_paths::repeated;

namespace {

	namespace fs = std::filesystem;

	// A throwaway asset tree under the temp dir, cleaned up on destruction.
	struct TempAssets {
		test_support::TempFolder temporary{"asset-validator"};
		fs::path				 root = temporary.path();

		// Write <folder>/<xmlName>.xml (xmlName defaults to the folder name).
		void writeXml(const std::string& folder, const std::string& body, const std::string& xmlName = "") {
			const fs::path dir = root / folder;
			fs::create_directories(dir);
			const std::string name = xmlName.empty() ? folder : xmlName;
			std::ofstream(dir / (name + ".xml")) << body;
		}

		void writeFile(const std::string& relPath, const std::string& content) {
			const fs::path p = root / relPath;
			fs::create_directories(p.parent_path());
			std::ofstream(p) << content;
		}
	};

	std::string oneDef(const std::string& inner) {
		return "<AssetDefinitions><AssetDef>" + inner + "</AssetDef></AssetDefinitions>";
	}

	bool hasIssue(const ValidationReport& r, Severity sev, const std::string& field) {
		for (const auto& i : r.issues) {
			if (i.severity == sev && i.field == field) {
				return true;
			}
		}
		return false;
	}

	bool hasMessageContaining(const ValidationReport& r, Severity sev, const std::string& substr) {
		for (const auto& i : r.issues) {
			if (i.severity == sev && i.message.find(substr) != std::string::npos) {
				return true;
			}
		}
		return false;
	}

} // namespace

TEST(AssetValidatorTest, CleanSimpleDefHasNoErrors) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath>"));
	t.writeFile("Stone/stone.svg", "<svg/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_EQ(r.errorCount(), 0);
	EXPECT_FALSE(r.hasErrors());
}

TEST(AssetValidatorTest, APoleIsNorthOrSouth) {
	const auto report = [](const std::string& pole) {
		TempAssets t;
		t.writeXml("Rock", oneDef("<defName>Rock</defName><assetType>simple</assetType><placement><pole>" + pole + "</pole></placement>"));
		return AssetValidator::validate(t.root, "");
	};
	EXPECT_FALSE(hasIssue(report("north"), Severity::Error, "pole"));
	EXPECT_FALSE(hasIssue(report("south"), Severity::Error, "pole"));
	EXPECT_TRUE(hasIssue(report("east"), Severity::Error, "pole"));
}

// An <item> with no <stackSize> stacks to 1, as one that says so does.
TEST(AssetValidatorTest, FurnitureIsNoItemThatStacksToOne) {
	const auto report = [](const std::string& item) {
		TempAssets t;
		t.writeXml("Shelf", oneDef("<defName>Shelf</defName><assetType>simple</assetType><category>Furniture</category>" + item));
		return AssetValidator::validate(t.root, "");
	};
	EXPECT_TRUE(hasIssue(report("<item><stackSize>1</stackSize></item>"), Severity::Error, "stackSize"));
	EXPECT_TRUE(hasIssue(report("<item><mass>5</mass></item>"), Severity::Error, "stackSize"));
	EXPECT_FALSE(hasIssue(report(""), Severity::Error, "stackSize"));
}

TEST(AssetValidatorTest, AToolStacksToOne) {
	const auto refused = [](const std::string& body) {
		TempAssets t;
		t.writeXml("Thing", oneDef("<defName>Thing</defName>" + body));
		return hasIssue(AssetValidator::validate(t.root, ""), Severity::Error, "stackSize");
	};
	const std::string two = "<item><stackSize>2</stackSize></item>";
	EXPECT_TRUE(refused("<assetType>simple</assetType><category>Tool</category>" + two));
	EXPECT_TRUE(refused("<assetType>simple</assetType><toolType>Axe</toolType>" + two));
	EXPECT_FALSE(refused("<assetType>simple</assetType><category>RawMaterial</category>" + two));
	EXPECT_FALSE(refused("<assetType>simple</assetType><category>Tool</category><item><stackSize>1</stackSize></item>"));
}

TEST(AssetValidatorTest, MissingSvgIsError) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath>"));

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_TRUE(hasIssue(r, Severity::Error, "svgPath"));
}

TEST(AssetValidatorTest, MissingScriptIsError) {
	TempAssets t;
	t.writeXml("Tree", oneDef("<defName>Tree</defName><assetType>procedural</assetType><generator><scriptPath>tree.lua</scriptPath></generator>"));

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_TRUE(hasIssue(r, Severity::Error, "scriptPath"));
}

TEST(AssetValidatorTest, DuplicateDefNameIsError) {
	TempAssets t;
	t.writeXml("StoneA", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>a.svg</svgPath>"));
	t.writeFile("StoneA/a.svg", "<svg/>");
	t.writeXml("StoneB", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>b.svg</svgPath>"));
	t.writeFile("StoneB/b.svg", "<svg/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_TRUE(hasIssue(r, Severity::Error, "defName"));
}

TEST(AssetValidatorTest, NameFolderMismatchIsWarning) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath>"), "Different");
	t.writeFile("Stone/stone.svg", "<svg/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_TRUE(hasMessageContaining(r, Severity::Warning, "does not match its folder"));
}

TEST(AssetValidatorTest, ReferencedMotionFileIsNotAnOrphan) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath><motion>clips.motion.xml</motion>"));
	t.writeFile("Stone/stone.svg", "<svg/>");
	t.writeFile("Stone/clips.motion.xml", "<Motion/>");
	t.writeFile("Stone/stray.xml", "<Motion/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	int					   mismatches = 0;
	for (const auto& issue : r.issues) {
		if (issue.message.find("does not match its folder") != std::string::npos) {
			++mismatches;
			EXPECT_NE(issue.context.find("stray.xml"), std::string::npos);
		}
	}
	EXPECT_EQ(mismatches, 1);
}

TEST(AssetValidatorTest, ACreatureFoldersConfigIsCheckedByItsOwnFinder) {
	TempAssets t;
	t.writeXml("creatures/Cow", oneDef("<defName>Cow</defName><assetType>simple</assetType><svgPath>cow.svg</svgPath>"), "Cow");
	t.writeFile("creatures/Cow/cow.svg", "<svg/>");
	for (const char* root : {"Mood", "Memory", "Traits", "Attributes"}) {
		t.writeFile(std::string("creatures/Cow/") + root + ".config.xml", std::string("<") + root + "/>");
	}
	t.writeFile("Stone/mood.xml", "<Mood/>");

	const auto mismatches = [](const ValidationReport& report) {
		std::vector<std::string> flagged;
		for (const auto& issue : report.issues) {
			if (issue.message.find("does not match its folder") != std::string::npos) {
				flagged.push_back(fs::path(issue.context).filename().string());
			}
		}
		return flagged;
	};
	const ValidationReport clean = AssetValidator::validate(t.root, "");
	EXPECT_EQ(clean.errorCount(), 0);
	EXPECT_EQ(mismatches(clean), (std::vector<std::string>{"mood.xml"})) << "only the file outside a creature folder";

	t.writeFile("creatures/Cow/broken.xml", "<Mood>");
	const ValidationReport	 broken = AssetValidator::validate(t.root, "");
	std::vector<std::string> errors;
	for (const auto& issue : broken.issues) {
		if (issue.severity == Severity::Error) {
			errors.push_back(issue.defName + " | " + issue.message);
		}
	}
	ASSERT_EQ(errors.size(), 1U) << ::testing::PrintToString(errors);
	EXPECT_EQ(errors.front().rfind("Cow | [creatures] broken.xml: not readable XML: ", 0), 0U) << errors.front();
	EXPECT_EQ(mismatches(broken), (std::vector<std::string>{"mood.xml"})) << "and never also as a stray file";
}

TEST(AssetValidatorTest, ACreatureFolderWithOnlyItsDefinitionAndArtIsClean) {
	TempAssets t;
	t.writeXml("creatures/Deer", oneDef("<defName>Deer</defName><assetType>simple</assetType><svgPath>deer.svg</svgPath>"), "Deer");
	t.writeFile("creatures/Deer/deer.svg", "<svg/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_EQ(r.errorCount(), 0);
	EXPECT_FALSE(hasMessageContaining(r, Severity::Warning, "does not match its folder"));
}

TEST(AssetValidatorTest, ACreatureFolderWithoutAReadableDefinitionGetsOnlyTheWalksMessages) {
	TempAssets t;
	t.writeFile("creatures/Ghost/mood.xml", "<Mood/>");
	const ValidationReport noDefinition = AssetValidator::validate(t.root, "");
	EXPECT_EQ(noDefinition.errorCount(), 0) << "no finder ran on a folder with no definition";
	EXPECT_TRUE(hasMessageContaining(noDefinition, Severity::Warning, "does not match its folder")) << "walked as any folder";

	TempAssets broken;
	broken.writeXml("creatures/Cow", "<AssetDefinitions><AssetDef>", "Cow");
	broken.writeFile("creatures/Cow/herd.xml", "<Herd/>");
	const ValidationReport r = AssetValidator::validate(broken.root, "");
	ASSERT_EQ(r.issues.size(), 1U) << "one fault, one message";
	EXPECT_EQ(r.issues.front().severity, Severity::Error);
	EXPECT_NE(r.issues.front().message.find("XML parse error"), std::string::npos) << r.issues.front().message;
	EXPECT_EQ(r.issues.front().message.find("[creatures]"), std::string::npos) << "the walk's own message, not the finder's";
}

TEST(AssetValidatorTest, OnlyAFolderDirectlyUnderTheRootsCreaturesIsACreature) {
	TempAssets t;
	t.writeXml("flora/creatures/Bush", oneDef("<defName>Bush</defName><assetType>simple</assetType><svgPath>bush.svg</svgPath>"), "Bush");
	t.writeFile("flora/creatures/Bush/bush.svg", "<svg/>");
	t.writeFile("flora/creatures/Bush/mood.xml", "<Mood/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_EQ(r.errorCount(), 0) << "no creature check ran on it";
	EXPECT_TRUE(hasMessageContaining(r, Severity::Warning, "does not match its folder"));
}

TEST(AssetValidatorTest, IgnoredVariationIsWarning) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath><variation><color/></variation>"));
	t.writeFile("Stone/stone.svg", "<svg/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_TRUE(hasIssue(r, Severity::Warning, "variation"));
}

TEST(AssetValidatorTest, VariantCountInRenderingIsWarning) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath><rendering><variantCount>4</variantCount></rendering>"));
	t.writeFile("Stone/stone.svg", "<svg/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_TRUE(hasIssue(r, Severity::Warning, "variantCount"));
}

TEST(AssetValidatorTest, UnknownAssetTypeIsWarning) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>bogus</assetType><svgPath>stone.svg</svgPath>"));
	t.writeFile("Stone/stone.svg", "<svg/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_TRUE(hasIssue(r, Severity::Warning, "assetType"));
}

TEST(AssetValidatorTest, OrphanSvgIsWarning) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath>"));
	t.writeFile("Stone/stone.svg", "<svg/>");
	t.writeFile("Stone/leftover.svg", "<svg/>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	EXPECT_TRUE(hasMessageContaining(r, Severity::Warning, "orphan"));
}

namespace {

	// Write assets/<folder>/<folder>.xml as a procedural ground def (defName Ground_<folder>).
	void addGround(TempAssets& t, const std::string& folder, const std::string& extra) {
		t.writeXml(folder, oneDef("<defName>Ground_" + folder + "</defName><role>ground</role><assetType>procedural</assetType>" + extra));
	}

	// A tree with a ground def for every land surface (each one is required): Grass carries xtra, the rest
	// only their surface.
	ValidationReport validateGround(const std::string& extra) {
		TempAssets t;
		addGround(t, "Grass", extra);
		for (const char* other : {"Dirt", "Sand", "Rock", "Snow", "Mud", "GrassTall", "GrassShort", "GrassMeadow"}) {
			addGround(t, other, std::string("<surface>") + other + "</surface>");
		}
		return AssetValidator::validate(t.root, "");
	}

} // namespace

TEST(AssetValidatorTest, GroundDefWithDefaultsIsClean) {
	const ValidationReport r = validateGround("<surface>Grass</surface>");
	EXPECT_FALSE(hasIssue(r, Severity::Error, "surface"));
	EXPECT_EQ(r.errorCount(), 0);
	EXPECT_FALSE(hasIssue(r, Severity::Error, "assetType"));
	EXPECT_FALSE(hasIssue(r, Severity::Warning, "role")) << "ground is a known role";
}

namespace {

	// A 4 m tile in meters: a base and a pebble drawn from 32 px/m, with `inner` after them.
	std::string tileSvg(const std::string& inner = "", const std::string& viewBox = "viewBox=\"0 0 4 4\"") {
		return "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"512\" height=\"512\" " + viewBox +
			   ">\n<rect width=\"4\" height=\"4\" fill=\"#806040\"/>\n<circle cx=\"1\" cy=\"1\" r=\"0.1\" fill=\"#999999\" "
			   "data-lod=\"32\"/>\n" +
			   inner + "</svg>\n";
	}

	// validateGround with Grass an SVG def (assetType simple) of `svgCount` copies of `svg`, plus `extra`.
	ValidationReport validateSvgGround(const std::string& svg, int svgCount = 2, const std::string& extra = "") {
		TempAssets	t;
		std::string paths;
		for (int i = 0; i < svgCount; ++i) {
			const std::string name = "tile" + std::to_string(i) + ".svg";
			paths += "<svgPath>" + name + "</svgPath>";
			t.writeFile("Grass/" + name, svg);
		}
		t.writeXml(
			"Grass",
			oneDef(
				"<defName>Ground_Grass</defName><role>ground</role><surface>Grass</surface><assetType>simple</assetType>" + paths + extra
			)
		);
		for (const char* other : {"Dirt", "Sand", "Rock", "Snow", "Mud", "GrassTall", "GrassShort", "GrassMeadow"}) {
			addGround(t, other, std::string("<surface>") + other + "</surface>");
		}
		return AssetValidator::validate(t.root, "");
	}

} // namespace

TEST(AssetValidatorTest, SvgGroundDefIsClean) {
	// What sits in <defs> is never drawn, so a <use> or <text> there is no error.
	const ValidationReport r = validateSvgGround(tileSvg(
		"<defs><text>note</text><use href=\"#a\"/></defs>\n"
		"<g data-lod=\"16\" data-height=\"0.4\"><path d=\"M 3.9 2 C 4.3 2 4.3 2.4 3.9 2.4 Z\" fill=\"#405020\" data-height=\"0.9\"/></g>\n"
	));
	EXPECT_EQ(r.errorCount() + r.warningCount(), 0);
	EXPECT_EQ(validateSvgGround(tileSvg(), 2, "<variantCount>2</variantCount>").errorCount(), 0) << "a variantCount that matches";
}

TEST(AssetValidatorTest, AnSvgGroundTileMayHoldMoreVerticesThanOneMesh) {
	EXPECT_EQ(validateSvgGround(tileSvg(repeated("<path d=\"M0 0H1V1Z\"/>\n", 22000)), 1).errorCount(), 0);
}

TEST(AssetValidatorTest, SvgGroundDefsVariantsAreItsSvgs) {
	EXPECT_TRUE(hasMessageContaining(validateSvgGround(tileSvg(), 0), Severity::Error, "needs one or more <svgPath>s"));
	EXPECT_TRUE(hasIssue(validateSvgGround(tileSvg(), 2, "<variantCount>3</variantCount>"), Severity::Error, "variantCount"));
	EXPECT_TRUE(hasIssue(validateSvgGround(tileSvg(), 33), Severity::Error, "variantCount"));
	EXPECT_EQ(validateSvgGround(tileSvg(), 32).errorCount(), 0);
	EXPECT_TRUE(hasMessageContaining(validateSvgGround(tileSvg(), 1, "<svgPath></svgPath>"), Severity::Error, "empty <svgPath>"))
		<< "an empty path is a variant that can never load";
}

TEST(AssetValidatorTest, SvgGroundDefRejectsWhatTheBakeCantDraw) {
	const std::vector<std::pair<std::string, std::string>> cases{
		{tileSvg("", "viewBox=\"0 0 8 8\""), "viewBox=\"0 0 8 8\" must be \"0 0 4 4\""},
		{tileSvg("", ""), "no viewBox"},
		{tileSvg("<g data-lod=\"-1\"><rect width=\"1\" height=\"1\"/></g>\n"), "data-lod=\"-1\""},
		{tileSvg("<rect width=\"1\" height=\"1\" data-lod=\"fine\"/>\n"), "data-lod=\"fine\""},
		{tileSvg("<g data-height=\"1.5\"><rect width=\"1\" height=\"1\"/></g>\n"), "data-height=\"1.5\""},
		{tileSvg("<rect width=\"1\" height=\"1\" data-height=\"-0.1\"/>\n"), "data-height=\"-0.1\""},
		{tileSvg("<rect id=\"rim\" width=\"1\" height=\"1\" fill=\"#000\" stroke=\"#fff\" stroke-width=\"0.05\"/>\n"),
		 "<rect id=\"rim\"> on line 4 has a stroke"},
		{tileSvg(
			 "<defs><linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"#000\"/><stop offset=\"1\" "
			 "stop-color=\"#fff\"/></linearGradient></defs>\n"
			 "<rect width=\"1\" height=\"1\" fill=\"url(#g)\"/>\n"
		 ),
		 "fills with a gradient"},
		{tileSvg("<path d=\"M 0 0 H 2 V 2 H 0 Z M 0.5 0.5 H 1 V 1 H 0.5 Z\" fill=\"#000\"/>\n"), "has 2 outlines"},
		{tileSvg("<text x=\"1\" y=\"1\">moss</text>\n"), "<text> on line 4 is never drawn"},
		{tileSvg("<rect width=\"1\" height=\"1\" clip-path=\"url(#c)\"/>\n"), "has a clip-path"},
		{tileSvg("<rect width=\"1\" height=\"1\" style=\"fill:#000; mask : url(#m)\"/>\n"), "has a mask"},
		{tileSvg("<use href=\"#a\"/>\n"), "<use> on line 4 is never drawn"},
		{tileSvg("<image href=\"a.png\" width=\"1\" height=\"1\"/>\n"), "<image> on line 4 is never drawn"},
		{tileSvg("<svg width=\"1\" height=\"1\"><rect width=\"1\" height=\"1\"/></svg>\n"), "is a nested <svg>"},
		{tileSvg("<style>.a{fill:#000}</style>\n<rect class=\"a\" width=\"1\" height=\"1\"/>\n"), "is a style sheet"},
		{tileSvg("<rect width=\"1\" height=\"1\" fill=\"url(#none)\"/>\n"), "draws nothing"},
		{tileSvg("<rect width=\"1\" height=\"1\" filter=\"url(#blur)\"/>\n"), "has a filter"},
		{tileSvg("<path d=\"M 0 0 H 1e39 V 1 Z\" fill=\"#000\"/>\n"), "has a point at (inf"},
		{tileSvg("<path d=\"M 0 0 H 500 V 1 Z\" fill=\"#000\"/>\n"), "outside (-100, -100) to (104, 104)"},
		{tileSvg(repeated("<g>", 20000) + repeated("</g>", 20000)), "nests elements more than 128 deep"},
		{tileSvg("<path d=\"" + svg_paths::star(1001, 4.0) + "\" fill=\"#000\"/>\n"), "crosses or touches itself more than"},
		{tileSvg("<path d=\"" + svg_paths::comb(8194, 4.0) + "\" fill=\"#000\"/>\n"), "a shape that flattens into more than 8192 points"},
		{tileSvg("<path d=\"" + svg_paths::comb(4000, 4.0) + "\" fill=\"#000\"/>\n"), "filled shapes whose points, squared and added up, pass 14913080"},
		{tileSvg(std::string(1'000'000, ' ')), "is over 1000000 bytes"},
		{"<svg viewBox=\"0 0 4 4\"><rect></svg>", "not well-formed XML"},
		{"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 4 4\"/>", "draws no shapes"},
	};
	for (const auto& [svg, message] : cases) {
		const ValidationReport r = validateSvgGround(svg, 1);
		EXPECT_TRUE(hasIssue(r, Severity::Error, "svgPath")) << message;
		EXPECT_TRUE(hasMessageContaining(r, Severity::Error, message)) << message;
		EXPECT_EQ(r.errorCount(), 1) << message;
	}
}

TEST(AssetValidatorTest, ASimpleDefsDrawingPastItsLimitsIsAnErrorOfTheLoad) {
	const auto drawing = [](const std::string& inner) { return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 4 4\">" + inner + "</svg>"; };
	const auto path = [&drawing](const std::string& data) { return drawing("<path d=\"" + data + "\" fill=\"#000\"/>"); };
	const std::string square = "<rect width=\"4\" height=\"4\" fill=\"#000\"/>";

	const std::vector<std::pair<std::string, std::string>> cases{
		{path("M0 0 L1e39 0 L0 4 Z"), "has a point at (inf"},
		// Finite, and what the tessellator reads out of bounds on.
		{path("M0 0 H3e30 V3e30 H1e30 V-1e30 H2e30 V1e29 H0 Z"), "has a point at (1e+30, 0) units"},
		{drawing("<g transform=\"scale(1e39)\">" + square + "</g>"), "units from its corner, outside (-100000, -100000) to (100000, 100000)"},
		{drawing("<rect width=\"4\" height=\"4\" fill=\"#000\" stroke=\"#fff\" stroke-width=\"1e30\"/>"), "has a stroke 1e+30 units wide"},
		{path("M0 0" + repeated(" C9000 9000 -9000 9000 0 0", 1000)), "has a shape that flattens into more than 8192 points"},
		{drawing(repeated("<circle cx=\"2\" cy=\"2\" r=\"90000\" fill=\"#000\" stroke=\"#fff\"/>", 100)), "tessellate into more than 65535 vertices"},
		{path(svg_paths::star(1001, 4.0)), "has an outline of 1001 points that crosses or touches itself more than 64534 times"},
		// Few enough crossings for the mesh, and too many for the time each takes on an outline this long.
		{path(svg_paths::comb(6000, 4.0) + "M1.5 -1h.01v6h-.01Z M2 -1h.01v6h-.01Z M2.5 -1h.01v6h-.01Z"),
		 "has an outline of 6012 points that crosses or touches itself more than 16312 times"},
		{path(svg_paths::overItself(1000, 4.0)), "has an outline of 1000 points that crosses or touches itself more than"},
		{path(svg_paths::comb(8194, 4.0)), "has a shape that flattens into more than 8192 points"},
		{drawing(repeated("<path d=\"" + svg_paths::comb(6000, 4.0) + "\" fill=\"#000\"/>", 4)), "has filled shapes whose points, squared and added up, pass 134217728"},
		{drawing(repeated("<g>", 100000) + square + repeated("</g>", 100000)), "nests elements more than 128 deep"},
		{drawing(square + std::string(1'000'000, ' ')), "is over 1000000 bytes"},
		{drawing("<linearGradient id=\"g\">" + repeated("<stop/>", 1024) + "</linearGradient>" + square), "has 1025 gradients and stops, past the 1024"},
		// NanoSVG reads elements out of a comment past its first '>'.
		{drawing("<!-- > <linearGradient id=\"g\">" + repeated("<stop/>", 1024) + "</linearGradient> -->" + square), "has 1025 gradients and stops"},
		{drawing("<linearGradient id=\"g\">" + repeated("<stop/>", 999) + "</linearGradient>" + repeated("<rect width=\"4\" height=\"4\" fill=\"url(#g)\"/>", 1001)),
		 "has 1001 shapes and 1000 gradients and stops, which multiplied pass 1000000"},
		{drawing(
			 "<defs><linearGradient id=\"g\" gradientUnits=\"userSpaceOnUse\" x1=\"0\" y1=\"0\" x2=\"1e39\" y2=\"0\"><stop offset=\"0\" "
			 "stop-color=\"#000\"/><stop offset=\"1\" stop-color=\"#fff\"/></linearGradient></defs><rect width=\"4\" height=\"4\" fill=\"url(#g)\"/>"
		 ),
		 "has a gradient on a shape with no id whose transform isn't finite"},
		{path("M0 0 H90000 V0.01 H0 Z"), "m from its pivot at a worldHeight of 1.0"},
		{drawing(""), "draws no shapes"},
		{"<svg><rect></svg>", "not well-formed XML"},
	};
	AssetRegistry& registry = AssetRegistry::Get();
	for (const auto& [svg, message] : cases) {
		SCOPED_TRACE(message);
		TempAssets t;
		t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath>"));
		t.writeFile("Stone/stone.svg", svg);
		registry.clearDefinitions();
		registry.loadDefinitionsFromFolder(t.root.string(), AssetChecks::Game);
		const ValidationReport& r = registry.getValidationReport();
		EXPECT_EQ(r.errorCount(), 1);
		ASSERT_FALSE(r.issues.empty());
		EXPECT_EQ(r.issues.front().defName, "Stone");
		EXPECT_EQ(r.issues.front().field, "svgPath");
		EXPECT_TRUE(r.issues.front().message.starts_with("stone.svg ")) << r.issues.front().message;
		EXPECT_NE(r.issues.front().message.find(message), std::string::npos) << r.issues.front().message;
		EXPECT_EQ(registry.getTemplate("Stone", TreeTraits{}), nullptr);
	}
	registry.clearDefinitions();
}

// Two folders of one load are one library: a def finds what the other folder has, and a name in both is an error, the later
// folder's def being the one kept.
TEST(AssetValidatorTest, FoldersOfOneLoadAreOneLibrary) {
	TempAssets game;
	TempAssets mod;
	const auto stone = [](const std::string& name, const std::string& label) {
		return oneDef("<defName>" + name + "</defName><label>" + label + "</label><assetType>simple</assetType><svgPath>a.svg</svgPath>");
	};
	for (const auto& [folder, name, label] : {std::tuple(&game, "StoneOne", "game"), {&game, "StoneTwo", "game"}, {&mod, "StoneTwo", "mod"}}) {
		folder->writeXml(name, stone(name, label));
		folder->writeFile(std::string(name) + "/a.svg", tileSvg());
	}
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	EXPECT_EQ(registry.loadDefinitionsFromFolders({game.root.string(), mod.root.string()}, AssetChecks::Game), 2U);
	EXPECT_EQ(registry.labelOf("StoneOne"), "game");
	EXPECT_EQ(registry.labelOf("StoneTwo"), "mod");
	const ValidationReport& report = registry.getValidationReport();
	ASSERT_EQ(report.issues.size(), 1U);
	EXPECT_EQ(report.issues.front().defName, "StoneTwo");
	EXPECT_NE(report.issues.front().message.find("Duplicate defName"), std::string::npos);
	registry.clearDefinitions();
}

TEST(AssetValidatorTest, AShapeOfTheMostPointsIsRead) {
	TempAssets t;
	t.writeXml("Comb", oneDef("<defName>Comb</defName><assetType>simple</assetType><svgPath>comb.svg</svgPath>"));
	t.writeFile("Comb/comb.svg", tileSvg("<path d=\"" + svg_paths::comb(8192, 4.0) + "\" fill=\"#000\"/>\n"));
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.loadDefinitionsFromFolder(t.root.string(), AssetChecks::Game);
	EXPECT_EQ(registry.getValidationReport().errorCount(), 0);
	registry.clearDefinitions();
}

#ifdef _WIN32
// Half a surrogate pair, which no code page holds, stands for a name this machine's doesn't: each folder with one is one
// error of the load, and the other defs load. A file no def names of a kind the load never reads is left alone.
TEST(AssetValidatorTest, ANameTheSystemsEncodingCantHoldIsAnErrorOfTheLoadNamingItsFolder) {
	const std::wstring half = L"\xD83C";
	TempAssets		   t;
	const auto		   simple = [](const std::string& name) {
		return oneDef("<defName>" + name + "</defName><assetType>simple</assetType><svgPath>a.svg</svgPath>");
	};
	for (const std::string name : {"Bark", "Moss", "Reed", "Stone"}) {
		t.writeXml(name, simple(name));
		t.writeFile(name + "/a.svg", tileSvg());
	}
	std::ofstream(t.root / "Bark" / (half + L".svg")) << tileSvg();
	std::ofstream(t.root / "Moss" / (half + L".xml")) << simple("Extra");
	std::ofstream(t.root / "Reed" / (half + L".txt")) << "notes";
	fs::create_directories(t.root / half / half);
	std::ofstream(t.root / half / half / (half + L".xml")) << simple("Extra");

	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	EXPECT_EQ(registry.loadDefinitionsFromFolder(t.root.string(), AssetChecks::Game), 4U);
	std::set<std::string> folders;
	for (const ValidationIssue& issue : registry.getValidationReport().issues) {
		EXPECT_EQ(issue.severity, Severity::Error);
		EXPECT_NE(issue.message.find("has a name the system's encoding can't hold"), std::string::npos) << issue.message;
		folders.insert(issue.context);
	}
	EXPECT_EQ(registry.getValidationReport().issues.size(), 3U);
	EXPECT_EQ(folders, (std::set<std::string>{t.root.string(), (t.root / "Bark").string(), (t.root / "Moss").string()}));
	registry.clearDefinitions();
}
#endif

namespace {

	// A link at `link` to the folder `target`: on Windows a junction, which needs no privilege. The link alone is removed
	// with this, so nothing that clears the folder it is in follows it.
	class FolderLink {
	  public:
		FolderLink(const fs::path& target, fs::path newLink)
			: link(std::move(newLink)) {
#ifdef _WIN32
			made = std::system(("mklink /J \"" + link.string() + "\" \"" + target.string() + "\" >nul").c_str()) == 0;
#else
			std::error_code failed;
			fs::create_directory_symlink(target, link, failed);
			made = !failed;
#endif
		}
		~FolderLink() {
			std::error_code ignored;
			fs::remove(link, ignored);
		}
		FolderLink(const FolderLink&) = delete;
		FolderLink& operator=(const FolderLink&) = delete;
		FolderLink(FolderLink&&) = delete;
		FolderLink& operator=(FolderLink&&) = delete;

		bool made = false;

	  private:
		fs::path link;
	};

	std::string simpleDef(const std::string& svgPath) {
		return oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>" + svgPath + "</svgPath>");
	}

	const std::string kTriangleScript = "local p = Path()\np:addVertex(0, 0) p:addVertex(1, 0) p:addVertex(0, 1)\nasset:addPath(p)\n";

} // namespace

TEST(AssetValidatorTest, ADeviceIsKnownByItsNameWhateverIsWrittenRoundIt) {
	for (const char* device : {"CON", "con.svg", "Aux.tar.svg", "nul .svg", "prn...", "sub/COM1.svg", "lpt9\\x.svg", "NUL:", "LPT\xC2\xB2.lua", "conin$"}) {
		EXPECT_TRUE(namesWindowsDevice(device)) << device;
	}
	for (const char* file : {"", "cone.svg", "icon.svg", "com.svg", "com0.svg", "com10.svg", "null.svg", "x.con", "sub/aux-1.svg", "@shared/lpt.lua"}) {
		EXPECT_FALSE(namesWindowsDevice(file)) << file;
	}
}

TEST(AssetValidatorTest, ANameTheGameMayNotOpenIsAnErrorOfTheLoad) {
	const auto simple = [](const std::string& svgPath) { return "<assetType>simple</assetType><svgPath>" + svgPath + "</svgPath>"; };
	const auto script = [](const std::string& path) {
		return "<assetType>procedural</assetType><generator><scriptPath>" + path + "</scriptPath></generator>";
	};
	const std::string aged = "<ageClasses><ageClass name=\"only\" weight=\"1\" variants=\"2\"/></ageClasses>";
	const std::string device = "names a Windows device";
	const std::string outside = "is outside the item's folder";
	const std::string climbs = "goes up a folder with '..'";
	struct Row {
		std::string def;
		std::string field;
		std::string written;
		std::string problem;
	};
	const std::vector<Row> rows{
		{simple("CON"), "svgPath", "CON", device},
		{simple("art/aux.svg"), "svgPath", "art/aux.svg", device},
		{simple("../Other/other.svg"), "svgPath", "../Other/other.svg", climbs},
		{simple("art/../stone.svg"), "svgPath", "art/../stone.svg", climbs},
		{simple("/elsewhere/stone.svg"), "svgPath", "/elsewhere/stone.svg", outside},
		{simple("@shared/stone.svg"), "svgPath", "@shared/stone.svg", outside},
		{simple("stone.svg") + "<motion>PRN.xml</motion>", "motion", "PRN.xml", device},
		{simple("stone.svg") + "<motion>@shared/../motion.xml</motion>", "motion", "@shared/../motion.xml", climbs},
		{script("NUL.lua"), "scriptPath", "NUL.lua", device},
		{script("NUL.lua") + aged, "scriptPath", "NUL.lua", device},
		{script("@shared/com3.lua"), "scriptPath", "@shared/com3.lua", device},
		{script("@shared/../secret.lua"), "scriptPath", "@shared/../secret.lua", climbs},
		{script("../Other/other.lua"), "scriptPath", "../Other/other.lua", climbs},
		{"<assetType>figure</assetType><figure skeleton=\"CON\"/>", "skeleton", "CON", device},
	};
	AssetRegistry& registry = AssetRegistry::Get();
	for (const Row& row : rows) {
		SCOPED_TRACE(row.field + " " + row.written);
		TempAssets t;
		t.writeFile("world/Stone/Stone.xml", oneDef("<defName>Stone</defName>" + row.def));
		t.writeFile("world/Stone/stone.svg", tileSvg());
		t.writeFile("world/Other/other.svg", tileSvg());
		t.writeFile("world/Other/other.lua", kTriangleScript);
		t.writeFile("shared/secret.lua", kTriangleScript);
		t.writeFile("shared/scripts/drawn.lua", kTriangleScript);
		registry.clearDefinitions();
		registry.setSharedScriptsPath(t.root / "shared/scripts");
		registry.loadDefinitionsFromFolder((t.root / "world").string(), AssetChecks::Game);

		const ValidationReport& r = registry.getValidationReport();
		EXPECT_EQ(r.errorCount(), 1);
		EXPECT_TRUE(hasIssue(r, Severity::Error, row.field));
		EXPECT_TRUE(hasMessageContaining(r, Severity::Error, "'" + row.written + "' " + row.problem));
		const AssetDefinition* def = registry.getDefinition("Stone");
		ASSERT_NE(def, nullptr);
		EXPECT_TRUE(row.field != "svgPath" || def->svgPaths.empty());
		EXPECT_TRUE(row.field != "scriptPath" || def->scriptPath.empty());
		EXPECT_TRUE(row.field != "motion" || def->motionPath.empty());
	}
	registry.clearDefinitions();
	registry.setSharedScriptsPath({});
}

TEST(AssetValidatorTest, ALinkOutOfTheItemsFolderIsFollowedAndRefusedAndOneWithinItRead) {
	TempAssets t;
	t.writeFile("elsewhere/stone.svg", tileSvg());
	t.writeFile("world/Stone/real/stone.svg", tileSvg());
	const FolderLink out(t.root / "elsewhere", t.root / "world/Stone/out");
	const FolderLink in(t.root / "world/Stone/real", t.root / "world/Stone/in");
	ASSERT_TRUE(out.made && in.made);

	AssetRegistry& registry = AssetRegistry::Get();
	const auto	   load = [&](const std::string& svgPath) -> const ValidationReport& {
		std::ofstream(t.root / "world/Stone/Stone.xml") << simpleDef(svgPath);
		registry.clearDefinitions();
		registry.loadDefinitionsFromFolder((t.root / "world").string(), AssetChecks::Game);
		return registry.getValidationReport();
	};
	EXPECT_EQ(load("out/stone.svg").errorCount(), 1);
	EXPECT_TRUE(hasMessageContaining(registry.getValidationReport(), Severity::Error, "'out/stone.svg' is outside the item's folder"));
	EXPECT_EQ(registry.getTemplate("Stone", TreeTraits{}), nullptr);

	EXPECT_EQ(load("in/stone.svg").errorCount(), 0);
	EXPECT_NE(registry.getTemplate("Stone", TreeTraits{}), nullptr);
	registry.clearDefinitions();
}

TEST(AssetValidatorTest, AnAssetsRootBehindALinkLoads) {
	TempAssets t;
	t.writeFile("real/world/Stone/Stone.xml", simpleDef("art/stone.svg"));
	t.writeFile("real/world/Stone/art/stone.svg", tileSvg());
	const auto generated = [](const std::string& name, const std::string& script) {
		return oneDef("<defName>" + name + "</defName><assetType>procedural</assetType><generator><scriptPath>" + script + "</scriptPath></generator>");
	};
	t.writeFile("real/world/Reed/Reed.xml", generated("Reed", "@shared/drawn.lua"));
	t.writeFile("real/world/Fern/Fern.xml", generated("Fern", "drawn.lua"));
	t.writeFile("real/world/Fern/drawn.lua", kTriangleScript);
	t.writeFile("real/shared/scripts/drawn.lua", kTriangleScript);
	const FolderLink link(t.root / "real", t.root / "linked");
	ASSERT_TRUE(link.made);

	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.setSharedScriptsPath(t.root / "linked/shared/scripts");
	registry.loadDefinitionsFromFolder((t.root / "linked/world").string(), AssetChecks::Game);
	EXPECT_EQ(registry.getValidationReport().errorCount(), 0);
	for (const char* name : {"Stone", "Reed", "Fern"}) {
		EXPECT_NE(registry.getTemplate(name, TreeTraits{}), nullptr) << name;
	}
	registry.clearDefinitions();
	registry.setSharedScriptsPath({});
}

TEST(AssetValidatorTest, GroundPeriodMustBeAPositiveLengthTheBakerTakes) {
	EXPECT_EQ(validateGround("<surface>Grass</surface><period>0.5</period>").errorCount(), 0);
	EXPECT_EQ(validateGround("<surface>Grass</surface><period>3</period>").errorCount(), 0);
	EXPECT_EQ(validateGround("<surface>Grass</surface><period>64</period><pixelsPerMeter>16</pixelsPerMeter>").errorCount(), 0);
	EXPECT_TRUE(hasIssue(validateGround("<surface>Grass</surface><period>1000</period>"), Severity::Error, "period"));
	EXPECT_TRUE(hasIssue(validateGround("<surface>Grass</surface><period>0</period>"), Severity::Error, "period"));
	EXPECT_TRUE(hasIssue(validateGround("<surface>Grass</surface><period>-4</period>"), Severity::Error, "period"));
	EXPECT_TRUE(hasIssue(validateGround("<surface>Grass</surface><period>inf</period>"), Severity::Error, "period"));
}

TEST(AssetValidatorTest, GroundSpeedModifierMustBePositive) {
	EXPECT_EQ(validateGround("<surface>Grass</surface><speedModifier>0.75</speedModifier>").errorCount(), 0);
	for (const char* bad : {"0", "-0.5", "inf", "slow"}) {
		EXPECT_TRUE(hasIssue(
			validateGround(std::string("<surface>Grass</surface><speedModifier>") + bad + "</speedModifier>"), Severity::Error, "speedModifier"
		)) << bad;
	}
}

TEST(AssetValidatorTest, GroundPeriodMustFillWholePixels) {
	// 1/32 m at 16 px/m is half a pixel, so the layer would have no whole size.
	const ValidationReport r = validateGround("<surface>Grass</surface><period>0.03125</period><pixelsPerMeter>16</pixelsPerMeter>");
	EXPECT_TRUE(hasMessageContaining(r, Severity::Error, "whole number of pixels"));
}

TEST(AssetValidatorTest, GroundLayerFitsTheBaker) {
	// The baker takes 1 to 1024 texels along a layer's edge (period x pixelsPerMeter), and rejects the
	// def before allocating anything otherwise.
	for (const char* good :
		 {"<period>64</period><pixelsPerMeter>16</pixelsPerMeter>", "<period>2</period><pixelsPerMeter>512</pixelsPerMeter>"}) {
		EXPECT_EQ(validateGround(std::string("<surface>Grass</surface>") + good).errorCount(), 0) << good;
	}
	for (const char* tooBig : {
			 "<period>512</period><pixelsPerMeter>16</pixelsPerMeter>",
			 "<period>128</period><pixelsPerMeter>16</pixelsPerMeter>",
			 "<period>4</period><pixelsPerMeter>512</pixelsPerMeter>",
			 "<period>8</period><pixelsPerMeter>256</pixelsPerMeter>",
		 }) {
		const ValidationReport r = validateGround(std::string("<surface>Grass</surface>") + tooBig);
		EXPECT_TRUE(hasIssue(r, Severity::Error, "period")) << tooBig;
		EXPECT_TRUE(hasMessageContaining(r, Severity::Error, "from 1 to 1024 pixels")) << tooBig;
		EXPECT_EQ(r.errorCount(), 1) << tooBig;
	}
}

TEST(AssetValidatorTest, GroundPixelsPerMeterIsAPowerOfTwoInRange) {
	for (const char* good : {"16", "64", "128", "512"}) {
		EXPECT_EQ(
			validateGround(std::string("<surface>Grass</surface><period>1</period><pixelsPerMeter>") + good + "</pixelsPerMeter>")
				.errorCount(),
			0
		) << good;
	}
	for (const char* bad : {"8", "100", "0", "1024", "-64", "abc"}) {
		EXPECT_TRUE(hasIssue(validateGround(std::string("<surface>Grass</surface><pixelsPerMeter>") + bad + "</pixelsPerMeter>"), Severity::Error, "pixelsPerMeter"))
			<< bad;
	}
}

TEST(AssetValidatorTest, GroundVariantCountIsOneToThirtyTwo) {
	EXPECT_EQ(validateGround("<surface>Grass</surface><variantCount>1</variantCount>").errorCount(), 0);
	EXPECT_EQ(validateGround("<surface>Grass</surface><variantCount>32</variantCount>").errorCount(), 0);
	EXPECT_TRUE(hasIssue(validateGround("<surface>Grass</surface><variantCount>0</variantCount>"), Severity::Error, "variantCount"));
	EXPECT_TRUE(hasIssue(validateGround("<surface>Grass</surface><variantCount>33</variantCount>"), Severity::Error, "variantCount"));
}

TEST(AssetValidatorTest, GroundSurfaceMustBeALandSurface) {
	EXPECT_TRUE(hasIssue(validateGround(""), Severity::Error, "surface"));
	EXPECT_TRUE(hasIssue(validateGround("<surface>Lava</surface>"), Severity::Error, "surface"));
	EXPECT_TRUE(hasMessageContaining(validateGround("<surface>Water</surface>"), Severity::Error, "not a land surface"));
}

TEST(AssetValidatorTest, TwoGroundDefsForOneSurfaceIsError) {
	TempAssets t;
	addGround(t, "GrassA", "<surface>Grass</surface>");
	addGround(t, "GrassB", "<surface>Grass</surface>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	const auto clash = std::ranges::find(r.issues, "Another ground def already paints this surface", &ValidationIssue::message);
	ASSERT_NE(clash, r.issues.end());
	for (const char* name : {"GrassA", "GrassB"}) {
		EXPECT_NE(clash->context.find((t.root / name / name).string() + ".xml"), std::string::npos) << clash->context;
	}
}

TEST(AssetValidatorTest, LandSurfacesWithoutGroundDefsAreErrorsOnceGroundContentExists) {
	TempAssets t;
	addGround(t, "Grass", "<surface>Grass</surface>");
	addGround(t, "Dirt", "<surface>Dirt</surface>");

	const ValidationReport r = AssetValidator::validate(t.root, "");
	// Ten surfaces, minus Water, minus the two covered.
	EXPECT_EQ(r.errorCount(), 7);
	EXPECT_TRUE(hasMessageContaining(r, Severity::Error, "No ground def paints this land surface"));

	TempAssets none;
	none.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath>"));
	none.writeFile("Stone/stone.svg", "<svg/>");
	const ValidationReport bare = AssetValidator::validate(none.root, "");
	EXPECT_EQ(bare.errorCount() + bare.warningCount(), 0) << "a library with no ground defs isn't held to them";
}

TEST(AssetValidatorTest, GroundDefWithBiomeRulesIsError) {
	const ValidationReport r = validateGround("<surface>Grass</surface><placement><biome name=\"TemperateGrassland\"/></placement>");
	EXPECT_TRUE(hasIssue(r, Severity::Error, "placement"));
}

TEST(AssetValidatorTest, GroundDefsUseNoMoreLayerSizesThanTheBankHolds) {
	// Each def a 4 m tile, so its pixelsPerMeter sets its layer: 64 to 1024 texels, one texture array a size.
	const auto validateSizes = [](const std::vector<int>& pixelsPerMeter) {
		TempAssets	t;
		const char* surfaces[] = {"Grass", "Dirt", "Sand", "Rock", "Snow", "Mud", "GrassTall", "GrassShort", "GrassMeadow"};
		for (size_t i = 0; i < std::size(surfaces); ++i) {
			const int density = pixelsPerMeter[std::min(i, pixelsPerMeter.size() - 1)];
			addGround(
				t,
				surfaces[i],
				std::string("<surface>") + surfaces[i] + "</surface><pixelsPerMeter>" + std::to_string(density) + "</pixelsPerMeter>"
			);
		}
		return AssetValidator::validate(t.root, "");
	};
	EXPECT_EQ(validateSizes({16, 32, 64, 128}).errorCount(), 0) << "four sizes fill the four arrays";
	const ValidationReport five = validateSizes({16, 32, 64, 128, 256});
	EXPECT_EQ(five.errorCount(), 1);
	EXPECT_TRUE(hasMessageContaining(five, Severity::Error, "5 layer sizes")) << "one more size than the tile shader holds";
	for (const char* name : {"Grass.xml", "GrassMeadow.xml"}) {
		EXPECT_NE(five.issues.front().context.find(name), std::string::npos) << five.issues.front().context;
	}
}

TEST(AssetValidatorTest, GroundMacroIsFiniteNumbersInRange) {
	const std::string good =
		"<macro><dry>1.08,1.05,1</dry><lush> 0.92, 0.95 ,1 </lush><amplitude>0.5</amplitude><wavelengths>96,24</wavelengths></macro>";
	EXPECT_EQ(validateGround("<surface>Grass</surface>" + good).errorCount(), 0);
	EXPECT_EQ(validateGround("<surface>Grass</surface><macro><amplitude>1</amplitude></macro>").errorCount(), 0)
		<< "children left out keep their defaults";

	for (const char* bad : {
			 "<dry>1,2</dry>",
			 "<dry>1,1,1,1</dry>",
			 "<dry>1,,1</dry>",
			 "<dry>nan,1,1</dry>",
			 "<lush>1,inf,1</lush>",
			 "<lush>-0.1,1,1</lush>",
			 "<lush>1,2.5,1</lush>",
			 "<lush>green</lush>",
			 "<amplitude>nan</amplitude>",
			 "<amplitude>-0.5</amplitude>",
			 "<amplitude>1.5</amplitude>",
			 "<amplitude>0.5x</amplitude>",
			 "<wavelengths>96</wavelengths>",
			 "<wavelengths>0,24</wavelengths>",
			 "<wavelengths>96,1e40</wavelengths>",
		 }) {
		const ValidationReport r = validateGround(std::string("<surface>Grass</surface><macro>") + bad + "</macro>");
		EXPECT_TRUE(hasIssue(r, Severity::Error, "macro")) << bad;
		EXPECT_EQ(r.errorCount(), 1) << bad;
	}
}

TEST(AssetValidatorTest, UnknownGroundRotateIsWarning) {
	EXPECT_TRUE(hasIssue(validateGround("<surface>Grass</surface><rotate>spin</rotate>"), Severity::Warning, "rotate"));
	EXPECT_FALSE(hasIssue(validateGround("<surface>Grass</surface><rotate>quarter</rotate>"), Severity::Warning, "rotate"));
	EXPECT_FALSE(hasIssue(validateGround("<surface>Grass</surface><rotate>mirror</rotate>"), Severity::Warning, "rotate"));
}

TEST(AssetValidatorTest, GroundTransitionRecipesWithinTheirRulesAreClean) {
	const ValidationReport r = validateGround(
		"<surface>Grass</surface>"
		"<transition><width>1.4</width><softness>0.15</softness></transition>"
		"<transition over=\"Dirt\"><width>0.5</width><offset>0.15</offset><softness>0.06</softness><shadow>0.25</shadow></transition>"
		"<transition over=\"Sand\"><width>1.2</width><offset>-0.3</offset><breakup>0.8</breakup><stain>1</stain><ridge>0</ridge><tint>0.5</tint></transition>"
	);
	EXPECT_FALSE(hasIssue(r, Severity::Error, "transition"));
	EXPECT_FALSE(hasIssue(r, Severity::Warning, "transition"));
}

TEST(AssetValidatorTest, GroundTransitionOverMustNameALowerLandSurface) {
	EXPECT_TRUE(hasMessageContaining(validateGround("<surface>Grass</surface><transition over=\"Rock\"/>"), Severity::Error, "below this one"));
	EXPECT_TRUE(hasMessageContaining(validateGround("<surface>Grass</surface><transition over=\"Grass\"/>"), Severity::Error, "below this one"));
	EXPECT_TRUE(hasMessageContaining(validateGround("<surface>Grass</surface><transition over=\"Water\"/>"), Severity::Error, "land surface"));
	EXPECT_TRUE(hasMessageContaining(validateGround("<surface>Grass</surface><transition over=\"Lava\"/>"), Severity::Error, "land surface"));
	EXPECT_FALSE(hasIssue(validateGround("<surface>Grass</surface><transition over=\"GrassShort\"/>"), Severity::Error, "transition"));
}

TEST(AssetValidatorTest, GroundTransitionBandIsCappedAtTheFieldsReach) {
	EXPECT_TRUE(hasMessageContaining(
		validateGround("<surface>Grass</surface><transition><width>1.4</width><offset>0.2</offset></transition>"), Severity::Error, "at most 1.5 m"
	));
	EXPECT_FALSE(hasIssue(validateGround("<surface>Grass</surface><transition><width>1.2</width><offset>0.3</offset></transition>"), Severity::Error, "transition"))
		<< "exactly at the reach";
	// An override is checked as resolved: its offset against the default block's width.
	EXPECT_TRUE(hasMessageContaining(
		validateGround("<surface>Grass</surface><transition><width>1.3</width></transition><transition over=\"Dirt\"><offset>0.25</offset></transition>"),
		Severity::Error,
		"at most 1.5 m"
	));
}

TEST(AssetValidatorTest, GroundTransitionOffsetMustStayInsideTheWidth) {
	EXPECT_TRUE(hasMessageContaining(
		validateGround("<surface>Grass</surface><transition><width>0.3</width><offset>0.3</offset></transition>"), Severity::Error, "strictly between"
	));
	EXPECT_TRUE(hasMessageContaining(
		validateGround("<surface>Grass</surface><transition><width>0.3</width><offset>-0.4</offset></transition>"), Severity::Error, "strictly between"
	));
}

TEST(AssetValidatorTest, GroundTransitionFieldsAreNumbersInRange) {
	for (const char* bad : {"<width>0.01</width>", "<width>1.5</width>", "<softness>0.02</softness>", "<softness>0.4</softness>", "<breakup>0.9</breakup>",
							"<shadow>-0.1</shadow>", "<stain>1.5</stain>", "<ridge>2</ridge>", "<tint>-1</tint>"}) {
		EXPECT_TRUE(hasMessageContaining(validateGround(std::string("<surface>Grass</surface><transition>") + bad + "</transition>"), Severity::Error, "must be from"))
			<< bad;
	}
	EXPECT_TRUE(hasMessageContaining(
		validateGround("<surface>Grass</surface><transition><width>wide</width></transition>"), Severity::Error, "is not a number"
	));
}

TEST(AssetValidatorTest, GroundTransitionDuplicatesAreErrorsAndUnknownFieldsWarnings) {
	EXPECT_TRUE(hasMessageContaining(validateGround("<surface>Grass</surface><transition/><transition/>"), Severity::Error, "second default"));
	EXPECT_TRUE(hasMessageContaining(
		validateGround("<surface>Grass</surface><transition over=\"Dirt\"/><transition over=\"Dirt\"/>"), Severity::Error, "second <transition>"
	));
	const ValidationReport unknown = validateGround("<surface>Grass</surface><transition><glow>1</glow></transition>");
	EXPECT_TRUE(hasMessageContaining(unknown, Severity::Warning, "not a transition field"));
	EXPECT_FALSE(hasIssue(unknown, Severity::Error, "transition"));
}

TEST(AssetValidatorTest, GroundFieldsOnOtherRolesAreWarnings) {
	TempAssets t;
	t.writeXml("Stone", oneDef("<defName>Stone</defName><assetType>simple</assetType><svgPath>stone.svg</svgPath><period>4</period>"));
	t.writeFile("Stone/stone.svg", "<svg/>");

	EXPECT_TRUE(hasIssue(AssetValidator::validate(t.root, ""), Severity::Warning, "period"));
}

TEST(AssetValidatorTest, AgeClassesAndPlacementScaleFollowTheSchema) {
	const auto validateTree = [](const std::string& inner) {
		TempAssets t;
		t.writeXml("Tree", oneDef("<defName>Tree</defName><assetType>simple</assetType><svgPath>tree.svg</svgPath>" + inner));
		t.writeFile("Tree/tree.svg", "<svg/>");
		return AssetValidator::validate(t.root, "");
	};
	const std::string sapling = R"(<ageClass name="sapling" weight="0.25" variants="4" yieldScale="0.25" workScale="0.35"/>)";
	const std::string mature = R"(<ageClass name="mature" weight="0.75" variants="8"/>)";

	EXPECT_EQ(validateTree("<ageClasses>" + sapling + mature + R"(</ageClasses><placement><scale min="0.93" max="1.07"/></placement>)").errorCount(), 0);
	EXPECT_EQ(validateTree("<placement><samplePitch>2</samplePitch><crownSpacing>0.7</crownSpacing></placement>").errorCount(), 0);
	EXPECT_TRUE(hasIssue(validateTree("<placement><samplePitch>3</samplePitch></placement>"), Severity::Error, "samplePitch"));
	EXPECT_TRUE(hasIssue(validateTree("<placement><crownSpacing>0</crownSpacing></placement>"), Severity::Error, "crownSpacing"));
	EXPECT_TRUE(hasIssue(validateTree("<placement><crownSpacing>0.7x</crownSpacing></placement>"), Severity::Error, "crownSpacing"));

	// Weights off 1, both <ageClasses> and <variantCount>, a duplicate name, an empty name, no variants.
	EXPECT_TRUE(hasMessageContaining(validateTree("<ageClasses>" + sapling + R"(<ageClass name="mature" weight="0.7" variants="8"/></ageClasses>)"), Severity::Error, "sum to 1"));
	EXPECT_TRUE(hasMessageContaining(validateTree("<ageClasses>" + sapling + mature + "</ageClasses><variantCount>4</variantCount>"), Severity::Error, "variantCount"));
	EXPECT_TRUE(hasMessageContaining(validateTree("<ageClasses>" + sapling + R"(<ageClass name="sapling" weight="0.75" variants="8"/></ageClasses>)"), Severity::Error, "duplicate"));
	EXPECT_TRUE(hasMessageContaining(validateTree("<ageClasses>" + sapling + R"(<ageClass name="" weight="0.75" variants="8"/></ageClasses>)"), Severity::Error, "empty"));
	EXPECT_TRUE(hasMessageContaining(validateTree("<ageClasses>" + sapling + R"(<ageClass name="mature" weight="0.75" variants="0"/></ageClasses>)"), Severity::Error, "variants"));
	EXPECT_TRUE(hasIssue(validateTree(R"(<placement><scale min="1.1" max="0.9"/></placement>)"), Severity::Error, "scale"));

	// Finite doubles that do not survive being stored as a float: out of range, or narrowing to zero.
	EXPECT_TRUE(hasIssue(validateTree(R"(<placement><scale min="1e-50" max="1.2"/></placement>)"), Severity::Error, "scale"));
	EXPECT_TRUE(hasIssue(validateTree(R"(<placement><scale min="1" max="1e40"/></placement>)"), Severity::Error, "scale"));
	EXPECT_TRUE(hasIssue(validateTree(R"(<placement><scale min="1e-50" max="1e40"/></placement>)"), Severity::Error, "scale"));
	EXPECT_TRUE(hasMessageContaining(validateTree("<ageClasses>" + mature + R"(<ageClass name="sapling" weight="1e-50" variants="4"/></ageClasses>)"), Severity::Error, "weight"));
	EXPECT_TRUE(hasMessageContaining(validateTree("<ageClasses>" + mature + R"(<ageClass name="sapling" weight="0.25" variants="4" yieldScale="1e-50"/></ageClasses>)"), Severity::Error, "yieldScale"));
	EXPECT_TRUE(hasMessageContaining(validateTree("<ageClasses>" + mature + R"(<ageClass name="sapling" weight="0.25" variants="4" workScale="1e40"/></ageClasses>)"), Severity::Error, "workScale"));
}

// Guards the shipped library against validation errors, and prints any issues
// (warnings included) so regressions are visible in test output.
TEST(AssetValidatorTest, RealAssetLibraryHasNoErrors) {
	const fs::path root = test_support::repoRoot();
	const fs::path assetsWorld = root / "assets" / "world";
	const fs::path shared = root / "assets" / "shared" / "scripts";

	const ValidationReport r = AssetValidator::validate(assetsWorld, shared);
	for (const auto& i : r.issues) {
		std::cout << (i.severity == Severity::Error ? "[ERROR] " : "[warn]  ") << (i.defName.empty() ? "-" : i.defName) << " | " << i.field
				  << " | " << i.message << " | " << i.context << "\n";
	}
	EXPECT_EQ(r.errorCount(), 0) << "the shipped asset library should have no validation errors";
}

namespace {

	// The folders of an install, as findResource joins them: its own slashes, then forward ones.
	const IssueRoots kInstall{.definitions = "C:\\game\\assets/world", .sharedScripts = "C:\\game\\assets/shared/scripts"};

	ValidationIssue issueOf(std::string defName, std::string message, std::string context) {
		return {.severity = Severity::Error, .defName = std::move(defName), .message = std::move(message), .context = std::move(context)};
	}

} // namespace

TEST(AssetValidatorTest, AnIssuesLineShowsEveryFileFromItsRoot) {
	// A file of no one asset leads the line.
	EXPECT_EQ(
		describeIssue(issueOf("", "XML parse error", "C:\\game\\assets\\world\\flora\\Oak\\Oak.xml"), kInstall),
		"flora/Oak/Oak.xml: XML parse error"
	);
	// A duplicate defName names two files.
	EXPECT_EQ(
		describeIssue(
			issueOf("Oak", "Duplicate defName", "C:\\game\\assets\\world\\flora\\Oak\\Oak.xml and C:/game/assets/world/flora/Elm/Elm.xml"),
			kInstall
		),
		"Oak: Duplicate defName (flora/Oak/Oak.xml and flora/Elm/Elm.xml)"
	);
	// A shared generator is outside the definitions' folder.
	EXPECT_EQ(
		describeIssue(issueOf("Oak", "Generator script does not exist", "C:\\game\\assets\\shared\\scripts\\oak.lua"), kInstall),
		"Oak: Generator script does not exist (@shared/oak.lua)"
	);
	// A folder whose name only starts like a root keeps its path, and so does the root itself.
	EXPECT_EQ(describeIssue(issueOf("", "Not read", "C:\\game\\assets\\worlds\\a.xml"), kInstall), "C:\\game\\assets\\worlds\\a.xml: Not read");
	EXPECT_EQ(describeIssue(issueOf("", "rendering/view.xml: not readable XML", "rendering/view.xml"), kInstall), "rendering/view.xml: not readable XML");
	EXPECT_EQ(describeIssue(issueOf("", "Not a folder", "C:\\game\\assets/world"), kInstall), "C:\\game\\assets/world: Not a folder");
}

TEST(AssetValidatorTest, AnIssuesContextIsLeftOutOnlyWhenTheMessageSaysItWhole) {
	EXPECT_EQ(describeIssue(issueOf("Grass", "period must be a positive number", "-4"), kInstall), "Grass: period must be a positive number (-4)");
	EXPECT_EQ(describeIssue(issueOf("Grass", "period -4 is not positive", "-4"), kInstall), "Grass: period -4 is not positive");
	EXPECT_TRUE(messageNames("got '5'.", "5"));
	EXPECT_TRUE(messageNames("the value is 5.", "5"));
	EXPECT_FALSE(messageNames("at least 2.5", "5"));
	EXPECT_FALSE(messageNames("at most -5", "5"));
	EXPECT_FALSE(messageNames("OakTree.xml is unreadable", "Tree.xml"));
	EXPECT_FALSE(messageNames("flora/Oak is empty", "flora"));
	EXPECT_TRUE(messageNames("512 or 5", "5"));
}
