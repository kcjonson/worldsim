// Tests for parts defs (rotatable-placed-items.md, sections 4, 5, 6.1, 11.1): the workbench, a stool, a round
// part, and concave and pinched colliders load; and each validation rule refuses its bad fixture (rule 12, which needs
// views, is in ItemView.test.cpp). Fixtures are written to a temp folder per test; the ui-sandbox's demo items are
// loaded from the repo.

#include "assets/PartsAsset.test.h"

#include "assets/ItemOverlays.h"
#include "assets/ItemView.h"
#include "assets/PointTurn.h"
#include "assets/SvgPaths.test.h"
#include "assets/TurnQuanta.h"
#include "assets/UseAreaRoom.h"
#include "assets/ViewConfig.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <pugixml.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

using namespace assets;
using namespace assets::parts_fixtures;

namespace {

	double area(const std::vector<glm::vec2>& ring) {
		double doubled = 0.0;
		for (size_t i = 0; i < ring.size(); ++i) {
			const glm::vec2& from = ring[i];
			const glm::vec2& to = ring[(i + 1) % ring.size()];
			doubled += static_cast<double>(from.x) * to.y - static_cast<double>(to.x) * from.y;
		}
		return doubled * 0.5;
	}

	double area(const ItemArea& region) {
		double total = 0.0;
		for (const AreaPolygon& polygon : region.polygons) {
			total += area(polygon.outer);
			for (const auto& hole : polygon.holes) {
				total += area(hole);
			}
		}
		return total;
	}

	class PartsAssetTest : public PartsTest {};

} // namespace

TEST_F(PartsAssetTest, TheWorkbenchLoadsIntoPartsDrawingsAreasAndACollider) {
	writeWorkbench();
	const AssetDefinition* def = load("Workbench");
	ASSERT_NE(def, nullptr);
	EXPECT_EQ(def->assetType, AssetType::Parts);
	EXPECT_EQ(def->detailLevels, (std::vector<float>{8.0F, 24.0F, 60.0F}));
	EXPECT_TRUE(issues("Workbench").empty()) << ::testing::PrintToString(issues("Workbench"));
	EXPECT_TRUE(issues("Workbench", Severity::Warning).empty()) << ::testing::PrintToString(issues("Workbench", Severity::Warning));
	ASSERT_NE(def->parts, nullptr);
	const PartsAsset& parts = *def->parts;
	ASSERT_EQ(parts.parts.size(), 4U);
	EXPECT_EQ(parts.placements.size(), 4U);
	EXPECT_EQ(parts.drawings.size(), 12U) << "twelve drawings: three tops and nine sides";
	EXPECT_FLOAT_EQ(parts.bodyTopMeters, 1.0F) << "the toolbox's top";

	// The carcass's faces run back, right, front, left; its ends share one drawing.
	const PartDefinition& carcass = parts.parts[0];
	ASSERT_EQ(carcass.faces.size(), 4U);
	EXPECT_FLOAT_EQ(carcass.faces[2].normal.y, 1.0F) << "the front faces +Y";
	EXPECT_NEAR(carcass.faces[2].lengthMeters, 2.84F, 1e-5F);
	ASSERT_TRUE(carcass.faces[1].drawing.has_value() && carcass.faces[3].drawing.has_value());
	EXPECT_EQ(*carcass.faces[1].drawing, *carcass.faces[3].drawing);
	EXPECT_EQ(parts.drawings[*carcass.faces[2].drawing].file, "carcass-front.svg");
	// The worktop's long edges are plain.
	const PartDefinition& worktop = parts.parts[1];
	EXPECT_FALSE(worktop.faces[0].drawing.has_value());
	EXPECT_FALSE(worktop.faces[2].drawing.has_value());

	// Its top drawing is in metres over the 3 m x 1 m footprint, each shape with its effective data-lod.
	ASSERT_TRUE(worktop.topDrawing.has_value());
	const ItemDrawing& top = parts.drawings[*worktop.topDrawing];
	ASSERT_EQ(top.shapes.size(), 2U);
	float maxX = 0.0F;
	float maxY = 0.0F;
	for (const auto& vertex : top.shapes[0].shape.paths.front().vertices) {
		maxX = std::max(maxX, vertex.x);
		maxY = std::max(maxY, vertex.y);
	}
	EXPECT_NEAR(maxX, 3.0F, 1e-4F);
	EXPECT_NEAR(maxY, 1.0F, 1e-4F);
	EXPECT_FLOAT_EQ(top.shapes[0].minPixelsPerMeter, 0.0F);
	EXPECT_FLOAT_EQ(top.shapes[1].minPixelsPerMeter, 60.0F);

	// The collider is the worktop with the vise's 4 cm overhang at its front.
	ASSERT_EQ(def->partsColliders.size(), 1U);
	EXPECT_NEAR(area(def->partsColliders[0].pointsMeters), 3.0 + 0.32 * 0.04, 1e-4);
	ASSERT_EQ(parts.useAreas.size(), 1U);
	EXPECT_NEAR(area(parts.useAreas[0]), 2.4 * 0.7, 1e-4);
	EXPECT_NEAR(area(parts.clearance), 3.0 * 0.7, 1e-4);
}

TEST_F(PartsAssetTest, AStoolPlacesOneLegFourTimesAndTakesTheDefaultUseArea) {
	folder.write("Stool/seat-top.svg", svg(0.5F, 0.5F));
	writeDef(
		"Stool",
		"<parts>" + block("leg", -0.035F, -0.035F, 0.035F, 0.035F, 0.0F, 0.43F) +
			"<part name=\"seat\"><footprint>" + rect(-0.25F, -0.25F, 0.25F, 0.25F) +
			"</footprint><height bottom=\"0.43\" top=\"0.5\"/><top drawing=\"seat-top.svg\"/><sides color=\"#B38654\"/></part></parts>"
			"<placements>" + place("leg", -0.19F, -0.19F) + place("leg", 0.19F, -0.19F) + place("leg", 0.19F, 0.19F) + place("leg", -0.19F, 0.19F) +
			place("seat") + "</placements>"
	);
	const AssetDefinition* def = load("Stool");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Stool").empty()) << ::testing::PrintToString(issues("Stool"));
	EXPECT_EQ(def->parts->parts.size(), 2U);
	EXPECT_EQ(def->parts->placements.size(), 5U);
	ASSERT_EQ(def->partsColliders.size(), 1U) << "the legs lie under the seat";
	EXPECT_NEAR(area(def->partsColliders[0].pointsMeters), 0.25, 1e-4);
	ASSERT_EQ(def->parts->useAreas.size(), 1U);
	// The seat grown 0.7 m with rounded corners: 0.25 + perimeter x 0.7 + pi x 0.49, a little under for the flattening.
	EXPECT_NEAR(area(def->parts->useAreas[0]), 0.25 + 2.0 * 0.7 + 3.14159 * 0.49, 0.01);
}

TEST_F(PartsAssetTest, ARoundPartHasNFacesTakingTheSidesDrawing) {
	const float edge = 2.0F * 0.3F * std::sin(3.14159265F / 8.0F);
	folder.write("Drum/stave.svg", svg(edge, 0.6F));
	writeDef(
		"Drum",
		"<parts><part name=\"drum\"><footprint><round x=\"0\" y=\"0\" radius=\"0.3\" sides=\"8\"/></footprint><height bottom=\"0\" top=\"0.6\"/>"
		"<top color=\"#556677\"/><sides color=\"#445566\" drawing=\"stave.svg\"/></part></parts><placements>" + place("drum") + "</placements>"
	);
	const AssetDefinition* def = load("Drum");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Drum").empty()) << ::testing::PrintToString(issues("Drum"));
	const PartDefinition& drum = def->parts->parts[0];
	ASSERT_EQ(drum.footprint.size(), 8U);
	EXPECT_NEAR(std::atan2(drum.footprint[0].y, drum.footprint[0].x), 3.14159265F / 8.0F, 1e-5F) << "vertex i at (i + 0.5) 2 pi / sides";
	ASSERT_EQ(drum.faces.size(), 8U);
	for (const PartFace& face : drum.faces) {
		EXPECT_TRUE(face.drawing.has_value());
	}
	EXPECT_EQ(def->parts->drawings.size(), 1U) << "one drawing, mapped once for the one size its faces share";
}

TEST_F(PartsAssetTest, AnLShapedItemKeepsItsNotchAndAUseAreaInItHasRoom) {
	writeDef(
		"Counter",
		"<parts>" + block("long", 0.0F, 0.0F, 3.0F, 0.6F, 0.0F, 0.9F) + block("arm", 0.0F, 0.6F, 0.6F, 2.0F, 0.0F, 0.9F) +
			"</parts><placements>" + place("long") + place("arm") + "</placements><useAreas>" + rect(0.6F, 0.6F, 1.6F, 1.6F) + "</useAreas>"
	);
	const AssetDefinition* def = load("Counter");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Counter").empty()) << ::testing::PrintToString(issues("Counter"));
	ASSERT_EQ(def->partsColliders.size(), 1U);
	EXPECT_EQ(def->partsColliders[0].pointsMeters.size(), 6U) << "concave, the notch kept";
	EXPECT_NEAR(area(def->partsColliders[0].pointsMeters), 3.0 * 0.6 + 0.6 * 1.4, 1e-4);
}

TEST_F(PartsAssetTest, PartsTouchingAtACornerAreTwoRingsAndEnclosedGroundIsFilled) {
	writeDef(
		"Pair",
		"<parts>" + block("a", 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.5F) + block("b", 1.0F, 1.0F, 2.0F, 2.0F, 0.0F, 0.5F) + "</parts><placements>" +
			place("a") + place("b") + "</placements>"
	);
	writeDef(
		"Frame",
		"<parts>" + block("bar", 0.0F, 0.0F, 3.0F, 0.5F, 0.0F, 0.5F) + block("post", 0.0F, 0.0F, 0.5F, 2.0F, 0.0F, 0.5F) + "</parts><placements>" +
			place("bar") + place("bar", 0.0F, 2.5F) + place("post", 0.0F, 0.5F) + place("post", 2.5F, 0.5F) + "</placements>"
	);
	const AssetDefinition* pair = load("Pair");
	const AssetDefinition* frame = AssetRegistry::Get().getDefinition("Frame");
	ASSERT_NE(pair, nullptr);
	ASSERT_NE(frame, nullptr);
	EXPECT_TRUE(issues("Pair").empty()) << ::testing::PrintToString(issues("Pair"));
	EXPECT_EQ(pair->partsColliders.size(), 2U) << "split at the pinch, each ring passing on its own";
	ASSERT_EQ(frame->partsColliders.size(), 1U);
	EXPECT_NEAR(area(frame->partsColliders[0].pointsMeters), 9.0, 1e-4) << "the hole inside the frame is filled";
}

TEST_F(PartsAssetTest, AFlatOnlyItemHasNoColliderAndItsUseAreaGrowsItsFootprint) {
	writeDef("Spot", "<parts>" + block("mat", -0.5F, -0.5F, 0.5F, 0.5F, 0.0F, 0.0F) + "</parts><placements>" + place("mat") + "</placements>");
	const AssetDefinition* def = load("Spot");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Spot").empty()) << ::testing::PrintToString(issues("Spot"));
	EXPECT_TRUE(def->partsColliders.empty());
	EXPECT_FLOAT_EQ(def->parts->bodyTopMeters, 0.0F);
	EXPECT_NEAR(area(def->parts->useAreas[0]), 1.0 + 4.0 * 0.7 + 3.14159 * 0.49, 0.02) << "a little under, for the flattened corners";
}

// An item's height is the greatest top of its parts, a flat part's among them, as its view lifts each: a flat marker
// 2.2 m up over a 0.9 m block makes the item 2.2 m tall, though its body's top, which sight reads, is the block's.
TEST_F(PartsAssetTest, AnItemsHeightIsItsGreatestTopFlatPartsIncluded) {
	writeDef(
		"Marker",
		"<parts>" + block("base", -0.5F, -0.5F, 0.5F, 0.5F, 0.0F, 0.9F) + block("marker", -0.2F, -0.2F, 0.2F, 0.2F, 2.2F, 2.2F) +
			"</parts><placements>" + place("base") + place("marker") + "</placements>"
	);
	const AssetDefinition* def = load("Marker");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Marker").empty()) << ::testing::PrintToString(issues("Marker"));
	EXPECT_FLOAT_EQ(def->parts->bodyTopMeters, 0.9F);
	EXPECT_FLOAT_EQ(partsHeightMeters(*def->parts), 2.2F);
	EXPECT_FLOAT_EQ(partsHeightMeters(PartsAsset{}), 0.0F);
}

TEST_F(PartsAssetTest, APartsScriptAddsPartsAndPlacements) {
	folder.write(
		"ScriptShelf/parts.lua",
		"for i = 0, 2 do\n"
		"  asset:place{ part = 'board', y = 0, x = 0 }\n"
		"end\n"
		"asset:addPart{ name = 'board', footprint = { rect = { minX = -0.5, minY = -0.2, maxX = 0.5, maxY = 0.2 } },"
		" height = { bottom = 0, top = 1.2 }, top = { color = '#9A6A3F' }, sides = { color = '#9A6A3F' } }\n"
		"asset:setHeight('board', { bottom = 0, top = 1.5 })\n"
	);
	writeDef("ScriptShelf", "<partsScript>parts.lua</partsScript>");
	const AssetDefinition* def = load("ScriptShelf");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(hasIssue("ScriptShelf", "overlap in plan and in height")) << "three boards in one place";
	EXPECT_EQ(def->parts->placements.size(), 3U);
	EXPECT_FLOAT_EQ(def->parts->bodyTopMeters, 1.5F);
}

TEST_F(PartsAssetTest, TheFileValidatorKnowsPartsAndTheirDrawings) {
	writeWorkbench();
	folder.write("Workbench/stray.svg", svg(1.0F, 1.0F));
	const ValidationReport report = AssetValidator::validate(folder.root, {});
	size_t orphans = 0;
	for (const ValidationIssue& issue : report.issues) {
		if (issue.message.find("orphan") != std::string::npos) {
			++orphans;
			EXPECT_NE(issue.context.find("stray.svg"), std::string::npos) << issue.context;
		}
		EXPECT_EQ(issue.message.find("Unknown assetType"), std::string::npos);
	}
	EXPECT_EQ(orphans, 1U) << "the twelve drawings are referenced; only the stray file is an orphan";
}

// ─── One fixture per rule of section 5 ──────────────────────────────────────────────────────────────────

TEST_F(PartsAssetTest, Rule1RefusesWhatAPartsDefHasNoneOf) {
	writeDef("Bad", "<worldHeight>1.0</worldHeight><parts>" + block("a", 0, 0, 1, 1, 0, 1) + "</parts><placements>" + place("a") + "</placements>");
	load("Bad");
	EXPECT_TRUE(hasIssue("Bad", "a parts def has no <worldHeight>"));
}

