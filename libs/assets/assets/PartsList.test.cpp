// Tests for the asset manager's parts list (rotatable-placed-items.md, section 16): the rows a parts def gives, and
// the region a row picked there is marked with in the preview.

#include "assets/PartsList.h"

#include "assets/ItemView.h"
#include "assets/PartsAsset.test.h"
#include "assets/TurnQuanta.h"
#include "assets/ViewConfig.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace assets;
using namespace assets::parts_fixtures;

namespace {

	class PartsListTest : public PartsTest {};

	std::vector<std::string> names(const std::vector<PartSurfaceRow>& faces) {
		std::vector<std::string> out;
		for (const PartSurfaceRow& face : faces) {
			out.push_back(face.name);
		}
		return out;
	}

	std::vector<std::string> files(const std::vector<PartSurfaceRow>& faces) {
		std::vector<std::string> out;
		for (const PartSurfaceRow& face : faces) {
			out.push_back(face.art == PartSurfaceRow::Art::Plain ? "plain" : face.file);
		}
		return out;
	}

} // namespace

TEST_F(PartsListTest, TheWorkbenchListsEveryPartWithItsFootprintHeightsPlacementsAndFaces) {
	writeWorkbench();
	const AssetDefinition* def = load("Workbench");
	ASSERT_NE(def, nullptr);
	const std::vector<PartRow> rows = partsList(*def->parts);
	ASSERT_EQ(rows.size(), 4U);

	const PartRow& carcass = rows[0];
	EXPECT_EQ(carcass.name, "carcass");
	EXPECT_EQ(carcass.footprint.shape, AuthoredFootprint::Shape::Rect);
	EXPECT_FLOAT_EQ(carcass.footprint.minX, -1.42F);
	EXPECT_FLOAT_EQ(carcass.footprint.maxY, 0.42F);
	EXPECT_NEAR(carcass.sizeMeters.x, 2.84F, 1e-5F);
	EXPECT_NEAR(carcass.sizeMeters.y, 0.84F, 1e-5F);
	EXPECT_FLOAT_EQ(carcass.bottomMeters, 0.0F);
	EXPECT_FLOAT_EQ(carcass.topMeters, 0.72F);
	EXPECT_FALSE(carcass.flat);
	EXPECT_TRUE(carcass.outlined);
	EXPECT_FALSE(carcass.leftOut);
	EXPECT_EQ(carcass.top.art, PartSurfaceRow::Art::Plain);
	EXPECT_EQ(formatRgbHexColor(carcass.top.color), "#9A6A3F");
	// A rect's faces in its edge order, each with the drawing it takes and what that drawing covers.
	EXPECT_EQ(names(carcass.faces), (std::vector<std::string>{"back", "right", "front", "left"}));
	EXPECT_EQ(files(carcass.faces), (std::vector<std::string>{"carcass-back.svg", "carcass-end.svg", "carcass-front.svg", "carcass-end.svg"}));
	EXPECT_NEAR(carcass.faces[0].sizeMeters.x, 2.84F, 1e-5F);
	EXPECT_NEAR(carcass.faces[1].sizeMeters.x, 0.84F, 1e-5F);
	EXPECT_NEAR(carcass.faces[1].sizeMeters.y, 0.72F, 1e-5F);

	// The worktop's long edges have no drawing: plain, in the sides' colour.
	const PartRow& worktop = rows[1];
	EXPECT_EQ(worktop.top.art, PartSurfaceRow::Art::Drawn);
	EXPECT_EQ(worktop.top.file, "worktop-top.svg");
	EXPECT_NEAR(worktop.top.sizeMeters.x, 3.0F, 1e-5F);
	EXPECT_EQ(files(worktop.faces), (std::vector<std::string>{"plain", "worktop-end.svg", "plain", "worktop-end.svg"}));
	EXPECT_EQ(formatRgbHexColor(worktop.faces[0].color), "#B38654");

	const PartRow& vise = rows[2];
	ASSERT_EQ(vise.placements.size(), 1U);
	EXPECT_EQ(vise.placements[0].placement, 2U);
	EXPECT_FLOAT_EQ(vise.placements[0].offsetMeters.x, 1.18F);
	EXPECT_FLOAT_EQ(vise.placements[0].offsetMeters.y, 0.39F);
	EXPECT_FLOAT_EQ(vise.placements[0].turnDegrees, 0.0F);
}