TEST_F(PartsAssetTest, Rule2NamesArePlacedAndUnique) {
	writeDef("Dup", "<parts>" + block("a", 0, 0, 1, 1, 0, 1) + block("a", 0, 0, 1, 1, 1, 2) + "</parts><placements>" + place("a") + "</placements>");
	writeDef("Unknown", "<parts>" + block("a", 0, 0, 1, 1, 0, 1) + "</parts><placements>" + place("a") + place("b") + "</placements>");
	writeDef("Unplaced", "<parts>" + block("a", 0, 0, 1, 1, 0, 1) + block("b", 2, 0, 3, 1, 0, 1) + "</parts><placements>" + place("a") + "</placements>");
	writeDef("Empty", "<parts>" + block("a", 0, 0, 1, 1, 0, 1) + "</parts>");
	load("Dup");
	EXPECT_TRUE(hasIssue("Dup", "two parts are named 'a'"));
	EXPECT_TRUE(hasIssue("Unknown", "names part 'b'"));
	EXPECT_TRUE(hasIssue("Unplaced", "part 'b' is placed nowhere"));
	EXPECT_TRUE(hasIssue("Empty", "places no parts"));
}

TEST_F(PartsAssetTest, Rule3FootprintsHaveSizeAndSides) {
	writeDef("FlatRect", "<parts>" + block("a", 1, 0, 1, 1, 0, 1) + "</parts><placements>" + place("a") + "</placements>");
	writeDef(
		"ManySides",
		"<parts><part name=\"a\"><footprint><round radius=\"0.3\" sides=\"40\"/></footprint><height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/>"
		"<sides color=\"#000000\"/></part></parts><placements>" + place("a") + "</placements>"
	);
	// Thinner than the overlap tolerance, rule 9 could never see them: refused. A millimetre exactly is fine.
	writeDef("ThinRect", "<parts>" + block("a", 0.2F, 0.5F, 0.8F, 0.5008F, 0, 1) + "</parts><placements>" + place("a") + "</placements>");
	writeDef("MillimetreRect", "<parts>" + block("a", 0.0F, 0.0F, 0.8F, 0.001F, 0, 1) + "</parts><placements>" + place("a") + "</placements>");
	writeDef(
		"ThinRound",
		"<parts><part name=\"a\"><footprint><round radius=\"0.0004\" sides=\"6\"/></footprint><height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/>"
		"<sides color=\"#000000\"/></part></parts><placements>" + place("a") + "</placements>"
	);
	load("FlatRect");
	EXPECT_TRUE(hasIssue("FlatRect", "needs max > min on both axes"));
	EXPECT_TRUE(hasIssue("ManySides", "whole number of sides, 3 to 32"));
	EXPECT_TRUE(hasIssue("ThinRect", "thinner than the overlap tolerance"));
	EXPECT_TRUE(hasIssue("ThinRound", "thinner than the overlap tolerance"));
	EXPECT_FALSE(hasIssue("MillimetreRect", "thinner than the overlap tolerance"));
}

TEST_F(PartsAssetTest, Rule3RefusesFewSidesNoRadiusAndAFractionOfASide) {
	const auto roundPart = [&](const std::string& name, const std::string& round) {
		writeDef(
			name,
			"<parts><part name=\"drum\"><footprint>" + round + "</footprint><height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/>"
			"<sides color=\"#000000\"/></part></parts><placements>" + place("drum") + "</placements>"
		);
	};
	roundPart("TwoSides", "<round radius=\"0.3\" sides=\"2\"/>");
	roundPart("NoRadius", "<round radius=\"0\" sides=\"6\"/>");
	roundPart("PartSide", "<round radius=\"0.3\" sides=\"4.6\"/>");
	folder.write("ScriptSide/parts.lua", "asset:setFootprint('drum', { round = { radius = 0.3, sides = 4.6 } })\n");
	writeDef(
		"ScriptSide",
		"<partsScript>parts.lua</partsScript><parts><part name=\"drum\"><footprint><round radius=\"0.3\" sides=\"6\"/></footprint>"
		"<height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/><sides color=\"#000000\"/></part></parts><placements>" + place("drum") + "</placements>"
	);
	load("TwoSides");
	for (const char* name : {"TwoSides", "NoRadius", "PartSide", "ScriptSide"}) {
		EXPECT_TRUE(hasIssue(name, "whole number of sides, 3 to 32")) << name;
	}
}

TEST_F(PartsAssetTest, Rule4HeightsAndARaisedFlatPartRestsOnSomething) {
	writeDef("Upside", "<parts>" + block("a", 0, 0, 1, 1, 1, 0.5F) + "</parts><placements>" + place("a") + "</placements>");
	writeDef(
		"FlatSides",
		"<parts><part name=\"rug\"><footprint>" + rect(0, 0, 1, 1) +
			"</footprint><height bottom=\"0\" top=\"0\"/><top color=\"#000000\"/><sides color=\"#000000\"/></part></parts><placements>" +
			place("rug") + "</placements>"
	);
	// A cloth on a table rests on it; one hanging past the table's edge doesn't.
	const std::string table = block("table", -0.5F, -0.5F, 0.5F, 0.5F, 0.0F, 0.75F);
	writeDef(
		"Cloth",
		"<parts>" + table + block("cloth", -0.4F, -0.4F, 0.4F, 0.4F, 0.75F, 0.75F) + "</parts><placements>" + place("table") + place("cloth") + "</placements>"
	);
	writeDef(
		"Overhang",
		"<parts>" + table + block("cloth", -0.4F, -0.4F, 0.4F, 0.4F, 0.75F, 0.75F) + "</parts><placements>" + place("table") +
			place("cloth", 0.3F, 0.0F) + "</placements>"
	);
	load("Upside");
	EXPECT_TRUE(hasIssue("Upside", "0 <= bottom <= top"));
	EXPECT_TRUE(hasIssue("FlatSides", "drop its <sides>"));
	EXPECT_TRUE(issues("Cloth").empty()) << ::testing::PrintToString(issues("Cloth"));
	EXPECT_TRUE(hasIssue("Overhang", "rests on nothing"));
}

TEST_F(PartsAssetTest, Rule5FacesAreTheFootprintsOwnNamedOnce) {
	folder.write("Faces/end.svg", svg(1.0F, 1.0F));
	folder.write(
		"Faces/Faces.xml",
		partsDef(
			"Faces",
			"<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) +
				"</footprint><height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/><sides color=\"#000000\"><face side=\"top\" drawing=\"end.svg\"/>"
				"<face side=\"left\" drawing=\"end.svg\"/><face side=\"left right\" drawing=\"end.svg\"/></sides></part>"
				"<part name=\"r\"><footprint><round radius=\"0.3\" sides=\"6\"/></footprint><height bottom=\"1\" top=\"2\"/><top color=\"#000000\"/>"
				"<sides color=\"#000000\"><face side=\"front\" drawing=\"end.svg\"/></sides></part></parts><placements>" +
				place("a") + place("r", 0.5F, 0.5F) + "</placements>"
		)
	);
	load("Faces");
	EXPECT_TRUE(hasIssue("Faces", "has no face 'top'"));
	EXPECT_TRUE(hasIssue("Faces", "names face 'left' more than once"));
	EXPECT_TRUE(hasIssue("Faces", "a round's faces have no names"));
}

TEST_F(PartsAssetTest, Rule6DrawingsExistInsideTheItemsFolder) {
	folder.write("Outside.svg", svg(1.0F, 1.0F));
	writeDef(
		"Art",
		"<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top drawing=\"../Outside.svg\"/>"
		"<sides color=\"#000000\" drawing=\"missing.svg\"/></part></parts><placements>" + place("a") + "</placements>"
	);
	load("Art");
	EXPECT_TRUE(hasIssue("Art", "'../Outside.svg' goes up a folder with '..'"));
	EXPECT_TRUE(hasIssue("Art", "'missing.svg' does not exist"));
}

TEST_F(PartsAssetTest, Rule7ProportionsMatchAndDataLodIsANumber) {
	folder.write("Skew/front.svg", svg(1.02F, 1.0F));
	folder.write("Skew/top.svg", svg(1.0F, 1.0F, "<rect data-lod=\"lots\" x=\"0\" y=\"0\" width=\"5\" height=\"5\" fill=\"#000\"/>"));
	writeDef(
		"Skew",
		"<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top drawing=\"top.svg\"/>"
		"<sides color=\"#000000\"><face side=\"front\" drawing=\"front.svg\"/></sides></part></parts><placements>" + place("a") + "</placements>"
	);
	const AssetDefinition* def = load("Skew");
	EXPECT_TRUE(hasIssue("Skew", "their proportions must match")) << "a side drawing 2% off its face";
	EXPECT_TRUE(hasIssue("Skew", "data-lod=\"lots\""));

	// Each use is kept with its verdict, for the asset manager's drawings list.
	ASSERT_NE(def, nullptr);
	ASSERT_EQ(def->parts->drawingChecks.size(), 2U);
	const DrawingUseCheck& front = def->parts->drawingChecks[0];
	EXPECT_EQ(front.file, "front.svg");
	EXPECT_EQ(front.covers, "face front of part 'a'");
	EXPECT_EQ(front.part, std::optional<uint32_t>(0));
	EXPECT_EQ(front.kind, DrawingUseCheck::Kind::Face);
	// The proportion error names its part, as does the art check's error on the top drawing.
	for (const ValidationIssue& issue : AssetRegistry::Get().getValidationReport().issues) {
		if (issue.defName == "Skew" && issue.field == "drawing") {
			EXPECT_EQ(issue.parts, (std::vector<std::string>{"a"})) << issue.message;
		}
	}
	EXPECT_EQ(front.verdict, DrawingUseCheck::Verdict::Mismatch);
	EXPECT_NEAR(front.aspectDifference, 0.02F, 1e-5F);
	EXPECT_NEAR(front.viewBoxSize.x, 102.0F, 1e-4F);
	const DrawingUseCheck& top = def->parts->drawingChecks[1];
	EXPECT_EQ(top.verdict, DrawingUseCheck::Verdict::Matches);
	EXPECT_EQ(top.covers, "the top of part 'a'");
	EXPECT_EQ(top.kind, DrawingUseCheck::Kind::Top);
}

TEST_F(PartsAssetTest, Rule8ArtPastTheViewBoxIsAWarning) {
	folder.write("Spill/top.svg", svg(1.0F, 1.0F, "<rect x=\"90\" y=\"0\" width=\"20\" height=\"10\" fill=\"#000\"/>"));
	writeDef("Spill", "<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top drawing=\"top.svg\"/>"
					   "<sides color=\"#000000\"/></part></parts><placements>" + place("a") + "</placements>");
	load("Spill");
	EXPECT_TRUE(issues("Spill").empty()) << ::testing::PrintToString(issues("Spill"));
	EXPECT_TRUE(hasIssue("Spill", "draws past its viewBox", Severity::Warning));
}

TEST_F(PartsAssetTest, AStrokeOnlyLineOnTheDefaultFillIsAWarning) {
	folder.write(
		"Seam/top.svg",
		svg(1.0F, 1.0F, "<rect x=\"0\" y=\"0\" width=\"100\" height=\"100\" fill=\"#000\"/><line x1=\"0\" y1=\"50\" x2=\"100\" y2=\"50\" stroke=\"#fff\"/>")
	);
	folder.write(
		"Fixed/fixed.svg",
		svg(1.0F, 1.0F, "<rect x=\"0\" y=\"0\" width=\"100\" height=\"100\" fill=\"#000\"/><line fill=\"none\" x1=\"0\" y1=\"50\" x2=\"100\" y2=\"50\" stroke=\"#fff\"/>")
	);
	const std::string tail = "</footprint><height bottom=\"0\" top=\"1\"/><top drawing=\"";
	const std::string end = "\"/><sides color=\"#000000\"/></part></parts><placements>";
	writeDef("Seam", "<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + tail + "top.svg" + end + place("a") + "</placements>");
	writeDef("Fixed", "<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + tail + "fixed.svg" + end + place("a") + "</placements>");
	load("Seam");
	load("Fixed");
	EXPECT_TRUE(hasIssue("Seam", "<line", Severity::Warning));
	EXPECT_TRUE(hasIssue("Seam", "fewer than three points", Severity::Warning));
	EXPECT_TRUE(issues("Fixed", Severity::Warning).empty()) << ::testing::PrintToString(issues("Fixed", Severity::Warning));
}

TEST_F(PartsAssetTest, Rule9OverlappingPartsAreSeparatedAndTheOrderNeverCycles) {
	writeDef("Clash", "<parts>" + block("a", 0, 0, 1, 1, 0, 1) + block("b", 0.5F, 0.5F, 1.5F, 1.5F, 0.5F, 1.5F) + "</parts><placements>" +
						  place("a") + place("b") + "</placements>");
	// A raised board crossing over a box and down onto a slab: the slab before the board (it is lower and they
	// overlap), the board before the box (the box is south of it), and the box before the slab (the slab is south).
	writeDef(
		"Cycle",
		"<parts>" + block("slab", 0.0F, 2.0F, 3.0F, 2.2F, 0.0F, 0.1F) + block("box", 1.0F, 1.5F, 2.0F, 1.9F, 0.0F, 0.5F) +
			block("board", -1.026F, -0.05F, 1.026F, 0.05F, 0.5F, 0.6F) + "</parts><placements>" + place("slab") + place("box") +
			place("board", 0.8F, 1.35F, -46.97F) + "</placements>"
	);
	load("Clash");
	EXPECT_TRUE(hasIssue("Clash", "parts 'a' and 'b' overlap in plan and in height"));
	EXPECT_TRUE(hasIssue("Cycle", "parts order cycles between"));
	EXPECT_TRUE(hasIssue("Cycle", "degrees: board, box, slab"));
}

TEST_F(PartsAssetTest, Rule10TheColliderRingsPassTheNavMeshRules) {
	// Two parts 1 mm apart give one ring with two edges closer than the 3 mm the nav mesh needs.
	writeDef("Sliver", "<parts>" + block("a", 0, 0, 1, 1, 0, 1) + block("b", 0, 1.001F, 1.0F, 2.0F, 0, 1) + block("c", 0.9F, 0.5F, 1.5F, 1.5F, 0, 1) +
						   "</parts><placements>" + place("a") + place("b") + place("c") + "</placements>");
	const AssetDefinition* def = load("Sliver");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(hasIssue("Sliver", "collider ring 0"));
	EXPECT_TRUE(def->partsColliders.empty()) << "a ring the nav mesh can't take is dropped";
}

TEST_F(PartsAssetTest, Rule11AreaShapesAreValidAndEveryUseAreaHasRoom) {
	const std::string body = "<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") + "</placements>";
	writeDef("BadShapes", body + "<useAreas><area name=\"a\"><circle x=\"0\" y=\"1\" radius=\"0\"/>" + rect(1, 1, 0, 2) + "</area></useAreas>");
	writeDef("Cramped", body + "<useAreas><area name=\"slot\">" + rect(-0.25F, 0.5F, 0.25F, 1.0F) + "</area></useAreas>");
	folder.write("Outline/outline.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 50\"><rect x=\"0\" y=\"0\" width=\"100\" height=\"50\" fill=\"none\" stroke=\"#000\"/></svg>");
	writeDef("Outline", body + "<useAreas><drawing file=\"outline.svg\" minX=\"-1\" minY=\"0.5\" maxX=\"1\" maxY=\"1.5\"/></useAreas>");
	load("BadShapes");
	EXPECT_TRUE(hasIssue("BadShapes", "circle with no radius"));
	EXPECT_TRUE(hasIssue("BadShapes", "max isn't above its min"));
	EXPECT_TRUE(hasIssue("Cramped", "use area 'slot' has no room")) << "0.5 m across fits no 0.3 m disc";
	writeDef(
		"Swallowed", "<parts>" + block("slab", -2.0F, -2.0F, 2.0F, 2.0F, 0, 1) + "</parts><placements>" + place("slab") +
						 "</placements><useAreas><area name=\"middle\">" + rect(-0.4F, -0.4F, 0.4F, 0.4F) + "</area></useAreas>"
	);
	load("Swallowed");
	EXPECT_TRUE(hasIssue("Swallowed", "use area 'middle' has no room")) << "wholly inside the body, far from its edges";
	EXPECT_TRUE(hasIssue("Outline", "has no filled shape")) << "strokes are guides, not area";
}

// <usePose> is read with its motion, point, and facing, and the tops of the parts `on` and `hands` name; one with no
// motion, an attribute it does not take, or a part the item does not place exactly once is refused, and so is one on
// a def that is not parts. A sittable's comfort reads as a quality does.
TEST_F(PartsAssetTest, AUsePoseIsReadAndASittableComfort) {
	const std::string body = "<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") + "</placements>";
	writeDef("Chair", "<capabilities><sittable comfort=\"60\"/></capabilities>" + body + "<usePose motion=\"sit\" x=\"0.1\" y=\"0.05\"/>");
	writeDef("Bed", body + "<usePose motion=\"sleep\" x=\"0.2\" facing=\"-90\" on=\"box\"/>");
	writeDef("Bench", body + "<usePose motion=\"workAtSurface\" hands=\"box\"/>");
	writeDef("NoSuchPart", body + "<usePose motion=\"sleep\" on=\"mattress\"/>");
	writeDef(
		"PlacedTwice", "<parts>" + block("leg", -0.1F, -0.1F, 0.1F, 0.1F, 0, 1) + "</parts><placements>" + place("leg") + place("leg", 1.0F) +
						   "</placements><usePose motion=\"work\" hands=\"leg\"/>"
	);
	writeDef("Bare", "<capabilities><sittable/></capabilities>" + body);
	writeDef("NoMotion", body + "<usePose x=\"0\"/>");
	writeDef("BadTurns", "<capabilities><sittable comfort=\"140\"/></capabilities>" + body + "<usePose motion=\"sit\" turns=\"maybe\"/>");
	folder.write(
		"Rock/Rock.xml",
		"<AssetDefinitions><AssetDef><defName>Rock</defName><assetType>procedural</assetType><usePose motion=\"sit\"/></AssetDef></AssetDefinitions>"
	);

	const AssetDefinition* chair = load("Chair");
	ASSERT_NE(chair, nullptr);
	EXPECT_TRUE(issues("Chair").empty()) << ::testing::PrintToString(issues("Chair"));
	ASSERT_TRUE(chair->usePose.has_value());
	EXPECT_EQ(chair->usePose->motion, "sit");
	ASSERT_TRUE(chair->usePose->point.has_value());
	EXPECT_FLOAT_EQ(chair->usePose->point->x, 0.1F);
	EXPECT_FLOAT_EQ(chair->usePose->point->y, 0.05F);
	EXPECT_FALSE(chair->usePose->facingRadians.has_value());
	EXPECT_FALSE(chair->usePose->restTopMeters.has_value()) << "on the ground";
	EXPECT_FALSE(chair->usePose->hands.has_value());
	ASSERT_TRUE(chair->capabilities.sittable.has_value());
	EXPECT_TRUE(chair->capabilities.has(CapabilityType::Sittable));
	EXPECT_FLOAT_EQ(chair->capabilities.sitComfort(), 0.6F);
	const AssetRegistry& registry = AssetRegistry::Get();
	EXPECT_NE(registry.getCapabilityMask(registry.getDefNameId("Chair")) & (1U << static_cast<unsigned>(CapabilityType::Sittable)), 0U);

	const AssetDefinition* bed = registry.getDefinition("Bed");
	ASSERT_TRUE(bed != nullptr && bed->usePose.has_value());
	ASSERT_TRUE(bed->usePose->facingRadians.has_value());
	EXPECT_FLOAT_EQ(*bed->usePose->facingRadians, glm::radians(-90.0F));
	ASSERT_TRUE(bed->usePose->point.has_value());
	EXPECT_FLOAT_EQ(bed->usePose->point->x, 0.2F);
	EXPECT_FLOAT_EQ(bed->usePose->point->y, 0.0F);
	ASSERT_TRUE(bed->usePose->restTopMeters.has_value());
	EXPECT_FLOAT_EQ(*bed->usePose->restTopMeters, 1.0F) << "the top of the part it lies on";

	const AssetDefinition* bench = registry.getDefinition("Bench");
	ASSERT_TRUE(bench != nullptr && bench->usePose.has_value());
	EXPECT_FALSE(bench->usePose->point.has_value()) << "he stays where he walked to";
	ASSERT_TRUE(bench->usePose->hands.has_value());
	EXPECT_FLOAT_EQ(bench->usePose->hands->topMeters, 1.0F);
	EXPECT_EQ(bench->usePose->hands->outline.size(), 4U);

	EXPECT_TRUE(hasIssue("NoSuchPart", "on='mattress' names a part the item places nowhere"));
	EXPECT_FALSE(registry.getDefinition("NoSuchPart")->usePose.has_value());
	EXPECT_TRUE(hasIssue("PlacedTwice", "hands='leg' names a part the item places more than once"));
	EXPECT_FALSE(registry.getDefinition("PlacedTwice")->usePose.has_value());
	EXPECT_FLOAT_EQ(bed->capabilities.sitComfort(), 0.0F);

	const AssetDefinition* bare = registry.getDefinition("Bare");
	ASSERT_NE(bare, nullptr);
	EXPECT_FALSE(bare->usePose.has_value());
	EXPECT_FLOAT_EQ(bare->capabilities.sitComfort(), 0.5F) << "left out, a comfort is the default quality";

	EXPECT_TRUE(hasIssue("NoMotion", "<usePose> needs motion"));
	EXPECT_FALSE(registry.getDefinition("NoMotion")->usePose.has_value());
	EXPECT_TRUE(hasIssue("BadTurns", "<usePose> turns is not read"));
	EXPECT_FALSE(registry.getDefinition("BadTurns")->usePose.has_value());
	EXPECT_TRUE(hasIssue("BadTurns", "<sittable> comfort must be a number from 0 to 100"));
	EXPECT_FALSE(registry.getDefinition("BadTurns")->capabilities.sittable.has_value());
	EXPECT_TRUE(hasIssue("Rock", "<usePose> is for a parts def"));
}

// A <cover> in a <usePose> names its script, in the item's folder, and hands it every other attribute as written; it
// takes the footprint of the part he lies on measured from his head in his own frame. One whose pose has no part,
// point, or facing, or that names no script, is refused with its pose; one whose script is not there covers nobody.
TEST_F(PartsAssetTest, AUsePosesCoverIsReadInTheSleepersFrame) {
	const std::string body = "<parts>" + block("mattress", -1.0F, -0.4F, 1.0F, 0.4F, 0, 0.3F) + "</parts><placements>" + place("mattress") + "</placements>";
	const std::string lying = "<usePose motion=\"sleep\" x=\"-0.7\" y=\"0\" facing=\"-90\" on=\"mattress\">";
	folder.write("Covered/spread.lua", "");
	writeDef("Covered", body + lying + "<cover script=\"spread.lua\" color=\"#6B7A56\" upTo=\"0.5\" anythingElse=\"its script's\"/></usePose>");
	writeDef("Bare", body + lying + "</usePose>");
	writeDef("OnTheGround", body + "<usePose motion=\"sleep\" x=\"-0.7\" y=\"0\" facing=\"-90\"><cover script=\"spread.lua\"/></usePose>");
	writeDef("NoScript", body + lying + "<cover color=\"#6B7A56\"/></usePose>");
	writeDef("ScriptNotThere", body + lying + "<cover script=\"spread.lua\"/></usePose>");
	writeDef("Pillow", body + lying + "<pillow/></usePose>");
	folder.write("Quilted/spread.lua", "");
	writeDef("Quilted", body + lying + "<cover script=\"spread.lua\"><patch/></cover></usePose>");
	folder.write("TwoCovers/spread.lua", "");
	writeDef("TwoCovers", body + lying + "<cover script=\"spread.lua\"/><cover script=\"spread.lua\"/></usePose>");

	const AssetDefinition* covered = load("Covered");
	ASSERT_NE(covered, nullptr);
	EXPECT_TRUE(issues("Covered").empty()) << ::testing::PrintToString(issues("Covered"));
	ASSERT_TRUE(covered->usePose.has_value() && covered->usePose->cover.has_value());
	const UseCover& cover = *covered->usePose->cover;
	EXPECT_EQ(cover.scriptPath, "spread.lua");
	EXPECT_EQ(cover.script, folder.root / "Covered" / "spread.lua");
	EXPECT_EQ(cover.params.getString("color"), "#6B7A56");
	EXPECT_FLOAT_EQ(cover.params.getFloat("upTo"), 0.5F);
	EXPECT_EQ(cover.params.getString("anythingElse"), "its script's") << "what an attribute means is the script's to say";
	EXPECT_FALSE(cover.params.has("script"));
	// His head is 0.3 m in from the head end and he faces a quarter turn back from the item's front, so the foot end,
	// 1.7 m along the item's +x from his head, is 1.7 m along his own +y (lying, his feet are the way he faces), and the
	// mattress is 0.4 m either side of him.
	ASSERT_EQ(cover.outline.size(), 4U);
	glm::vec2 low{1.0e9F};
	glm::vec2 high{-1.0e9F};
	for (const glm::vec2 point : cover.outline) {
		low = glm::min(low, point);
		high = glm::max(high, point);
	}
	EXPECT_NEAR(low.x, -0.4F, 1e-4F);
	EXPECT_NEAR(high.x, 0.4F, 1e-4F);
	EXPECT_NEAR(low.y, -0.3F, 1e-4F);
	EXPECT_NEAR(high.y, 1.7F, 1e-4F);

	const AssetRegistry&   registry = AssetRegistry::Get();
	const AssetDefinition* bare = registry.getDefinition("Bare");
	ASSERT_TRUE(bare != nullptr && bare->usePose.has_value());
	EXPECT_FALSE(bare->usePose->cover.has_value());

	EXPECT_TRUE(hasIssue("OnTheGround", "<cover> lies over a creature on a part"));
	EXPECT_FALSE(registry.getDefinition("OnTheGround")->usePose.has_value());
	EXPECT_TRUE(hasIssue("NoScript", "<cover> needs script"));
	EXPECT_FALSE(registry.getDefinition("NoScript")->usePose.has_value());
	EXPECT_TRUE(hasIssue("ScriptNotThere", "the <cover>'s script does not exist"));
	ASSERT_TRUE(registry.getDefinition("ScriptNotThere")->usePose.has_value()) << "he still lies in it";
	EXPECT_FALSE(registry.getDefinition("ScriptNotThere")->usePose->cover.has_value());
	EXPECT_TRUE(hasIssue("Pillow", "<usePose> holds <pillow>"));
	EXPECT_FALSE(registry.getDefinition("Pillow")->usePose.has_value());
	EXPECT_TRUE(hasIssue("Quilted", "<cover> holds <patch>"));
	EXPECT_FALSE(registry.getDefinition("Quilted")->usePose.has_value());
	EXPECT_TRUE(hasIssue("TwoCovers", "<usePose> holds more than one <cover>"));
	EXPECT_FALSE(registry.getDefinition("TwoCovers")->usePose.has_value());
}

TEST_F(PartsAssetTest, AnXmlRectAndADrawingOfItGiveTheSameArea) {
	const std::string body = "<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") + "</placements>";
	folder.write("Drawn/front.svg", svg(2.0F, 1.0F));
	writeDef("Drawn", body + "<useAreas><drawing file=\"front.svg\" minX=\"-1\" minY=\"0.5\" maxX=\"1\" maxY=\"1.5\"/></useAreas>");
	writeDef("Written", body + "<useAreas>" + rect(-1, 0.5F, 1, 1.5F) + "</useAreas>");
	const AssetDefinition* drawn = load("Drawn");
	const AssetDefinition* written = AssetRegistry::Get().getDefinition("Written");
	ASSERT_NE(drawn, nullptr);
	ASSERT_NE(written, nullptr);
	EXPECT_TRUE(issues("Drawn").empty()) << ::testing::PrintToString(issues("Drawn"));
	ASSERT_EQ(drawn->parts->useAreas[0].polygons.size(), 1U);
	ASSERT_EQ(written->parts->useAreas[0].polygons.size(), 1U);
	const auto& fromDrawing = drawn->parts->useAreas[0].polygons[0].outer;
	const auto& fromXml = written->parts->useAreas[0].polygons[0].outer;
	ASSERT_EQ(fromDrawing.size(), fromXml.size());
	for (size_t i = 0; i < fromDrawing.size(); ++i) {
		EXPECT_NEAR(fromDrawing[i].x, fromXml[i].x, 1e-5F);
		EXPECT_NEAR(fromDrawing[i].y, fromXml[i].y, 1e-5F);
	}
}

// ─── Overlays (sections 14.4 and 16) ──────────────────────────────────────────────────────────────────────

namespace {