TEST_F(PartsListTest, ARepeatedPartARoundAndAFlatPart) {
	const float edge = 2.0F * 0.3F * std::sin(3.14159265F / 8.0F);
	folder.write("Mix/stave.svg", svg(edge, 0.6F));
	folder.write("Mix/mat.svg", svg(2.0F, 2.0F));
	writeDef(
		"Mix",
		"<parts><part name=\"mat\" outline=\"none\"><footprint>" + rect(-1.0F, -1.0F, 1.0F, 1.0F) +
			"</footprint><height bottom=\"0\" top=\"0\"/><top drawing=\"mat.svg\"/></part>" + block("leg", -0.05F, -0.05F, 0.05F, 0.05F, 0.0F, 0.4F) +
			"<part name=\"drum\"><footprint><round x=\"0.5\" y=\"0\" radius=\"0.3\" sides=\"8\"/></footprint><height bottom=\"0\" top=\"0.6\"/>"
			"<top color=\"#556677\"/><sides color=\"#445566\" drawing=\"stave.svg\"/></part></parts><placements>" +
			place("mat") + place("leg", -0.8F, -0.8F) + place("drum") + place("leg", -0.8F, 0.8F, -30.0F) + "</placements>"
	);
	const AssetDefinition* def = load("Mix");
	ASSERT_NE(def, nullptr);
	EXPECT_TRUE(issues("Mix").empty()) << ::testing::PrintToString(issues("Mix"));
	const std::vector<PartRow> rows = partsList(*def->parts);
	ASSERT_EQ(rows.size(), 3U);

	const PartRow& mat = rows[0];
	EXPECT_TRUE(mat.flat);
	EXPECT_FALSE(mat.outlined);
	EXPECT_EQ(mat.top.file, "mat.svg");
	EXPECT_TRUE(mat.faces.empty()) << "a flat part has a top only";

	// Each placement of a part is a row of its own, by its place among the item's placements.
	const PartRow& leg = rows[1];
	ASSERT_EQ(leg.placements.size(), 2U);
	EXPECT_EQ(leg.placements[0].placement, 1U);
	EXPECT_EQ(leg.placements[1].placement, 3U);
	EXPECT_FLOAT_EQ(leg.placements[1].offsetMeters.y, 0.8F);
	EXPECT_NEAR(leg.placements[1].turnDegrees, -30.0F, 1e-4F);

	// A round's faces have no names and all draw the same, so they are one row.
	const PartRow& drum = rows[2];
	EXPECT_EQ(drum.footprint.shape, AuthoredFootprint::Shape::Round);
	EXPECT_FLOAT_EQ(drum.footprint.x, 0.5F);
	EXPECT_FLOAT_EQ(drum.footprint.radius, 0.3F);
	ASSERT_EQ(drum.faces.size(), 1U);
	EXPECT_EQ(drum.faces[0].name, "8 faces");
	EXPECT_EQ(drum.faces[0].count, 8U) << "the size below is each face's";
	EXPECT_EQ(drum.faces[0].file, "stave.svg");
	EXPECT_NEAR(drum.faces[0].sizeMeters.x, edge, 1e-5F);
	EXPECT_NEAR(drum.faces[0].sizeMeters.y, 0.6F, 1e-5F);
}

TEST_F(PartsListTest, ARefusedDrawingIsNamedOnItsSurfaceAndAPartLeftOutOrPlacedNowhereKeepsItsRow) {
	const float edge = 2.0F * 0.3F * std::sin(3.14159265F / 8.0F);
	folder.write("Skew/front.svg", svg(1.02F, 1.0F));
	folder.write("Skew/top.svg", svg(1.02F, 1.0F));
	folder.write("Skew/stave.svg", svg(edge * 1.05F, 0.6F));
	writeDef(
		"Skew",
		"<parts><part name=\"a\"><footprint>" + rect(0, 0, 1, 1) + "</footprint><height bottom=\"0\" top=\"1\"/><top color=\"#102030\" drawing=\"top.svg\"/>"
		"<sides color=\"#000000\"><face side=\"front\" drawing=\"front.svg\"/></sides></part>" + block("thin", 0.0F, 2.0F, 0.0F, 3.0F, 0.0F, 1.0F) +
			"<part name=\"drum\"><footprint><round x=\"3\" y=\"0\" radius=\"0.3\" sides=\"8\"/></footprint><height bottom=\"0\" top=\"0.6\"/>"
			"<top color=\"#556677\"/><sides color=\"#445566\" drawing=\"stave.svg\"/></part>" + block("spare", -5.0F, 0.0F, -4.0F, 1.0F, 0.0F, 1.0F) +
			"</parts><placements>" + place("a") + place("thin") + place("drum") + "</placements>"
	);
	const AssetDefinition* def = load("Skew");
	ASSERT_NE(def, nullptr);
	const std::vector<PartRow> rows = partsList(*def->parts);
	ASSERT_EQ(rows.size(), 4U);

	// 2% off its face's proportions: the face draws plain, and the list still names the file. A top's is named the same way.
	ASSERT_EQ(rows[0].faces.size(), 4U);
	const PartSurfaceRow& front = rows[0].faces[2];
	EXPECT_EQ(front.name, "front");
	EXPECT_EQ(front.art, PartSurfaceRow::Art::Refused);
	EXPECT_EQ(front.file, "front.svg");
	EXPECT_EQ(rows[0].faces[0].art, PartSurfaceRow::Art::Plain);
	EXPECT_EQ(rows[0].top.art, PartSurfaceRow::Art::Refused);
	EXPECT_EQ(rows[0].top.file, "top.svg");
	EXPECT_EQ(formatRgbHexColor(rows[0].top.color), "#102030") << "what the top draws in its place";

	// A round's faces share the one drawing, so the one row is refused with it.
	const PartRow& drum = rows[2];
	ASSERT_EQ(drum.faces.size(), 1U);
	EXPECT_EQ(drum.faces[0].count, 8U);
	EXPECT_EQ(drum.faces[0].art, PartSurfaceRow::Art::Refused);
	EXPECT_EQ(drum.faces[0].file, "stave.svg");

	// A part placed nowhere is an error, and keeps its row with its faces and no placements.
	const PartRow& spare = rows[3];
	EXPECT_TRUE(hasIssue("Skew", "part 'spare' is placed nowhere"));
	EXPECT_FALSE(spare.leftOut);
	EXPECT_TRUE(spare.placements.empty());
	EXPECT_EQ(spare.faces.size(), 4U);

	// A rect with no width fails rule 3: the part stays in the list, as written, with nothing built from it.
	const PartRow& thin = rows[1];
	EXPECT_TRUE(thin.leftOut);
	EXPECT_FLOAT_EQ(thin.footprint.minY, 2.0F);
	EXPECT_TRUE(thin.faces.empty());
	ASSERT_EQ(thin.placements.size(), 1U);
	EXPECT_TRUE(placementRegion(*def->parts, thin.placements[0].placement, 0.0F, GameViewConfig::Get().config()).empty());
}