	bool insideRing(const std::vector<glm::vec2>& ring, glm::vec2 point) {
		bool inside = false;
		for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
			if ((ring[i].y > point.y) != (ring[j].y > point.y) &&
				point.x < (ring[j].x - ring[i].x) * (point.y - ring[i].y) / (ring[j].y - ring[i].y) + ring[i].x) {
				inside = !inside;
			}
		}
		return inside;
	}

	bool insideArea(const std::vector<AreaPolygon>& polygons, glm::vec2 point) {
		bool inside = false;
		for (const AreaPolygon& polygon : polygons) {
			inside ^= insideRing(polygon.outer, point);
			for (const auto& hole : polygon.holes) {
				inside ^= insideRing(hole, point);
			}
		}
		return inside;
	}

	float hatchedArea(const std::vector<HatchLine>& lines, float spacing) {
		float length = 0.0F;
		for (const HatchLine& line : lines) {
			length += std::hypot(line.to.x - line.from.x, line.to.y - line.from.y);
		}
		return length * spacing;
	}

	constexpr float kSpacing = 0.1F;

} // namespace

TEST_F(PartsAssetTest, OverlaysTurnTheAreasFootprintsAndColliderWithTheItem) {
	writeWorkbench();
	const AssetDefinition* def = load("Workbench");
	ASSERT_NE(def, nullptr);
	const uint32_t	   turn = turnQuantaFromDegrees(35.0);
	const float		   radians = turnRadiansFromQuanta(turn);
	const ItemOverlays overlays = itemOverlays(*def, turn, kSpacing);
	EXPECT_EQ(overlays.turnQuanta, turn);

	// The use area is the def's own polygon, each vertex turned.
	ASSERT_EQ(overlays.useAreas.size(), 1U);
	const auto& source = def->parts->useAreas[0].polygons[0].outer;
	const auto& turned = overlays.useAreas[0].polygons[0].outer;
	ASSERT_EQ(turned.size(), source.size());
	for (size_t i = 0; i < source.size(); ++i) {
		const glm::vec2 expected = turnedPoint(source[i], radians);
		EXPECT_NEAR(turned[i].x, expected.x, 1e-5F);
		EXPECT_NEAR(turned[i].y, expected.y, 1e-5F);
	}
	// Its fill covers it: 2.4 m by 0.7 m.
	const cedar::TessellatedMesh& fill = overlays.useAreas[0].fill;
	double							 filled = 0.0;
	for (size_t i = 0; i + 2 < fill.indices.size(); i += 3) {
		const cedar::Vec2& a = fill.vertices[fill.indices[i]];
		const cedar::Vec2& b = fill.vertices[fill.indices[i + 1]];
		const cedar::Vec2& c = fill.vertices[fill.indices[i + 2]];
		filled += std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) * 0.5;
	}
	EXPECT_NEAR(filled, 2.4 * 0.7, 1e-3);
	EXPECT_TRUE(insideArea(overlays.useAreas[0].polygons, overlays.useAreas[0].labelPoint));

	// A footprint a placement, the vise's at its offset; the collider's one ring.
	ASSERT_EQ(overlays.footprints.size(), 4U);
	const glm::vec2 viseCorner = turnedPoint(def->parts->placedFootprints[2][0], radians);
	EXPECT_NEAR(overlays.footprints[2][0].x, viseCorner.x, 1e-5F);
	EXPECT_NEAR(overlays.footprints[2][0].y, viseCorner.y, 1e-5F);
	ASSERT_EQ(overlays.collider.size(), 1U);
	EXPECT_NEAR(std::abs(area(overlays.collider[0])), 3.0 + 0.32 * 0.04, 1e-4);

	// The hatching lies inside the clearance, edge to edge, and covers it.
	ASSERT_FALSE(overlays.clearanceHatch.empty());
	for (const HatchLine& line : overlays.clearanceHatch) {
		EXPECT_NEAR(line.to.x - line.from.x, line.to.y - line.from.y, 1e-4F) << "parallel to the screen's diagonal";
		EXPECT_TRUE(insideArea(overlays.clearance.polygons, (line.from + line.to) * 0.5F));
	}
	EXPECT_NEAR(hatchedArea(overlays.clearanceHatch, kSpacing), 3.0F * 0.7F, 0.05F * 3.0F * 0.7F);
}

TEST_F(PartsAssetTest, OverlaysOfAnAreaInTwoPiecesAndAClearanceApartFromItsMargin) {
	// A use area of two separate rects, and a clearance of a margin and a drawn apron 0.5 m clear of it.
	folder.write("Apart/apron.svg", svg(1.0F, 0.5F));
	writeDef(
		"Apart",
		"<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") +
			"</placements><useAreas><area name=\"ends\">" + rect(-1.5F, -0.5F, -0.5F, 0.5F) + rect(0.5F, -0.5F, 1.5F, 0.5F) +
			"</area></useAreas><clearance marginMeters=\"0.1\"><drawing file=\"apron.svg\" minX=\"-0.5\" minY=\"1.1\" maxX=\"0.5\" maxY=\"1.6\"/></clearance>"
	);
	const AssetDefinition* def = load("Apart");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Apart").empty()) << ::testing::PrintToString(issues("Apart"));
	const ItemOverlays overlays = itemOverlays(*def, turnQuantaFromDegrees(20.0), kSpacing);

	ASSERT_EQ(overlays.useAreas.size(), 1U);
	EXPECT_EQ(overlays.useAreas[0].polygons.size(), 2U) << "two pieces stay two polygons";
	EXPECT_TRUE(insideArea(overlays.useAreas[0].polygons, overlays.useAreas[0].labelPoint));
	EXPECT_EQ(overlays.clearance.polygons.size(), 2U) << "the margin and the apron don't meet";
	for (const AreaPolygon& piece : overlays.clearance.polygons) {
		const bool hatched = std::any_of(overlays.clearanceHatch.begin(), overlays.clearanceHatch.end(), [&](const HatchLine& line) {
			return insideArea({piece}, (line.from + line.to) * 0.5F);
		});
		EXPECT_TRUE(hatched) << "each piece is hatched";
	}

	// Each shape keeps where it came from.
	ASSERT_EQ(def->parts->useAreas[0].shapes.size(), 2U);
	EXPECT_EQ(def->parts->useAreas[0].shapes[0].kind, AuthoredAreaShape::Kind::Rect);
	ASSERT_EQ(def->parts->clearance.shapes.size(), 2U);
	EXPECT_EQ(def->parts->clearance.shapes[0].kind, AuthoredAreaShape::Kind::Margin);
	EXPECT_EQ(def->parts->clearance.shapes[1].kind, AuthoredAreaShape::Kind::Drawing);
	EXPECT_EQ(def->parts->clearance.shapes[1].file, "apron.svg");
}

TEST_F(PartsAssetTest, HatchingSkipsHolesAndMarksEveryPiece) {
	AreaPolygon framed;
	framed.outer = {{0.0F, 0.0F}, {2.0F, 0.0F}, {2.0F, 2.0F}, {0.0F, 2.0F}};
	framed.holes = {{{0.5F, 0.5F}, {0.5F, 1.5F}, {1.5F, 1.5F}, {1.5F, 0.5F}}};
	const float spacing = 0.05F;
	const auto	lines = hatchLines({framed}, spacing);
	ASSERT_FALSE(lines.empty());
	for (const HatchLine& line : lines) {
		const glm::vec2 middle = (line.from + line.to) * 0.5F;
		EXPECT_FALSE(middle.x > 0.5F && middle.x < 1.5F && middle.y > 0.5F && middle.y < 1.5F) << "a piece in the hole";
	}
	EXPECT_NEAR(hatchedArea(lines, spacing), 3.0F, 0.05F * 3.0F);

	// A sliver along the lines' own direction, too thin to meet one of them, still gets the one through its middle.
	AreaPolygon sliver;
	sliver.outer = {{0.0F, 0.0F}, {1.0F, 1.0F}, {0.99F, 1.01F}, {-0.01F, 0.01F}};
	const auto thin = hatchLines({sliver}, 0.1F);
	ASSERT_EQ(std::count_if(thin.begin(), thin.end(), [](const HatchLine& line) { return line.middle; }), 1);
	EXPECT_FALSE(thin.empty());

	// A square a kilometre across is capped, not a million lines.
	AreaPolygon huge;
	huge.outer = {{0.0F, 0.0F}, {1000.0F, 0.0F}, {1000.0F, 1000.0F}, {0.0F, 1000.0F}};
	EXPECT_LE(static_cast<int64_t>(hatchLines({huge}, 0.01F).size()), kMaxHatchLinesPerPolygon + 1);
}

TEST_F(PartsAssetTest, ALabelPointLiesInsideAnLAndAC) {
	AreaPolygon shapeL;
	shapeL.outer = {{0.0F, 0.0F}, {3.0F, 0.0F}, {3.0F, 0.5F}, {0.5F, 0.5F}, {0.5F, 3.0F}, {0.0F, 3.0F}};
	AreaPolygon shapeC;
	shapeC.outer = {{0.0F, 0.0F}, {3.0F, 0.0F}, {3.0F, 0.5F}, {0.5F, 0.5F}, {0.5F, 2.5F}, {3.0F, 2.5F}, {3.0F, 3.0F}, {0.0F, 3.0F}};
	// Two offset rectangles stacked as a step: the middle height runs along the step's edge.
	AreaPolygon shapeStep;
	shapeStep.outer = {{0.0F, 0.0F}, {2.0F, 0.0F}, {2.0F, 1.0F}, {3.0F, 1.0F}, {3.0F, 2.0F}, {1.0F, 2.0F}, {1.0F, 1.0F}, {0.0F, 1.0F}};
	for (const AreaPolygon& shape : {shapeL, shapeC, shapeStep}) {
		const glm::vec2 point = pointInside(shape);
		EXPECT_TRUE(insideRing(shape.outer, point));
		// Strictly inside: clear of every edge.
		for (size_t i = 0; i < shape.outer.size(); ++i) {
			const glm::vec2 from = shape.outer[i];
			const glm::vec2 to = shape.outer[(i + 1) % shape.outer.size()];
			const glm::vec2 along = to - from;
			const float		fraction = std::clamp(glm::dot(point - from, along) / glm::dot(along, along), 0.0F, 1.0F);
			EXPECT_GT(glm::length(point - (from + along * fraction)), 0.01F) << "on edge " << i;
		}
	}
}

// ─── Touching, rounding, and the collider's islands ─────────────────────────────────────────────────────

TEST_F(PartsAssetTest, APartTouchingAnotherWithinRoundingIsATouchNotAnOverlap) {
	// The leg's corner is 11 micrometres inside the slab: under the millimetre the geometry rounds to.
	writeDef(
		"Touch",
		"<parts>" + block("slab", -0.5F, -0.3F, 0.5F, 0.3F, 0.0F, 0.8F) + block("leg", -0.05F, -0.05F, 0.05F, 0.05F, 0.0F, 0.8F) +
			"</parts><placements>" + place("slab") + place("leg", 0.5707F, 0.0F, 45.0F) + "</placements>"
	);
	const AssetDefinition* def = load("Touch");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Touch").empty()) << ::testing::PrintToString(issues("Touch"));
	EXPECT_EQ(def->partsColliders.size(), 2U) << "the leg's corner touches the slab's edge at a point, so the union splits there";
}

TEST_F(PartsAssetTest, PartsSharingAnEdgeAtThirtyDegreesTouchAndARealOverlapStillFails) {
	writeDef(
		"Shared",
		"<parts>" + block("near", 0.0F, 0.0F, 1.0F, 0.5F, 0.0F, 0.9F) + block("far", 0.0F, 0.5F, 1.0F, 1.0F, 0.0F, 0.9F) + "</parts><placements>" +
			place("near", 0.0F, 0.0F, 30.0F) + place("far", 0.0F, 0.0F, 30.0F) + "</placements>"
	);
	writeDef(
		"Deep",
		"<parts>" + block("near", 0.0F, 0.0F, 1.0F, 0.5F, 0.0F, 0.9F) + block("far", 0.0F, 0.45F, 1.0F, 1.0F, 0.0F, 0.9F) + "</parts><placements>" +
			place("near", 0.0F, 0.0F, 30.0F) + place("far", 0.0F, 0.0F, 30.0F) + "</placements>"
	);
	const AssetDefinition* shared = load("Shared");
	ASSERT_NE(shared, nullptr);
	EXPECT_TRUE(issues("Shared").empty()) << ::testing::PrintToString(issues("Shared"));
	EXPECT_EQ(shared->partsColliders.size(), 1U);
	EXPECT_TRUE(hasIssue("Deep", "overlap in plan and in height")) << "5 cm deep is an overlap";
}

TEST_F(PartsAssetTest, AnIslandInsideAFilledHoleAddsNoColliderRing) {
	writeDef(
		"Moat",
		"<parts>" + block("bar", 0.0F, 0.0F, 3.0F, 0.5F, 0.0F, 0.5F) + block("post", 0.0F, 0.0F, 0.5F, 2.0F, 0.0F, 0.5F) +
			block("plinth", 1.2F, 1.2F, 1.8F, 1.8F, 0.0F, 0.5F) + "</parts><placements>" + place("bar") + place("bar", 0.0F, 2.5F) +
			place("post", 0.0F, 0.5F) + place("post", 2.5F, 0.5F) + place("plinth") + "</placements>"
	);
	const AssetDefinition* def = load("Moat");
	ASSERT_NE(def, nullptr);
	ASSERT_EQ(def->partsColliders.size(), 1U) << "the plinth stands in the filled hole";
	EXPECT_NEAR(area(def->partsColliders[0].pointsMeters), 9.0, 1e-4);
}

TEST_F(PartsAssetTest, ALegTouchingAnySideOfASlabAtACornerKeepsItsRing) {
	// The leg's corner on the slab's left, right, top, and bottom side: the right one is the touch above mirrored.
	const std::vector<std::pair<std::string, glm::vec2>> sides = {
		{"Left", {-0.5707F, 0.0F}}, {"Right", {0.5707F, 0.0F}}, {"Top", {0.0F, -0.3707F}}, {"Bottom", {0.0F, 0.3707F}}};
	for (const auto& [name, at] : sides) {
		writeDef(
			name,
			"<parts>" + block("slab", -0.5F, -0.3F, 0.5F, 0.3F, 0.0F, 0.8F) + block("leg", -0.05F, -0.05F, 0.05F, 0.05F, 0.0F, 0.8F) +
				"</parts><placements>" + place("slab") + place("leg", at.x, at.y, 45.0F) + "</placements>"
		);
	}
	load("Left");
	for (const auto& [name, at] : sides) {
		const AssetDefinition* def = AssetRegistry::Get().getDefinition(name);
		ASSERT_NE(def, nullptr) << name;
		EXPECT_TRUE(issues(name).empty()) << name << ::testing::PrintToString(issues(name));
		EXPECT_EQ(def->partsColliders.size(), 2U) << name << ": the slab's ring and the leg's";
	}
}