TEST_F(PartsListTest, APlacementsRegionIsItsFootprintLiftedFromItsBottomToItsTop) {
	writeDef("Post", "<parts>" + block("post", -0.5F, -0.2F, 0.5F, 0.2F, 0.5F, 1.5F) + "</parts><placements>" + place("post", 1.0F, 0.0F) + "</placements>");
	const AssetDefinition* def = load("Post");
	ASSERT_NE(def, nullptr);
	const ViewConfig& config = GameViewConfig::Get().config();
	const auto		  box = [](const std::vector<glm::vec2>& ring) {
		   glm::vec2 low = ring.front();
		   glm::vec2 high = ring.front();
		   for (const glm::vec2& point : ring) {
			   low = glm::min(low, point);
			   high = glm::max(high, point);
		   }
		   return std::pair{low, high};
	};

	// Front on: the footprint's width, from its back edge raised by the top to its front edge raised by the bottom.
	const auto [low, high] = box(placementRegion(*def->parts, 0, 0.0F, config));
	EXPECT_NEAR(low.x, 0.5F, 1e-5F);
	EXPECT_NEAR(high.x, 1.5F, 1e-5F);
	EXPECT_NEAR(low.y, -0.2F - 1.5F * config.heightRatio, 1e-5F);
	EXPECT_NEAR(high.y, 0.2F - 0.5F * config.heightRatio, 1e-5F);

	// A quarter turn on, the item's +X is down the screen, so the post stands below the pivot, its long side upright.
	const auto [turnedLow, turnedHigh] = box(placementRegion(*def->parts, 0, turnRadiansFromQuanta(9000), config));
	EXPECT_NEAR(turnedLow.x, -0.2F, 1e-4F);
	EXPECT_NEAR(turnedHigh.x, 0.2F, 1e-4F);
	EXPECT_NEAR(turnedHigh.y, 1.5F - 0.5F * config.heightRatio, 1e-4F);
}