TEST_F(PartsAssetTest, Rule9AnOverlapIsOneOverAMillimetreDeepWhateverItsLength) {
	const auto pair = [&](const std::string& name, const std::string& parts, const std::string& placements) {
		writeDef(name, "<parts>" + parts + "</parts><placements>" + placements + "</placements>");
	};
	// A box flush on a turned slab's front edge never overlaps it, at any turn.
	const std::vector<int> turns = {1, 7, 23, 37, 61, 89, 133, 271};
	for (const int turn : turns) {
		pair(
			"Flush" + std::to_string(turn),
			block("slab", -0.5F, -0.3F, 0.5F, 0.3F, 0.0F, 0.5F) + block("box", 0.15F, 0.3F, 0.25F, 0.4F, 0.0F, 0.5F),
			place("slab", 0.0F, 0.0F, static_cast<float>(turn)) + place("box", 0.0F, 0.0F, static_cast<float>(turn))
		);
	}
	// A 400 x 20 mm board reaching 9 mm into a block at its end, and a 20 mm leg 9 mm into a slab, overlap.
	pair("BoardEnd", block("board", 0.0F, 0.0F, 0.4F, 0.02F, 0.0F, 0.5F) + block("block", 0.391F, -0.1F, 0.8F, 0.1F, 0.0F, 0.5F), place("board") + place("block"));
	pair("LegIn", block("slab", 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.5F) + block("leg", -0.01F, 0.4F, 0.01F, 0.42F, 0.0F, 0.5F), place("slab") + place("leg", -0.001F, 0.0F));
	// Half a millimetre deep is a touch; two millimetres is an overlap.
	pair("HalfMillimetre", block("first", 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.5F) + block("second", 0.9995F, 0.0F, 2.0F, 1.0F, 0.0F, 0.5F), place("first") + place("second"));
	pair("TwoMillimetres", block("first", 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.5F) + block("second", 0.998F, 0.0F, 2.0F, 1.0F, 0.0F, 0.5F), place("first") + place("second"));
	load("BoardEnd");
	for (const int turn : turns) {
		const std::string name = "Flush" + std::to_string(turn);
		EXPECT_FALSE(hasIssue(name, "overlap in plan")) << name;
	}
	EXPECT_TRUE(hasIssue("BoardEnd", "overlap in plan"));
	EXPECT_TRUE(hasIssue("LegIn", "overlap in plan"));
	EXPECT_FALSE(hasIssue("HalfMillimetre", "overlap in plan"));
	EXPECT_TRUE(hasIssue("TwoMillimetres", "overlap in plan"));
}

TEST_F(PartsAssetTest, Rule9APartWhollyInsideAnotherAndARoundAgainstARect) {
	const auto pair = [&](const std::string& name, const std::string& parts, const std::string& placements) {
		writeDef(name, "<parts>" + parts + "</parts><placements>" + placements + "</placements>");
	};
	const auto drum = [](const std::string& name) {
		return "<part name=\"" + name + "\"><footprint><round radius=\"0.2\" sides=\"8\"/></footprint><height bottom=\"0\" top=\"0.5\"/>"
			   "<top color=\"#000000\"/><sides color=\"#000000\"/></part>";
	};
	pair("Inside", block("slab", 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.5F) + block("box", 0.4F, 0.4F, 0.5F, 0.5F, 0.0F, 0.5F), place("slab") + place("box"));
	// An 8-sided round of radius 0.2 has flat ends left and right at its inradius, 0.2 cos(22.5 degrees).
	const float inradius = 0.2F * std::cos(3.14159265F / 8.0F);
	pair("DrumIn", drum("drum") + block("slab", 0.0F, -0.5F, 1.0F, 0.5F, 0.0F, 0.5F), place("drum", inradius - 0.01F, 0.0F) + place("slab"));
	pair("DrumFlush", drum("drum") + block("slab", 0.0F, -0.5F, 1.0F, 0.5F, 0.0F, 0.5F), place("drum", -inradius, 0.0F) + place("slab"));
	load("Inside");
	EXPECT_TRUE(hasIssue("Inside", "overlap in plan and in height"));
	EXPECT_TRUE(hasIssue("DrumIn", "overlap in plan and in height"));
	EXPECT_FALSE(hasIssue("DrumFlush", "overlap in plan"));
}

// ─── The art check (rule 6) and area fill rules ─────────────────────────────────────────────────────────

TEST_F(PartsAssetTest, Rule6TheEngineArtCheckRefusesWhatLoadSvgDrops) {
	const std::string open = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\">";
	const std::string square = "<rect x=\"0\" y=\"0\" width=\"100\" height=\"100\" fill=\"#808080\"/>";
	const std::vector<std::pair<std::string, std::string>> kinds = {
		{"use", open + "<rect id=\"r\" width=\"100\" height=\"100\" fill=\"#000\"/><use href=\"#r\"/></svg>"},
		{"text", open + square + "<text x=\"1\" y=\"10\">hi</text></svg>"},
		{"image", open + square + "<image href=\"x.png\" width=\"10\" height=\"10\"/></svg>"},
		{"filter", open + "<rect width=\"100\" height=\"100\" fill=\"#000\" filter=\"url(#f)\"/></svg>"},
		{"mask", open + "<rect width=\"100\" height=\"100\" fill=\"#000\" mask=\"url(#m)\"/></svg>"},
		{"clip", open + "<rect width=\"100\" height=\"100\" fill=\"#000\" clip-path=\"url(#c)\"/></svg>"},
		{"pattern", open + "<defs><pattern id=\"p\" width=\"10\" height=\"10\"/></defs><rect width=\"100\" height=\"100\" fill=\"url(#p)\"/></svg>"},
		{"dangling", open + "<rect width=\"100\" height=\"100\" fill=\"url(#nothing)\"/></svg>"},
		{"nothing", open + "<g/></svg>"},
	};
	std::string partsXml;
	std::string placements;
	float		x = 0.0F;
	for (const auto& [kind, text] : kinds) {
		folder.write("Art/" + kind + ".svg", text);
		partsXml += "<part name=\"" + kind + "\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top drawing=\"" +
					kind + ".svg\"/><sides color=\"#000000\"/></part>";
		placements += place(kind, x);
		x += 2.0F;
	}
	writeDef("Art", "<parts>" + partsXml + "</parts><placements>" + placements + "</placements>");
	load("Art");
	EXPECT_TRUE(hasIssue("Art", "<use> is not drawn by loadSVG"));
	EXPECT_TRUE(hasIssue("Art", "<text> is not drawn by loadSVG"));
	EXPECT_TRUE(hasIssue("Art", "<image> is not drawn by loadSVG"));
	EXPECT_TRUE(hasIssue("Art", "has a filter"));
	EXPECT_TRUE(hasIssue("Art", "has a mask"));
	EXPECT_TRUE(hasIssue("Art", "has a clip-path"));
	EXPECT_TRUE(hasIssue("Art", "pattern.svg:1: <rect> paints with url(#p), which names no gradient"));
	EXPECT_TRUE(hasIssue("Art", "dangling.svg:1: <rect> paints with url(#nothing), which names no gradient"));
	EXPECT_TRUE(hasIssue("Art", "nothing.svg: draws nothing"));
}

TEST_F(PartsAssetTest, Rule6RefusesDrawingAndScriptNamesTheGameMayNotOpen) {
	writeDef(
		"Paths",
		"<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top drawing=\"@shared/top.svg\"/>"
		"<sides color=\"#000000\" drawing=\"/elsewhere/side.svg\"><face side=\"front\" drawing=\"con.svg\"/></sides></part></parts><placements>" + place("a") +
			"</placements><partsScript>nul.lua</partsScript>"
	);
	writeDef(
		"CoverPath",
		"<parts>" + block("mattress", -1.0F, -0.4F, 1.0F, 0.4F, 0, 0.3F) + "</parts><placements>" + place("mattress") +
			"</placements><usePose motion=\"sleep\" x=\"-0.7\" y=\"0\" facing=\"-90\" on=\"mattress\"><cover script=\"aux.lua\"/></usePose>"
	);
	const AssetDefinition* covered = load("CoverPath");
	ASSERT_NE(covered, nullptr);
	EXPECT_TRUE(hasIssue("CoverPath", "'aux.lua' names a Windows device"));
	ASSERT_TRUE(covered->usePose.has_value());
	EXPECT_FALSE(covered->usePose->cover.has_value());
	load("Paths");
	EXPECT_TRUE(hasIssue("Paths", "'@shared/top.svg' is outside the item's folder"));
	EXPECT_TRUE(hasIssue("Paths", "'/elsewhere/side.svg' is outside the item's folder"));
	EXPECT_TRUE(hasIssue("Paths", "drawing 'con.svg' names a Windows device"));
	EXPECT_TRUE(hasIssue("Paths", "'nul.lua' names a Windows device"));
}

TEST_F(PartsAssetTest, AnAreaDrawingFilledEvenOddIsRefused) {
	const std::string body = "<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") + "</placements>";
	const std::string ring = "d=\"M0 0 H100 V100 H0 Z M25 25 H75 V75 H25 Z\"";
	const std::string open = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\">";
	// On the shape, on a group round it, and in an inline style.
	const std::vector<std::pair<std::string, std::string>> drawings = {
		{"OnPath", open + "<path fill=\"#000\" fill-rule=\"evenodd\" " + ring + "/></svg>"},
		{"OnGroup", open + "<g fill-rule=\"evenodd\"><path fill=\"#000\" " + ring + "/></g></svg>"},
		{"InStyle", open + "<path style=\"fill: #000; fill-rule: evenodd\" " + ring + "/></svg>"},
	};
	for (const auto& [name, text] : drawings) {
		folder.write(name + "/ring.svg", text);
		writeDef(name, body + "<useAreas><drawing file=\"ring.svg\" minX=\"-1\" minY=\"0.5\" maxX=\"1\" maxY=\"2.5\"/></useAreas>");
	}
	load("OnPath");
	for (const auto& [name, text] : drawings) {
		EXPECT_TRUE(hasIssue(name, "fill-rule evenodd")) << name;
	}
}

// ─── Drawings mapped into metres ────────────────────────────────────────────────────────────────────────

TEST_F(PartsAssetTest, StrokesGradientsAndDetailLevelsCarryIntoMetresOnASide) {
	folder.write(
		"Crate/front.svg",
		"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 200 100\"><defs><linearGradient id=\"shade\" gradientUnits=\"userSpaceOnUse\" "
		"x1=\"0\" y1=\"0\" x2=\"200\" y2=\"0\"><stop offset=\"0\" stop-color=\"#000000\"/><stop offset=\"1\" stop-color=\"#ffffff\"/></linearGradient></defs>"
		"<rect x=\"0\" y=\"0\" width=\"200\" height=\"100\" fill=\"url(#shade)\"/>"
		"<g data-lod=\"40\"><rect x=\"20\" y=\"20\" width=\"60\" height=\"60\" fill=\"none\" stroke=\"#000\" stroke-width=\"10\"/></g></svg>"
	);
	writeDef(
		"Crate",
		"<parts><part name=\"box\"><footprint>" + rect(-1, -0.25F, 1, 0.25F) + "</footprint><height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/>"
		"<sides color=\"#000000\"><face side=\"front\" drawing=\"front.svg\"/></sides></part></parts><placements>" + place("box") + "</placements>"
	);
	const AssetDefinition* def = load("Crate");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Crate").empty()) << ::testing::PrintToString(issues("Crate"));
	const PartFace& front = def->parts->parts[0].faces[2];
	ASSERT_TRUE(front.drawing.has_value());
	const ItemDrawing& drawing = def->parts->drawings[*front.drawing];
	ASSERT_EQ(drawing.shapes.size(), 2U);
	EXPECT_FLOAT_EQ(drawing.shapes[0].minPixelsPerMeter, 0.0F);
	EXPECT_FLOAT_EQ(drawing.shapes[1].minPixelsPerMeter, 40.0F) << "the detail-level pass on a side drawing";
	EXPECT_NEAR(drawing.shapes[1].shape.strokeWidth, 0.1F, 1e-5F) << "10 units at 100 units a metre";
	// The gradient runs across the 2 m face: a quarter of the way along, a quarter grey.
	const cedar::GradientFill& gradient = drawing.shapes[0].shape.gradient;
	ASSERT_NE(gradient.type, cedar::GradientFill::Type::None);
	EXPECT_NEAR(gradient.colorAt({0.5F, 0.5F}).r, 0.25F, 0.02F);
	EXPECT_NEAR(gradient.colorAt({1.5F, 0.2F}).r, 0.75F, 0.02F);
}

TEST_F(PartsAssetTest, AViewBoxAwayFromTheOriginMapsItsCornerOntoTheFacesCorner) {
	folder.write(
		"Shifted/front.svg",
		"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"50 20 200 100\"><rect x=\"50\" y=\"20\" width=\"200\" height=\"100\" fill=\"#808080\"/></svg>"
	);
	writeDef(
		"Shifted",
		"<parts><part name=\"box\"><footprint>" + rect(-1, -0.25F, 1, 0.25F) + "</footprint><height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/>"
		"<sides color=\"#000000\"><face side=\"front\" drawing=\"front.svg\"/></sides></part></parts><placements>" + place("box") + "</placements>"
	);
	const AssetDefinition* def = load("Shifted");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Shifted").empty()) << ::testing::PrintToString(issues("Shifted"));
	EXPECT_TRUE(issues("Shifted", Severity::Warning).empty()) << ::testing::PrintToString(issues("Shifted", Severity::Warning));
	const PartFace& front = def->parts->parts[0].faces[2];
	ASSERT_TRUE(front.drawing.has_value());
	glm::vec2 low{std::numeric_limits<float>::max()};
	glm::vec2 high{std::numeric_limits<float>::lowest()};
	for (const cedar::Vec2& vertex : def->parts->drawings[*front.drawing].shapes[0].shape.paths[0].vertices) {
		low = glm::min(low, glm::vec2{vertex.x, vertex.y});
		high = glm::max(high, glm::vec2{vertex.x, vertex.y});
	}
	EXPECT_NEAR(low.x, 0.0F, 1e-5F);
	EXPECT_NEAR(low.y, 0.0F, 1e-5F);
	EXPECT_NEAR(high.x, 2.0F, 1e-5F);
	EXPECT_NEAR(high.y, 1.0F, 1e-5F);
}

TEST_F(PartsAssetTest, Rule7APairJustInsideTheToleranceLoads) {
	folder.write("Close/front.svg", svg(1.005F, 1.0F));
	writeDef(
		"Close",
		"<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/>"
		"<sides color=\"#000000\"><face side=\"front\" drawing=\"front.svg\"/></sides></part></parts><placements>" + place("a") + "</placements>"
	);
	load("Close");
	EXPECT_TRUE(issues("Close").empty()) << ::testing::PrintToString(issues("Close"));
}

// ─── The parser's and the script's checks ──────────────────────────────────────────────────────────────

TEST_F(PartsAssetTest, AClearanceMarginOfZeroIsNoClearance) {
	writeDef("Zero", "<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") + "</placements><clearance marginMeters=\"0\"/>");
	const AssetDefinition* def = load("Zero");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(def->parts->clearance.polygons.empty());
}

// The reserved region (section 4.2) is the collider unioned with the clearance: a 1 m box with a 0.5 m clearance strip
// that overlaps its front by 0.1 m is one outline of 1 + 0.4 square metres, and a box with no clearance is its collider.
TEST_F(PartsAssetTest, TheReservedRegionIsTheColliderUnionedWithTheClearance) {
	const std::string box = "<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") + "</placements>";
	writeDef("Kept", box + "<clearance>" + rect(-0.5F, 0.4F, 0.5F, 0.9F) + "</clearance>");
	writeDef("Bare", box);
	const AssetDefinition* kept = load("Kept");
	ASSERT_NE(kept, nullptr);
	const std::vector<AreaPolygon> region = reservedRegion(*kept);
	ASSERT_EQ(region.size(), 1U);
	EXPECT_NEAR(area(ItemArea{.polygons = region}), 1.4, 1e-4);

	const AssetDefinition* bare = AssetRegistry::Get().getDefinition("Bare");
	ASSERT_NE(bare, nullptr);
	const std::vector<AreaPolygon> colliderOnly = reservedRegion(*bare);
	ASSERT_EQ(colliderOnly.size(), 1U);
	EXPECT_NEAR(area(ItemArea{.polygons = colliderOnly}), 1.0, 1e-4);
}

TEST_F(PartsAssetTest, AreasAndFacesNeedWhatTheSchemaRequires) {
	const std::string body = "<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") + "</placements>";
	writeDef("NoAreas", body + "<useAreas/>");
	writeDef("Nameless", body + "<useAreas><area>" + rect(-1, 0.5F, 1, 1.5F) + "</area></useAreas>");
	writeDef(
		"Twins",
		body + "<useAreas><area name=\"front\">" + rect(-1, 0.5F, 1, 1.5F) + "</area><area name=\"front\">" + rect(-1, -1.5F, 1, -0.5F) + "</area></useAreas>"
	);
	writeDef(
		"BareFace",
		"<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top color=\"#000000\"/>"
		"<sides color=\"#000000\"><face drawing=\"x.svg\"/><face side=\"front\"/></sides></part></parts><placements>" + place("a") + "</placements>"
	);
	folder.write("Mixed/parts.lua", "asset:addUseArea{ shapes = { { circle = { x = 0, y = -1.5, radius = 0.6 } } } }\n");
	writeDef("Mixed", body + "<partsScript>parts.lua</partsScript><useAreas><area name=\"front\">" + rect(-1, 0.5F, 1, 1.5F) + "</area></useAreas>");
	load("NoAreas");
	EXPECT_TRUE(hasIssue("NoAreas", "holds no area"));
	EXPECT_TRUE(hasIssue("Nameless", "an <area> needs a name"));
	EXPECT_TRUE(hasIssue("Twins", "two use areas are named 'front'"));
	EXPECT_TRUE(hasIssue("BareFace", "names no side"));
	EXPECT_TRUE(hasIssue("BareFace", "a <face> with no drawing"));
	EXPECT_TRUE(hasIssue("Mixed", "not both")) << "a script's areas pass the XML's checks";
}

TEST_F(PartsAssetTest, APartsScriptAddsAreasAndClearanceAndReshapesAPart) {
	folder.write(
		"Bench/parts.lua",
		"asset:setFootprint('top', { rect = { minX = -1, minY = -0.4, maxX = 1, maxY = 0.4 } })\n"
		"asset:addUseArea{ name = 'front', shapes = { { rect = { minX = -1, minY = 0.4, maxX = 1, maxY = 1.2 } } } }\n"
		"asset:addUseArea{ name = 'back', shapes = { { circle = { x = 0, y = -1.2, radius = 0.6 } } } }\n"
		"asset:addClearance{ marginMeters = 0.1 }\n"
	);
	writeDef("Bench", "<partsScript>parts.lua</partsScript><parts>" + block("top", -0.5F, -0.5F, 0.5F, 0.5F, 0, 0.8F) + "</parts><placements>" + place("top") + "</placements>");
	const AssetDefinition* def = load("Bench");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Bench").empty()) << ::testing::PrintToString(issues("Bench"));
	EXPECT_NEAR(area(def->partsColliders[0].pointsMeters), 1.6, 1e-4) << "reshaped to 2 m x 0.8 m";
	ASSERT_EQ(def->parts->useAreas.size(), 2U);
	EXPECT_EQ(def->parts->useAreas[1].name, "back");
	EXPECT_GT(area(def->parts->clearance), 1.6);
	ASSERT_EQ(def->parts->clearance.shapes.size(), 1U);
	EXPECT_EQ(def->parts->clearance.shapes[0].kind, AuthoredAreaShape::Kind::Margin) << "a script's margin reads as the XML's";
}

TEST_F(PartsAssetTest, APartsScriptsErrorsAreReported) {
	const std::string body = "<parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("box") + "</placements>";
	folder.write("Broken/parts.lua", "asset:place{ part = 'box' \n");
	writeDef("Broken", "<partsScript>parts.lua</partsScript>" + body);
	folder.write("Typo/parts.lua", "asset:place{ prat = 'box' }\n");
	writeDef("Typo", "<partsScript>parts.lua</partsScript>" + body);
	load("Broken");
	EXPECT_FALSE(issues("Broken").empty()) << "a syntax error is an error";
	EXPECT_TRUE(hasIssue("Typo", "unknown key 'prat' in place"));
}