TEST_F(PartsListTest, APickIsHeldByNameAndPlacementAndFoundAgainAfterTheDefChanges) {
	// The list's rows after a load of these parts and placements.
	const auto rowsOf = [this](const std::string& parts, const std::string& placements) {
		writeDef("Rack", "<parts>" + parts + "</parts><placements>" + placements + "</placements>");
		const AssetDefinition* def = load("Rack");
		return def != nullptr && def->parts != nullptr ? partsList(*def->parts) : std::vector<PartRow>{};
	};
	// Three parts in a row, the peg placed twice.
	const std::string base = block("base", -0.5F, -0.5F, 0.5F, 0.5F, 0.0F, 0.2F);
	const std::string peg = block("peg", -0.1F, -0.1F, 0.1F, 0.1F, 0.0F, 0.5F);
	const std::string cap = block("cap", -0.2F, -0.2F, 0.2F, 0.2F, 0.0F, 0.3F);
	const std::string placeBase = place("base");
	const std::string nearPeg = place("peg", 2.0F, 0.0F);
	const std::string farPeg = place("peg", 3.0F, 0.0F, 30.0F);
	const std::string placeCap = place("cap", 5.0F, 0.0F);
	const auto		  row = [](uint32_t part, std::optional<uint32_t> placement = std::nullopt) {
		   return std::optional<PartsListPick>(PartsListPick{.part = part, .placement = placement});
	};

	const std::vector<PartRow> loaded = rowsOf(base + peg + cap, placeBase + nearPeg + farPeg + placeCap);
	ASSERT_EQ(loaded.size(), 3U);
	const std::optional<PartsPickIdentity> pegPick = pickIdentity(loaded, *row(1));
	const std::optional<PartsPickIdentity> farPegPick = pickIdentity(loaded, *row(1, 2U));
	ASSERT_TRUE(pegPick.has_value());
	ASSERT_TRUE(farPegPick.has_value());
	EXPECT_EQ(pegPick->partName, "peg");
	EXPECT_FALSE(pegPick->place.has_value());
	ASSERT_TRUE(farPegPick->place.has_value());
	EXPECT_FLOAT_EQ(farPegPick->place->offsetMeters.x, 3.0F);
	EXPECT_FALSE(pickIdentity(loaded, *row(7)).has_value()) << "no such row";
	EXPECT_FALSE(pickIdentity(loaded, *row(1, 0U)).has_value()) << "the base's placement is not one of the peg's";

	// Nothing changed: the same rows.
	EXPECT_EQ(resolvePick(loaded, *pegPick), row(1));
	EXPECT_EQ(resolvePick(loaded, *farPegPick), row(1, 2U));

	// The part ahead of the picked one deleted: every index moves down, and the pick is still the peg and its far placement.
	const std::vector<PartRow> baseGone = rowsOf(peg + cap, nearPeg + farPeg + placeCap);
	EXPECT_EQ(resolvePick(baseGone, *pegPick), row(0));
	EXPECT_EQ(resolvePick(baseGone, *farPegPick), row(0, 1U));

	// The picked part renamed: no part has the name, so there is no pick, though index 1 still holds a part.
	const std::vector<PartRow> renamed = rowsOf(
		base + block("dowel", -0.1F, -0.1F, 0.1F, 0.1F, 0.0F, 0.5F) + cap, placeBase + place("dowel", 2.0F, 0.0F) + place("dowel", 3.0F, 0.0F, 30.0F) + placeCap
	);
	EXPECT_FALSE(resolvePick(renamed, *pegPick).has_value());
	EXPECT_FALSE(resolvePick(renamed, *farPegPick).has_value());

	// The placements written in another order: the far peg is found where it now stands.
	const std::vector<PartRow> reordered = rowsOf(base + peg + cap, farPeg + placeCap + placeBase + nearPeg);
	EXPECT_EQ(resolvePick(reordered, *farPegPick), row(1, 0U));
	EXPECT_EQ(resolvePick(reordered, *pegPick), row(1));

	// The picked placement moved, or turned another way: it is another placement, so that pick is gone; the part's stays.
	const std::vector<PartRow> moved = rowsOf(base + peg + cap, placeBase + nearPeg + place("peg", 3.5F, 0.0F, 30.0F) + placeCap);
	EXPECT_FALSE(resolvePick(moved, *farPegPick).has_value());
	EXPECT_EQ(resolvePick(moved, *pegPick), row(1));
	const std::vector<PartRow> turned = rowsOf(base + peg + cap, placeBase + nearPeg + place("peg", 3.0F, 0.0F, 45.0F) + placeCap);
	EXPECT_FALSE(resolvePick(turned, *farPegPick).has_value());

	// Two placements the same in offset and turn mark one region: the first of them.
	const std::vector<PartRow> doubled = rowsOf(base + peg + cap, placeBase + nearPeg + farPeg + farPeg + placeCap);
	EXPECT_EQ(resolvePick(doubled, *farPegPick), row(1, 2U));

	// A part that can't be picked has no pick: placed nowhere, or left out of the item.
	const std::vector<PartRow> unplaced = rowsOf(base + peg + cap, placeBase + placeCap);
	EXPECT_FALSE(resolvePick(unplaced, *pegPick).has_value());
	const std::vector<PartRow> leftOut = rowsOf(base + block("peg", 0.1F, -0.1F, -0.1F, 0.1F, 0.0F, 0.5F) + cap, placeBase + nearPeg + farPeg + placeCap);
	EXPECT_FALSE(resolvePick(leftOut, *pegPick).has_value());
	EXPECT_FALSE(resolvePick(leftOut, *farPegPick).has_value());

	// Two parts of one name: loading gives the name's placements to the first, and the pick names the first too.
	const std::vector<PartRow> twins = rowsOf(base + peg + peg + cap, placeBase + nearPeg + farPeg + placeCap);
	ASSERT_EQ(twins.size(), 4U);
	EXPECT_TRUE(twins[2].placements.empty());
	EXPECT_EQ(resolvePick(twins, *pegPick), row(1));
}