TEST_F(PartsAssetTest, APartsScriptsRandomNumbersAreTheSameEveryLoad) {
	folder.write(
		"Random/parts.lua",
		"for i = 1, 3 do\n"
		"  asset:place{ part = 'box', x = i * 2 + math.random(), y = math.random() }\n"
		"end\n"
	);
	writeDef("Random", "<partsScript>parts.lua</partsScript><parts>" + block("box", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts>");
	const AssetDefinition* first = load("Random");
	ASSERT_NE(first, nullptr);
	const std::vector<PartPlacement> firstPlacements = first->parts->placements;
	const AssetDefinition*			 second = load("Random");
	ASSERT_NE(second, nullptr);
	ASSERT_EQ(second->parts->placements.size(), firstPlacements.size());
	for (size_t i = 0; i < firstPlacements.size(); ++i) {
		EXPECT_EQ(second->parts->placements[i].offsetMeters, firstPlacements[i].offsetMeters) << "placement " << i;
	}
}

// Rule 12 over every shipped parts def, as the asset tools run it: every definition file under assets/ that holds a
// parts def, wherever it is, loaded alone with the shipped view config and the authoring checks, so a new folder is
// never missed. The ui-sandbox's demo items (assets/sandbox/items) load with no issue at all.
TEST_F(PartsAssetTest, EveryShippedPartsDefPassesRule12) {
	ASSERT_TRUE(loadShippedViewConfig());
	const std::filesystem::path assetsRoot = shippedConfigFolder().parent_path();
	AssetRegistry&				registry = AssetRegistry::Get();
	registry.setSharedScriptsPath(assetsRoot / "shared" / "scripts");
	size_t partsDefs = 0;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(assetsRoot)) {
		if (!entry.is_regular_file() || entry.path().extension() != ".xml") {
			continue;
		}
		pugi::xml_document			 document;
		const pugi::xml_parse_result parsed = document.load_file(entry.path().c_str());
		ASSERT_TRUE(parsed) << entry.path() << ": " << parsed.description();
		const pugi::xml_object_range defs = document.child("AssetDefinitions").children("AssetDef");
		if (std::none_of(defs.begin(), defs.end(), [](const pugi::xml_node& def) {
				std::string type = def.child_value("assetType");
				std::erase_if(type, [](char character) { return std::isspace(static_cast<unsigned char>(character)) != 0; });
				return type == "parts";
			})) {
			continue;
		}
		registry.clear();
		ASSERT_TRUE(registry.loadDefinitions(entry.path().string(), AssetChecks::Authoring)) << entry.path();
		EXPECT_TRUE(loadedClean(registry)) << entry.path();
		for (const std::string& name : registry.getDefinitionNames()) {
			const AssetDefinition* def = registry.getDefinition(name);
			if (def != nullptr && def->assetType == AssetType::Parts) {
				++partsDefs;
			}
		}
	}
	EXPECT_GT(partsDefs, 3U) << "the demo workbench and the library's parts items, at least";

	registry.clearDefinitions();
	EXPECT_GT(registry.loadDefinitionsFromFolder((assetsRoot / "sandbox" / "items").string(), AssetChecks::Authoring), 0U);
	const ValidationReport& report = registry.getValidationReport();
	EXPECT_TRUE(loadedClean(registry));
	EXPECT_EQ(report.warningCount(), 0) << ::testing::PrintToString(issues("Workbench", Severity::Warning));
	EXPECT_NE(registry.getDefinition("Workbench"), nullptr);
}

// A crafter stands where he walked to in the use area, so the shipped Workbench's holds him at the middle of its front:
// the ground one colonist's centre may stand on is within a hand of that point, wherever he comes from.
TEST_F(PartsAssetTest, TheShippedWorkbenchsUseAreaHoldsACrafterAtTheMiddleOfItsFront) {
	ASSERT_TRUE(loadShippedViewConfig());
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	const std::filesystem::path bench = shippedConfigFolder().parent_path() / "world" / "stations" / "Workbench";
	ASSERT_GT(registry.loadDefinitionsFromFolder(bench.string(), AssetChecks::Authoring), 0U);
	ASSERT_TRUE(loadedClean(registry));
	const AssetDefinition* def = registry.getDefinition("Workbench");
	ASSERT_TRUE(def != nullptr && def->parts != nullptr);
	ASSERT_EQ(def->parts->useAreas.size(), 1U);
	const StandingRegion standing = erodedArea(def->parts->useAreas[0].polygons, kLargestColonistRadiusMeters);
	ASSERT_FALSE(standing.empty());
	constexpr double kMicrometresPerMeter = 1e6;
	for (const geometry::RegionPolygon& piece : standing.pieces) {
		for (const geometry::Vec2i64& point : piece.outer) {
			EXPECT_LE(std::abs(static_cast<double>(point.x) / kMicrometresPerMeter), 0.1);
			EXPECT_NEAR(static_cast<double>(point.y) / kMicrometresPerMeter, 0.72, 0.1) << "his radius clear of the worktop's edge at 0.35";
		}
	}
}

// ─── Malformed numbers (rule 13) ────────────────────────────────────────────────────────────────────────

// Each row a def with a malformed number, in the XML, a script, or a drawing: it loads, fails by its message (and not
// by `absent`, a follow-on error what fails would cause if it stayed in), and every view rule 12 builds of what is left
// is finite.
TEST_F(PartsAssetTest, Rule13MalformedNumbersFailValidationAndNeverCrashTheLoader) {
	struct Row {
		std::string name;
		std::string inner;	 ///< the def after <parts>, or the whole def when it starts with <parts>
		std::string drawing; ///< front.svg, the box's front face's drawing; a plain square when empty
		std::string script;	 ///< parts.lua, run when not empty
		std::string message;
		std::string absent = {};
	};
	const auto box = [](const std::string& footprint, const std::string& height = "<height bottom=\"0\" top=\"1\"/>") {
		return "<parts><part name=\"a\"><footprint>" + footprint + "</footprint>" + height +
			   "<top color=\"#000000\"/><sides color=\"#000000\"><face side=\"front\" drawing=\"front.svg\"/></sides></part></parts>";
	};
	const std::string unit = rect(0, 0, 1, 1);
	const std::string placed = "<placements>" + place("a") + "</placements>";
	const std::string scripted = box(unit) + placed + "<partsScript>parts.lua</partsScript>";
	const auto drawing = [](const std::string& viewBox, const std::string& inner) {
		return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"" + viewBox + "\">" + inner + "</svg>";
	};
	const std::string square = "<rect width=\"100\" height=\"100\" fill=\"#000\"/>";
	const auto filled = [](const std::string& path) { return "<path fill=\"#000\" d=\"" + path + "\"/>"; };
	const auto utf16 = [](const std::string& ascii) {
		std::string wide = "\xFF\xFE";
		for (const char character : ascii) {
			wide += {character, '\0'};
		}
		return wide;
	};
	using svg_paths::repeated;
	const auto gradient = [&](const std::string& end) {
		return drawing(
			"0 0 1000000 1000000",
			"<defs><linearGradient id=\"g\" gradientUnits=\"userSpaceOnUse\" x1=\"0\" y1=\"0\" x2=\"" + end +
				"\" y2=\"0\"><stop offset=\"0\" stop-color=\"#000\"/><stop offset=\"1\" stop-color=\"#fff\"/></linearGradient></defs>"
				"<rect width=\"1000000\" height=\"1000000\" fill=\"url(#g)\"/>"
		);
	};
	const std::string pastLimit = "a parts length is finite and at most 100 m from zero";
	const std::vector<Row> rows = {
		// A drawing's scale: a viewBox unit maps to a micrometre to 100 m.
		{"TinyViewBox", "", drawing("0 0 1e-37 1e-37", "<rect width=\"1e10\" height=\"1e10\" fill=\"#000\"/>"), "", "a viewBox unit maps to 1e+37 m by 1e+37 m; it must map to 1e-06 m to 100 m"},
		{"HugeViewBox", "", drawing("0 0 1e7 1e7", "<rect width=\"1e7\" height=\"1e7\" fill=\"#000\"/>"), "", "has a viewBox of 1e+07 x 1e+07 units on face front of part 'a', 1 x 1 m"},
		{"AreaDrawingScale",
		 placed + "<useAreas><drawing file=\"area.svg\" minX=\"-1\" minY=\"2\" maxX=\"1\" maxY=\"4\"/></useAreas>",
		 "",
		 "",
		 "drawing 'area.svg' has a viewBox of 1e-37 x 1e-37 units on the drawing rectangle of the use area, 2 x 2 m"},
		// What NanoSVG reads, before anything is flattened: points and strokes no further than 100 m past what it covers.
		{"InfiniteSegments", "", drawing("0 0 100 100", "<path fill=\"#000\" d=\"M0 0" + repeated(" L1e39 0 L0 0", 5000) + "\"/>"), "", "has a point at (inf, "},
		{"HugeCoordinates", "", drawing("0 0 100 100", "<path d=\"M0 0 L3e38 0 L3e38 3e38 Z\" fill=\"#000\"/>"), "", "units from its corner, outside (-10000, -10000) to (10100, 10100)"},
		{"FarViewBoxOrigin", "", drawing("1e9 0 100 100", square), "", "has a point at (-1e+09, 0) units"},
		{"ScaledUpByATransform", "", drawing("0 0 100 100", "<g transform=\"scale(1000)\"><g transform=\"scale(1000)\">" + square + "</g></g>"), "", "has a point at (3.33333e+07, 0) units"},
		{"HugeStroke", "", drawing("0 0 100 100", "<rect width=\"100\" height=\"100\" fill=\"#000\" stroke=\"#fff\" stroke-width=\"1e38\"/>"), "", "has a stroke 1e+38 units wide"},
		{"TooManyPoints", "", drawing("0 0 100 100", "<path fill=\"#000\" d=\"M0 0" + repeated(" C9000 9000 -9000 9000 0 0", 400) + "\"/>"), "", "has a shape that flattens into more than 8192 points"},
		{"Tangle", "", drawing("0 0 100 100", filled(svg_paths::star(1001, 100.0))), "", "has an outline of 1001 points that crosses or touches itself more than 43693 times"},
		{"CombOnManyFaces", box(unit) + "<placements>" + repeated(place("a"), 20) + "</placements>", drawing("0 0 100 100", filled(svg_paths::comb(3000, 100.0))), "", "pass 2429280, which take too long to fill"},
		{"LongComb", "", drawing("0 0 100 100", filled(svg_paths::comb(8194, 100.0))), "", "has a shape that flattens into more than 8192 points"},
		{"ManyStops", "", drawing("0 0 100 100", "<linearGradient id=\"g\">" + repeated("<stop/>", 1024) + "</linearGradient>" + square), "", "has 1025 gradients and stops"},
		{"ManyStopsInUtf16", "", utf16(drawing("0 0 100 100", "<linearGradient id=\"g\">" + repeated("<stop/>", 1024) + "</linearGradient>" + square)), "", "has 1025 gradients and stops"},
		{"HugeFile", "", drawing("0 0 100 100", square + std::string(1'000'000, ' ')), "", "is over 1000000 bytes"},
		{"NestedViewport", "", drawing("0 0 100 100", "<svg viewBox=\"0 0 100 100\" width=\"1e-20\" height=\"1e-20\">" + square + "</svg>"), "", "has an <svg> inside its root"},
		{"DeepNesting", "", drawing("0 0 100 100", repeated("<g>", 20000) + square + repeated("</g>", 20000)), "", "nests elements more than 128 deep"},
		// A gradient's mapped transform: finite (an end NanoSVG reads as infinite makes it NaN) and no coordinate past a
		// million within the drawing's reach (the shortest gradient NanoSVG keeps, on the smallest scale).
		{"ShortGradient", "", gradient("0.001"), "", "has a gradient on <rect> on line 1 whose coordinate (0 at its start, 1 at its end) reaches"},
		{"InfiniteGradientEnd", "", gradient("1e39"), "", "has a gradient on <rect> on line 1 whose transform isn't finite: its start and end coincide, or one is past a float's range"},
		// Lengths the XML writes past the limit.
		{"FootprintRect", box(rect(-3e38F, 0, 3e38F, 1)) + placed, "", "", "part 'a''s footprint has minX -3e+38 m; " + pastLimit},
		{"FootprintRound", box("<round radius=\"1e20\" sides=\"8\"/>") + placed, "", "", "part 'a''s footprint has radius 1e+20 m"},
		{"FootprintCentre", box("<round x=\"200\" radius=\"1\" sides=\"8\"/>") + placed, "", "", "part 'a''s footprint has x 200 m"},
		{"Top", box(unit, "<height bottom=\"0\" top=\"3e38\"/>") + placed, "", "", "part 'a''s height has top 3e+38 m", "is flat"},
		{"Bottom", box(unit, "<height bottom=\"500\" top=\"501\"/>") + placed, "", "", "part 'a''s height has bottom 500 m", "is flat"},
		{"Sliver", box(unit, "<height bottom=\"0\" top=\"1e-30\"/>") + placed, "", "", "part 'a' is 1e-30 m tall; a part with height is at least 0.001 m tall"},
		{"OffsetX", box(unit) + "<placements><place part=\"a\" x=\"200\"/></placements>", "", "", "a <place> of part 'a' has x 200 m"},
		{"OffsetY", box(unit) + "<placements><place part=\"a\" y=\"-1e30\"/></placements>", "", "", "a <place> of part 'a' has y -1e+30 m"},
		{"Around", box(unit) + placed + "<useAreas><around distanceMeters=\"3e38\"/></useAreas>", "", "", "the use area has distanceMeters 3e+38 m"},
		{"Circle", box(unit) + placed + "<useAreas><circle x=\"0\" y=\"3\" radius=\"3e38\"/></useAreas>", "", "", "the use area has radius 3e+38 m"},
		{"AreaRect", box(unit) + placed + "<useAreas><area name=\"front\">" + rect(-3e38F, 2, 3e38F, 3) + "</area></useAreas>", "", "", "use area 'front' has minX -3e+38 m"},
		{"AreaDrawingRect",
		 box(unit) + placed + "<useAreas><drawing file=\"front.svg\" minX=\"-1\" minY=\"2\" maxX=\"1\" maxY=\"300\"/></useAreas>",
		 "",
		 "",
		 "the use area has maxY 300 m"},
		{"Margin", box(unit) + placed + "<clearance marginMeters=\"3e38\"/>", "", "", "the clearance has marginMeters 3e+38 m"},
		// A script's numbers pass no XML reader: infinity and NaN reach the loader as they are, and other types are refused.
		{"ScriptOffset", box(unit) + "<partsScript>parts.lua</partsScript>", "", "asset:place{ part = 'a', x = 1 / 0 }\n", "a <place> of part 'a' has x inf m"},
		{"ScriptTurn", box(unit) + "<partsScript>parts.lua</partsScript>", "", "asset:place{ part = 'a', turnDegrees = 0 / 0 }\n", "a turn is a finite number"},
		{"ScriptPastAFloat", box(unit) + "<partsScript>parts.lua</partsScript>", "", "asset:place{ part = 'a', turnDegrees = 1e300 }\n", "'turnDegrees' is past the largest number a float holds"},
		{"ScriptText", box(unit) + "<partsScript>parts.lua</partsScript>", "", "asset:place{ part = 'a', x = '1.5' }\n", "'x' is a string, not a number"},
		{"ScriptFootprint", scripted, "", "asset:setFootprint('a', { rect = { minX = 0, minY = 0, maxX = 0 / 0, maxY = 1 } })\n", "part 'a''s footprint has maxX"},
		{"ScriptHeight", scripted, "", "asset:setHeight('a', { bottom = 0, top = 0 / 0 })\n", "part 'a''s height has top", "is flat"},
		{"ScriptCircle", scripted, "", "asset:addUseArea{ name = 'back', shapes = { { circle = { x = 0, y = -2, radius = 1 / 0 } } } }\n", "use area 'back' has radius inf m"},
		{"ScriptMargin", scripted, "", "asset:addClearance{ marginMeters = 1 / 0 }\n", "the clearance has marginMeters inf m"},
	};
	const ViewConfig& config = GameViewConfig::Get().config();
	for (const Row& row : rows) {
		SCOPED_TRACE(row.name);
		folder.write(row.name + "/front.svg", row.drawing.empty() ? drawing("0 0 100 100", square) : row.drawing);
		folder.write(row.name + "/area.svg", drawing("0 0 1e-37 1e-37", "<rect width=\"1e10\" height=\"1e10\" fill=\"#000\"/>"));
		if (!row.script.empty()) {
			folder.write(row.name + "/parts.lua", row.script);
		}
		writeDef(row.name, row.inner.empty() ? box(unit) + placed : row.inner.starts_with("<parts>") ? row.inner : box(unit) + row.inner);
	}
	const AssetDefinition* first = load(rows.front().name);
	ASSERT_NE(first, nullptr);
	for (const Row& row : rows) {
		SCOPED_TRACE(row.name);
		const AssetDefinition* def = AssetRegistry::Get().getDefinition(row.name);
		ASSERT_NE(def, nullptr);
		EXPECT_TRUE(hasIssue(row.name, row.message));
		if (!row.absent.empty()) {
			EXPECT_FALSE(hasIssue(row.name, row.absent));
		}
		for (uint32_t turn = 0; turn < kTurnQuantaPerTurn; turn += 1500) {
			const ItemView view = buildItemMesh(*def, turn, 0, config);
			EXPECT_TRUE(std::all_of(view.mesh.vertices.begin(), view.mesh.vertices.end(), [](const cedar::Vec2& vertex) {
				return std::isfinite(vertex.x) && std::isfinite(vertex.y);
			})) << "at " << turn;
		}
	}
}

TEST_F(PartsAssetTest, Rule13AnyFiniteTurnIsATurn) {
	writeDef("Spun", "<parts>" + block("a", 0, 0, 1, 0.5F, 0, 1) + "</parts><placements>" + place("a", 0, 0, 3e38F) + place("a", 2, 0, -450) + "</placements>");
	const AssetDefinition* def = load("Spun");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Spun").empty()) << ::testing::PrintToString(issues("Spun"));
	ASSERT_EQ(def->parts->placements.size(), 2U);
	EXPECT_NEAR(def->parts->placements[0].turnRadians, std::fmod(3e38F, 360.0F) * std::numbers::pi_v<float> / 180.0F, 1e-6F);
	EXPECT_NEAR(def->parts->placements[1].turnRadians, -0.5F * std::numbers::pi_v<float>, 1e-6F) << "-450 degrees is -90";
}

// The time an item's drawings take to fill is one total, each drawing counted every time it is filled: an ordinary smooth
// outline on a part placed many times fits in it, and drawings that each fit alone are refused once they pass it together.
TEST_F(PartsAssetTest, Rule13AnItemsDrawingsShareOneTimeToFill) {
	std::string outline;
	for (int i = 0; i < 290; ++i) {
		const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(i) / 290.0F;
		outline += (i == 0 ? "M" : " L") + number(50.0F * (1.0F + std::cos(angle))) + " " + number(5.0F * (1.0F + std::sin(angle)));
	}
	folder.write("Planks/plank.svg", bareSvg(1.0F, 0.1F, "<path fill=\"#808080\" d=\"" + outline + " Z\"/>"));
	std::string planks;
	for (int i = 0; i < 12; ++i) {
		planks += place("plank", 0.0F, static_cast<float>(i) * 1.5F, static_cast<float>(i) * 3.7F);
	}
	writeDef(
		"Planks",
		"<parts><part name=\"plank\"><footprint>" + rect(-0.5F, -0.05F, 0.5F, 0.05F) + "</footprint><height bottom=\"0\" top=\"0.1\"/><top drawing=\"plank.svg\"/>"
		"<sides color=\"#808080\"><face side=\"front back\" drawing=\"plank.svg\"/></sides></part></parts><placements>" + planks + "</placements>"
	);
	std::string parts;
	std::string places;
	for (const std::string name : {"a", "b"}) {
		folder.write("Heavy/" + name + ".svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\"><path fill=\"#000\" d=\"" + svg_paths::comb(4000, 100.0) + "\"/></svg>");
		parts += "<part name=\"" + name + "\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top drawing=\"" + name +
				 ".svg\"/><sides color=\"#000000\"/></part>";
		places += place(name, static_cast<float>(name[0] - 'a') * 2.0F, 0);
	}
	writeDef("Heavy", "<parts>" + parts + "</parts><placements>" + places + "</placements>");
	load("Planks", AssetChecks::Game);
	EXPECT_TRUE(issues("Planks").empty()) << ::testing::PrintToString(issues("Planks"));
	EXPECT_EQ(issues("Heavy").size(), 1U) << ::testing::PrintToString(issues("Heavy"));
	EXPECT_TRUE(hasIssue("Heavy", "drawing 'b.svg' has filled shapes whose points, squared and added up, pass 5474836, which take too long to fill"));
	EXPECT_TRUE(hasIssue("Heavy", "take at most 536870912 steps to fill together: this one, filled 25 times, may take what the ones before it left, 136870912"));
}

// Each row an item past one of rule 16's caps: refused by its message, naming the cap and the count, before the work it bounds.
TEST_F(PartsAssetTest, Rule16RefusesAnItemPastItsCaps) {
	struct Row {
		std::string name;
		std::string inner;
		std::string message;
	};
	const std::string box = "<parts>" + block("a", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("a") + "</placements>";
	const std::string front = "<useAreas>" + rect(-1, 2, 1, 4) + "</useAreas>";
	std::string		  manyParts;
	std::string		  scattered;
	std::string		  stacked;
	std::string		  stackedPlaces;
	for (int i = 0; i < 129; ++i) {
		manyParts += block("a" + std::to_string(i), 0, 0, 1, 1, 0, 1);
	}
	for (int i = 0; i < 70; ++i) {
		const auto step = static_cast<float>(i);
		const std::string name = "a" + std::to_string(i);
		scattered += place("a", 1.4F * step, static_cast<float>(i * i % 7), 7.3F * step);
		stacked += "<part name=\"" + name + "\"><footprint>" + rect(-0.4F, -0.4F, 0.4F, 0.4F) + "</footprint><height bottom=\"" + number(step * 0.01F) + "\" top=\"" +
				   number((step + 1.0F) * 0.01F) + "\"/><top color=\"#000000\"/><sides drawing=\"edge.svg\"/></part>";
		stackedPlaces += place(name, 0, 0, 1.37F * step);
	}
	// 32-sided rounds one on another, each turned a hair from the last: every outline crosses nearly every other. Then one
	// round, and a flat part on it placed 100 times: few outlines, gone over 100 times.
	const auto rounds = [](int count) {
		std::string parts;
		std::string places;
		for (int i = 0; i < count; ++i) {
			const std::string name = "round" + std::to_string(i);
			parts += "<part name=\"" + name + "\"><footprint><round radius=\"2\" sides=\"32\"/></footprint><height bottom=\"" + number(static_cast<float>(i) * 0.01F) +
					 "\" top=\"" + number(static_cast<float>(i + 1) * 0.01F) + "\"/><top color=\"#000000\"/><sides color=\"#000000\"/></part>";
			places += place(name, 0, 0, static_cast<float>(i) * 0.086F);
		}
		return std::pair{parts, places};
	};
	const auto [turnedRounds, turnedPlaces] = rounds(40);
	const auto [fewRounds, fewPlaces] = rounds(6);
	// The same rounds, flat on the ground round a body so thin that its union comes to nothing: the default use area then
	// grows from the union of them all.
	std::string flatRounds = block("pin", -0.0005F, -0.0005F, 0.0005F, 0.0005F, 0, 1);
	std::string flatPlaces = place("pin", 0.0009F, 0.0006F, 12);
	for (int i = 0; i < 30; ++i) {
		const std::string name = "flat" + std::to_string(i);
		flatRounds += "<part name=\"" + name + "\"><footprint><round radius=\"2\" sides=\"32\"/></footprint><height bottom=\"0\" top=\"0\"/><top color=\"#000000\"/></part>";
		flatPlaces += place(name, 0, 0, static_cast<float>(i) * 0.086F);
	}
	// A body of 50 bars and a clearance of 200 slats across them: neither crosses itself, and together they cross 40,000 times.
	std::string barPlaces;
	std::string slats;
	for (int i = 0; i < 50; ++i) {
		barPlaces += place("bar", 0, static_cast<float>(i) * 0.05F);
	}
	for (int i = 0; i < 200; ++i) {
		const float at = -4.0F + 0.04F * static_cast<float>(i);
		slats += rect(at, -1, at + 0.02F, 4);
	}
	std::string bars;
	for (int i = 0; i < 80; ++i) {
		const float at = 2.0F + 0.05F * static_cast<float>(i);
		bars += rect(at, 1, at + 0.02F, 8) + rect(1, at, 8, at + 0.02F);
	}
	std::string sizes;
	std::string sizesPlaced;
	for (int i = 0; i < 5; ++i) {
		const std::string name = "a" + std::to_string(i);
		const float		  side = 1.0F + 0.1F * static_cast<float>(i);
		sizes += "<part name=\"" + name + "\"><footprint>" + rect(0, 0, side, side) + "</footprint><height bottom=\"0\" top=\"1\"/><top drawing=\"squares.svg\"/><sides color=\"#000000\"/></part>";
		sizesPlaced += place(name, 2.0F * static_cast<float>(i), 0);
	}
	// A strip of slivers 20 m long, each edge passing within a millimetre of half the corners: nothing crosses, and snap
	// rounding makes half a million corners of a thousand. Then one line 127 m long drawn there and back 1,500 times.
	std::string zigzag;
	for (int i = 0; i < 500; ++i) {
		zigzag += (i == 0 ? "M" : "L") + std::to_string(i) + " 0L" + std::to_string(20'000 + i) + " 1";
	}
	const std::string backAndForth = "M0 0" + svg_paths::repeated("L90000 90000L0 0", 1'500) + "L90000 0z";
	// 13,000 squares, a path every 5: many points, cheap to fill.
	std::string squares;
	for (int i = 0; i < 13'000; ++i) {
		squares += std::string(i == 0 ? "" : i % 5 == 0 ? "\"/>" : "") + (i % 5 == 0 ? "<path fill=\"#000\" d=\"" : "") + "M" + std::to_string(i % 100 * 10) + " " + std::to_string(i / 100 * 7) + "h2v2h-2z";
	}
	squares = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 1000 1000\">" + squares + "\"/></svg>";
	const std::vector<Row> rows = {
		{"ManyParts", "<parts>" + manyParts + "</parts><placements>" + place("a0") + "</placements>", "the item has 129 parts, past the 128 an item may have"},
		{"ManyPlaces", "<parts>" + block("a", 0, 0, 1, 1, 0, 1) + "</parts><placements>" + svg_paths::repeated(place("a"), 100'000) + "</placements>", "the item has 100000 placements, past the 128 an item may have"},
		{"ManyAreaShapes", box + "<useAreas>" + svg_paths::repeated(rect(-1, 2, 1, 4), 200) + "</useAreas><clearance>" + svg_paths::repeated(rect(-1, 2, 1, 4), 57) + "</clearance>",
		 "the item has 257 use area and clearance shapes, past the 256 an item may have"},
		{"ManyOrders", "<parts>" + block("a", -0.5F, -0.4F, 0.5F, 0.4F, 0, 1) + "</parts><placements>" + scattered + "</placements>" + front, "steps to check, past the 500000000 an item may take"},
		{"ManyViews", "<parts>" + stacked + "</parts><placements>" + stackedPlaces + "</placements>" + front, "corners, past the 100000 an item may take"},
		{"TurnedRounds", "<parts>" + turnedRounds + "</parts><placements>" + turnedPlaces + "</placements>" + front, "too many corners, or cross too often, to unite for its collider and for each raised flat part with the parts below it: that takes more than 10000000000 steps"},
		{"ManyRests", "<parts>" + fewRounds + block("mat", -0.2F, -0.2F, 0.2F, 0.2F, 1, 1) + "</parts><placements>" + fewPlaces + svg_paths::repeated(place("mat"), 100) + "</placements>" + front,
		 "too many corners, or cross too often, to unite for its collider and for each raised flat part with the parts below it: that takes more than 10000000000 steps"},
		{"FlatRounds", "<parts>" + flatRounds + "</parts><placements>" + flatPlaces + "</placements>", "too many corners, or cross too often, to unite for its collider and for each raised flat part with the parts below it: that takes more than 10000000000 steps"},
		{"BigCircles", box + "<useAreas>" + svg_paths::repeated("<circle radius=\"99\"/>", 30) + "</useAreas>", "area shapes come to more than 8192 points, the most they may, at the use area"},
		{"BigAreaDrawing", box + "<useAreas><drawing file=\"squares.svg\" minX=\"-1\" minY=\"1\" maxX=\"1\" maxY=\"3\"/></useAreas>", "come to more than 8192 points, the most they may, at the drawing rectangle of the use area, drawing 'squares.svg'"},
		{"BarsAcrossBars", box + "<useAreas>" + bars + "</useAreas>", "the use area has too many corners, or crosses itself or the collider too often, to unite"},
		{"SlatsAcrossBars", "<parts>" + block("bar", -5, 0, 5, 0.02F, 0, 1) + "</parts><placements>" + barPlaces + "</placements><useAreas>" + rect(-1, -4, 1, -2) + "</useAreas><clearance>" + slats + "</clearance>",
		 "the clearance has too many corners, or crosses itself or the collider too often, to unite"},
		{"ZigzagArea", box + "<useAreas><drawing file=\"zigzag.svg\" minX=\"1\" minY=\"1\" maxX=\"22\" maxY=\"4\"/></useAreas>", "the use area has too many corners, or crosses itself or the collider too often, to unite"},
		{"BackAndForthArea", box + "<useAreas><drawing file=\"back-and-forth.svg\" minX=\"1\" minY=\"1\" maxX=\"91\" maxY=\"91\"/></useAreas>", "the use area has too many corners, or crosses itself or the collider too often, to unite"},
		{"CombArea", box + "<useAreas><drawing file=\"comb.svg\" minX=\"-1\" minY=\"1\" maxX=\"1\" maxY=\"3\"/></useAreas>", "past the 768 they may have"},
		{"OneDrawingManySizes", "<parts>" + sizes + "</parts><placements>" + sizesPlaced + "</placements>", "adds 52000 points to the 208000 the item's drawings have already; together they may have at most 250000"},
	};
	for (const Row& row : rows) {
		folder.write(row.name + "/edge.svg", svg(0.8F, 0.01F));
		folder.write(row.name + "/squares.svg", squares);
		folder.write(row.name + "/zigzag.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 21000 3000\"><path fill=\"#000\" d=\"" + zigzag + "L20500 3000L0 3000z\"/></svg>");
		folder.write(row.name + "/back-and-forth.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 90000 90000\"><path fill=\"#000\" d=\"" + backAndForth + "\"/></svg>");
		folder.write(row.name + "/comb.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\"><path fill=\"#000\" d=\"" + svg_paths::comb(1000, 100.0) + "\"/></svg>");
		writeDef(row.name, row.inner);
	}
	load(rows.front().name, AssetChecks::Game);
	for (const Row& row : rows) {
		EXPECT_TRUE(hasIssue(row.name, row.message)) << row.name;
		const AssetDefinition* def = AssetRegistry::Get().getDefinition(row.name);
		EXPECT_TRUE(def == nullptr || def->parts == nullptr || def->parts->useAreas.empty() || row.name == "OneDrawingManySizes") << row.name;
		EXPECT_EQ(issues(row.name).size(), 1U) << row.name << ": one cause, one error; " << ::testing::PrintToString(issues(row.name));
	}
}

// Rounds that nearly coincide load: unioned without snap rounding, these 10 take seconds even in an optimized build.
TEST_F(PartsAssetTest, Rule16OutlinesThatNearlyCoincideLoadInTime) {
	std::string parts;
	std::string places;
	for (int i = 0; i < 10; ++i) {
		const std::string name = "round" + std::to_string(i);
		parts += "<part name=\"" + name + "\"><footprint><round radius=\"99\" sides=\"32\"/></footprint><height bottom=\"" + number(static_cast<float>(i) * 0.01F) + "\" top=\"" +
				 number(static_cast<float>(i + 1) * 0.01F) + "\"/><top color=\"#000000\"/><sides color=\"#000000\"/></part>";
		places += place(name, 0, 0, static_cast<float>(i) * 0.02865F);
	}
	writeDef("Tower", "<parts>" + parts + "</parts><placements>" + places + "</placements><useAreas>" + rect(100, 0, 102, 2) + "</useAreas>");
	const auto start = std::chrono::steady_clock::now();
	const AssetDefinition* def = load("Tower", AssetChecks::Game);
	EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(15));
	ASSERT_NE(def, nullptr);
	EXPECT_EQ(def->partsColliders.size(), 1U) << ::testing::PrintToString(issues("Tower"));
}

// An ordinary item with many corners is within the caps: a round table with four round stools half under its edge, whose
// default use area grows from an outline of arcs.
TEST_F(PartsAssetTest, Rule16ARoundTableWithRoundStoolsLoadsWhole) {
	const auto round = [](const std::string& name, const std::string& radius, float bottom, float top) {
		return "<part name=\"" + name + "\"><footprint><round radius=\"" + radius + "\" sides=\"32\"/></footprint><height bottom=\"" + number(bottom) + "\" top=\"" + number(top) +
			   "\"/><top color=\"#000000\"/><sides color=\"#000000\"/></part>";
	};
	writeDef(
		"RoundTable",
		"<parts>" + round("table", "0.6", 0.7F, 0.75F) + round("stool", "0.2", 0, 0.45F) + "</parts><placements>" + place("table") + place("stool", 0.6F, 0) + place("stool", 0, 0.6F) +
			place("stool", -0.6F, 0) + place("stool", 0, -0.6F) + "</placements><clearance>" + rect(-1, -1, 1, 1) + "</clearance>"
	);
	const AssetDefinition* def = load("RoundTable", AssetChecks::Game);
	ASSERT_NE(def, nullptr);
	ASSERT_NE(def->parts, nullptr);
	EXPECT_TRUE(issues("RoundTable").empty()) << ::testing::PrintToString(issues("RoundTable"));
	EXPECT_EQ(def->parts->useAreas.size(), 1U);
	EXPECT_EQ(def->parts->clearance.polygons.size(), 1U);
}

// One file is read once however its name is written, and one refused for its crossings uses up the item's time to fill by
// what it took to count them, so many are not each gone over in full.
TEST_F(PartsAssetTest, Rule13ARefusedDrawingIsReadOnceAndCharged) {
	const std::string star = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\"><path fill=\"#000\" d=\"" + svg_paths::star(8001, 100.0) + "\"/></svg>";
	const auto		  areaDrawing = [](const std::string& file) { return "<drawing file=\"" + file + "\" minX=\"-1\" minY=\"1\" maxX=\"1\" maxY=\"3\"/>"; };
	const std::string box = "<parts>" + block("a", -0.5F, -0.5F, 0.5F, 0.5F, 0, 1) + "</parts><placements>" + place("a") + "</placements>";
	folder.write("OneFile/a.svg", star);
	std::string copies;
	for (int i = 0; i < 10; ++i) {
		const std::string file = "a" + std::to_string(i) + ".svg";
		folder.write("Copies/" + file, star);
		copies += areaDrawing(file);
	}
	writeDef("OneFile", box + "<useAreas>" + areaDrawing("a.svg") + areaDrawing("./a.svg") + areaDrawing(".//a.svg") + rect(-1, 1, 1, 3) + "</useAreas>");
	writeDef("Copies", box + "<useAreas>" + copies + rect(-1, 1, 1, 3) + "</useAreas>");
	load("OneFile", AssetChecks::Game);
	EXPECT_EQ(issues("OneFile").size(), 1U) << ::testing::PrintToString(issues("OneFile"));
	EXPECT_TRUE(hasIssue("OneFile", "on the drawing rectangle of the use area (and 2 more uses)"));
	EXPECT_TRUE(hasIssue("Copies", "drawing 'a7.svg' has an outline of 8001 points that crosses or touches itself more than"));
	EXPECT_TRUE(hasIssue("Copies", "drawing 'a8.svg' has filled shapes whose points, squared and added up, pass")) << "eight are counted, and use up the time";
	EXPECT_TRUE(hasIssue("Copies", "drawing 'a9.svg' has filled shapes whose points, squared and added up, pass"));
}

// Parts that overlap in height are named a pair once, however often they are placed, and ten pairs at most.
TEST_F(PartsAssetTest, Rule9NamesOverlappingPartsOnceAPairAndTenPairsAtMost) {
	std::string parts;
	std::string places;
	for (int i = 0; i < 6; ++i) {
		const std::string name = "a" + std::to_string(i);
		parts += block(name, 0, 0, 1, 1, 0, 1);
		places += place(name);
	}
	writeDef("Heap", "<parts>" + block("a", 0, 0, 1, 1, 0, 1) + "</parts><placements>" + svg_paths::repeated(place("a"), 20) + "</placements>");
	writeDef("Pairs", "<parts>" + parts + "</parts><placements>" + places + "</placements>");
	load("Heap", AssetChecks::Game);
	EXPECT_EQ(issues("Heap").size(), 1U) << ::testing::PrintToString(issues("Heap"));
	EXPECT_EQ(issues("Pairs").size(), 11U) << ::testing::PrintToString(issues("Pairs"));
	EXPECT_TRUE(hasIssue("Pairs", "5 more pairs of parts overlap in plan and in height"));
}

// The limits compose: a part as large as the limit allows takes a drawing that fills its top, and a viewBox written with
// commas reads as one written with spaces.
TEST_F(PartsAssetTest, Rule13ALegalPartsOwnDrawingIsNeverOutOfScale) {
	folder.write("Vast/top.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0,0,200,10\"><rect width=\"200\" height=\"10\" fill=\"#808080\"/></svg>");
	writeDef(
		"Vast",
		"<parts><part name=\"slab\"><footprint>" + rect(-100, -5, 100, 5) + "</footprint><height bottom=\"0\" top=\"0.5\"/><top drawing=\"top.svg\"/>"
		"<sides color=\"#808080\"/></part></parts><placements>" + place("slab") + "</placements>"
	);
	const AssetDefinition* def = load("Vast");
	ASSERT_NE(def, nullptr);
	EXPECT_FALSE(hasIssue("Vast", "drawing 'top.svg'")) << "its view may pass rule 12 at a turn; its drawing is in scale";
	ASSERT_TRUE(def->parts->parts[0].topDrawing.has_value());
}
