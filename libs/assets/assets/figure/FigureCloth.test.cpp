// A slot's cut cloth on a posed figure (garment-slots.md, sections 3 and 4).

#include "assets/figure/FigureCloth.h"

#include "assets/figure/Figure.test.h"
#include "assets/figure/GarmentDrawings.test.h"
#include "assets/figure/GarmentSlots.h"

#include <glm/geometric.hpp>
#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using namespace assets;

namespace {

	class FigureClothTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() {
			human = new HumanFigure(loadHumanFigure());
			test_support::TempFolder folder{"figure-cloth"};
			addTestGarments(*human, folder.path());
		}
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override { ASSERT_NE(human->figure, nullptr); }

		[[nodiscard]] static const GarmentSlotDef& slotOf(const char* garment, GarmentSlot slot) {
			return *std::ranges::find(human->garments.at(garment)->slots, slot, &GarmentSlotDef::slot);
		}

		static HumanFigure* human;
	};

	HumanFigure* FigureClothTest::human = nullptr;

	/// A drum standing on the ground: u round it, v down it.
	glm::vec3 onDrum(SlotSide side, glm::vec2 at, float turn) {
		const float angle = aroundBody(GarmentSlot::Body, side, at.x, false) * std::numbers::pi_v<float> / 2.0F + turn;
		return {0.2F * std::sin(angle), 0.2F * std::cos(angle), (260.0F - at.y) * 0.002F};
	}

	float areaOf(const std::vector<glm::vec2>& ring) {
		float area = 0.0F;
		for (size_t i = 0; i < ring.size(); ++i) {
			const glm::vec2 next = ring[(i + 1) % ring.size()];
			area += ring[i].x * next.y - next.x * ring[i].y;
		}
		return std::abs(area) / 2.0F;
	}

} // namespace

// Looked at level, a drum's near half is a flat strip as wide as it is, and only what faces the viewer is on it.
TEST_F(FigureClothTest, NothingFacingAwayIsKept) {
	const GarmentSlotDef&			slot = slotOf("SlotDress", GarmentSlot::Body);
	const std::vector<cedar::Color> colors = {{1.0F, 0.0F, 0.0F, 1.0F}, {0.0F, 1.0F, 0.0F, 1.0F}};
	const ViewProjection			view = viewProjection(Viewpoint::Front, human->view);
	for (const auto& cut : slot.cuts) {
		for (int turn = 0; turn < 8; ++turn) {
			const float		   radians = static_cast<float>(turn) * std::numbers::pi_v<float> / 4.0F + 0.1F;
			const WrappedCloth wrapped = wrapCloth({
				.cut = *cut,
				.firstRow = 0,
				.rowCount = cut->grid.rowCount(),
				.place = [&](SlotSide side, glm::vec2 at) { return onDrum(side, at, radians); },
				.view = view,
				.colors = colors,
				.keepFarSide = true,
			});
			// The dress and its belt cover the strip once each, near side and far side alike.
			float nearArea = 0.0F;
			float farArea = 0.0F;
			float widest = 0.0F;
			for (const ClothPatch& patch : wrapped.nearSide.patches) {
				nearArea += areaOf(patch.ring);
				for (const glm::vec2 point : patch.ring) {
					widest = std::max(widest, std::abs(point.x));
				}
			}
			for (const ClothPatch& patch : wrapped.farSide.patches) {
				farArea += areaOf(patch.ring);
			}
			const float strip = 0.4F * 0.52F * (1.0F + 16.0F / 260.0F);
			// A coarse grid cuts the drum's round to a few flats.
			const float coarse = cut->grid.columnCount() <= 2 ? 0.35F : cut->grid.columnCount() <= 4 ? 0.08F : 0.03F;
			EXPECT_NEAR(nearArea, strip, strip * coarse) << cut->grid.columnCount() << " columns, turn " << turn;
			EXPECT_NEAR(farArea, strip, strip * coarse) << cut->grid.columnCount() << " columns, turn " << turn;
			EXPECT_LE(widest, 0.2F + 1.0e-4F);
			EXPECT_FALSE(wrapped.nearSide.hulls.empty());
			EXPECT_FALSE(wrapped.farSide.hulls.empty());
		}
	}
}

// Its hem is the only edge of a dress top open at the neck; its seams and its waist are none.
TEST_F(FigureClothTest, ALineRunsAlongWhatWasDrawnAlone) {
	const auto linesOf = [&](const char* garment, GarmentSlot slot, SlotSide side) { return slotOf(garment, slot).cuts.back()->sides[static_cast<size_t>(side)].lines; };
	const auto dress = linesOf("SlotDress", GarmentSlot::Body, SlotSide::Front);
	ASSERT_EQ(dress.size(), 1U);
	EXPECT_TRUE(std::ranges::all_of(dress[0].points, [](const ClothLine::Point& point) { return point.at.y == 0.0F; }));
	// An open jacket has one down each side of its opening, over the lapels, and none where a lapel lies on the front.
	float lowest = 0.0F;
	for (const ClothLine& line : linesOf("TuxedoJacket", GarmentSlot::Body, SlotSide::Front)) {
		for (const ClothLine::Point& point : line.points) {
			lowest = std::max(lowest, point.at.y);
			EXPECT_TRUE(point.at.y < 1.0F || point.at.y > 190.0F || (point.at.x > 66.0F && point.at.x < 134.0F) || point.at.y > 146.0F) << point.at.x << ", " << point.at.y;
		}
	}
	EXPECT_FLOAT_EQ(lowest, 206.0F);
	// A stripe has none, and a sleeve's is its cuff.
	for (const ClothLine& line : linesOf("StripedShirt", GarmentSlot::RightArm, SlotSide::Front)) {
		for (const ClothLine::Point& point : line.points) {
			EXPECT_FLOAT_EQ(point.at.y, 232.0F);
		}
	}
}

TEST_F(FigureClothTest, ALaterLayerClearsTheOnesUnderItOnEveryPartOfItsSlot) {
	const SkeletonDef&			   skeleton = human->figure->skeleton;
	std::vector<FigureWorn>		   outfit;
	for (const char* name : {"TuxedoShirt", "TuxedoJacket"}) {
		outfit.push_back(human->worn(name));
	}
	const std::vector<DressedPart> dressed = dressFigure(*human->figure, human->body, outfit, 24.0F, *human->figure->clip("stand"));
	const SlotBones				   arm = *slotBones(GarmentSlot::RightArm, skeleton, human->body);
	for (const size_t part : {SkeletonDef::kSpineBone, arm.part(skeleton, 0), arm.part(skeleton, 1)}) {
		ASSERT_EQ(dressed[part].cloth.size(), 2U);
		const ClothLayer& shirt = dressed[part].cloth[0];
		const ClothLayer& jacket = dressed[part].cloth[1];
		EXPECT_GE(jacket.standOff.start, shirt.standOff.start + 0.005F - 1.0e-6F);
		EXPECT_GE(jacket.standOff.end, shirt.standOff.end + 0.005F - 1.0e-6F);
		EXPECT_FLOAT_EQ(dressed[part].wornBetween(0.45F, 0.9F), std::max(jacket.standOff.start, jacket.standOff.end));
	}
	EXPECT_FLOAT_EQ(dressed[arm.part(skeleton, 0)].cloth[1].looseEnd, dressed[arm.part(skeleton, 1)].cloth[1].looseEnd) << "pushed out as one";

	// So are `body` and `legs`, clear of what the trunk wears and of the skirt under them.
	std::vector<FigureWorn> skirts;
	for (const char* name : {"SlotSkirt", "SlotDress"}) {
		skirts.push_back(human->worn(name));
	}
	const DressedPart trunk = dressFigure(*human->figure, human->body, skirts, 24.0F, *human->figure->clip("stand"))[SkeletonDef::kSpineBone];
	ASSERT_EQ(trunk.cloth.size(), 2U);
	ASSERT_EQ(trunk.hanging.size(), 2U);
	EXPECT_GT(trunk.cloth[1].looseEnd, trunk.cloth[1].slot->looseEnd);
	EXPECT_FLOAT_EQ(trunk.hanging[1].looseStart, trunk.cloth[1].looseEnd) << "no step at the waist";
	EXPECT_GE(trunk.hanging[1].looseStart, trunk.cloth[0].looseEnd + 0.005F - 1.0e-6F);
	EXPECT_GE(trunk.hanging[1].looseStart, trunk.hanging[0].looseStart + 0.005F - 1.0e-6F);

	// One sleeve is one arm.
	const std::vector<FigureWorn> striped = {human->worn("StripedShirt")};
	const std::vector<DressedPart> bare = dressFigure(*human->figure, human->body, striped, 24.0F, *human->figure->clip("stand"));
	const SlotBones				   left = *slotBones(GarmentSlot::LeftArm, skeleton, human->body);
	EXPECT_EQ(bare[arm.part(skeleton, 0)].cloth.size(), 1U);
	EXPECT_EQ(bare[left.part(skeleton, 0)].cloth.size(), 0U);
	EXPECT_EQ(bare[left.part(skeleton, 0)].wornBetween(0.0F, 1.0F), 0.0F);
}

// Section 4: what a layer hides is left out, cell by cell, and the skin under it row by row.
TEST_F(FigureClothTest, AnOpenJacketKeepsTheShirtInItsOpeningAndAClosedOneDropsItAndTheSkin) {
	const auto dressedIn = [&](std::initializer_list<const char*> names, std::vector<FigureWorn>& outfit) {
		for (const char* name : names) {
			outfit.push_back(human->worn(name));
		}
		return dressFigure(*human->figure, human->body, outfit, 24.0F, *human->figure->clip("stand"));
	};
	const auto leftOut = [](const ClothLayer& layer, SlotSide side) {
		return std::ranges::count(layer.covered[static_cast<size_t>(side)], uint8_t{1});
	};
	const auto skinOf = [](const DressedPart& part) {
		return std::ranges::count_if(part.stretches, [&](const PartStretch& stretch) { return part.layers[stretch.layer].worn == nullptr; });
	};

	std::vector<FigureWorn>		   openOutfit;
	const std::vector<DressedPart> open = dressedIn({"TuxedoShirt", "TuxedoJacket"}, openOutfit);
	const ClothLayer&			   shirt = open[SkeletonDef::kSpineBone].cloth.front();
	EXPECT_EQ(leftOut(shirt, SlotSide::Front), 0) << "its front is open from the neck down";
	EXPECT_GT(leftOut(shirt, SlotSide::Back), 0);
	EXPECT_EQ(leftOut(open[SkeletonDef::kSpineBone].cloth.back(), SlotSide::Back), 0) << "nothing is over the jacket";

	// The dress is drawn whole on the body.
	std::vector<FigureWorn>		   closedOutfit;
	const std::vector<DressedPart> closed = dressedIn({"TuxedoShirt", "SlotDress"}, closedOutfit);
	const ClothLayer&			   under = closed[SkeletonDef::kSpineBone].cloth.front();
	for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
		EXPECT_EQ(leftOut(under, side), std::ssize(under.covered[static_cast<size_t>(side)]));
	}
	EXPECT_EQ(skinOf(closed[SkeletonDef::kSpineBone]), 0);

	// A sleeve: the skin at the wrist is bare, and what is under the upper arm's cloth is not lofted.
	const SkeletonDef& skeleton = human->figure->skeleton;
	const SlotBones	   arm = *slotBones(GarmentSlot::RightArm, skeleton, human->body);
	EXPECT_EQ(skinOf(open[arm.part(skeleton, 0)]), 0);
	EXPECT_EQ(skinOf(open[arm.part(skeleton, 1)]), 1);
	EXPECT_EQ(skinOf(open[skeleton.limbPart(arm.limb, arm.side, arm.firstBone + arm.boneCount)]), 1) << "no glove";
}

// An inner layer can show past an outer one's edge, so a cell goes only with all the cells round it, over the seams too.
TEST_F(FigureClothTest, ACellIsHiddenWhenTheCellsRoundItAreFullToo) {
	ClothCut cut{.grid = {.columns = {0.0F, 50.0F, 100.0F}, .rows = {0.0F, 10.0F, 20.0F, 30.0F}}, .sides = {}};
	for (ClothSide& side : cut.sides) {
		side.full.assign(6, 1);
		side.topCrossed.assign(3, 1);
		side.bottomCrossed.assign(3, 1);
	}
	const WornCut inner{.cut = &cut, .mirrored = false};
	EXPECT_EQ(coveredCells(inner, std::vector{inner})[0], std::vector<uint8_t>(6, 1));
	EXPECT_TRUE(bareSpans(std::vector{inner}).empty());

	// A hole at the top of the front, at the wearer's right.
	ClothCut holed = cut;
	holed.sides[0].full[holed.grid.cell(0, 0)] = 0;
	const CoveredCells beside = coveredCells(inner, std::vector{WornCut{.cut = &holed, .mirrored = false}});
	EXPECT_EQ(beside[0], (std::vector<uint8_t>{0, 0, 0, 0, 1, 1}));
	EXPECT_EQ(beside[1], (std::vector<uint8_t>{1, 0, 1, 0, 1, 1})) << "the back's far column is beside it, over the seam";
	const CoveredCells across = coveredCells(inner, std::vector{WornCut{.cut = &holed, .mirrored = true}});
	EXPECT_EQ(across[1], (std::vector<uint8_t>{0, 1, 0, 1, 1, 1})) << "mirrored, the hole is at the left";
	// Another layer that fills the hole closes the row between them, but hides no cell alone.
	const std::vector<BareSpan> bare = bareSpans(std::vector{WornCut{.cut = &holed, .mirrored = false}});
	ASSERT_EQ(bare.size(), 2U);
	EXPECT_EQ(bare[0].to, 10.0F);
	EXPECT_GT(bare[1].to, 10.0F);
	EXPECT_LT(bare[1].to, 20.0F);
	EXPECT_TRUE(bareSpans(std::vector{WornCut{.cut = &holed, .mirrored = false}, inner}).empty());
}

// Garments for two figures can be cut on different grids: neither hides the other's cells, or reads past its own.
TEST_F(FigureClothTest, ACutOnAnotherGridHidesNothing) {
	const auto fullCut = [](std::vector<float> columns, std::vector<float> rows) {
		ClothCut cut{.grid = {.columns = std::move(columns), .rows = std::move(rows)}, .sides = {}};
		for (ClothSide& side : cut.sides) {
			side.full.assign(cut.grid.columnCount() * cut.grid.rowCount(), 1);
			side.topCrossed.assign(cut.grid.rowCount(), 1);
			side.bottomCrossed.assign(cut.grid.rowCount(), 1);
		}
		return cut;
	};
	const ClothCut fine = fullCut({0.0F, 25.0F, 50.0F, 75.0F, 100.0F}, {0.0F, 10.0F, 20.0F, 30.0F});
	const ClothCut coarse = fullCut({0.0F, 50.0F, 100.0F}, {0.0F, 30.0F});
	EXPECT_EQ(coveredCells({.cut = &fine}, std::vector{WornCut{.cut = &coarse}})[0], std::vector<uint8_t>(12, 0));
	EXPECT_EQ(coveredCells({.cut = &coarse}, std::vector{WornCut{.cut = &fine}})[1], std::vector<uint8_t>(2, 0));
	EXPECT_TRUE(bareSpans(std::vector{WornCut{.cut = &fine}, WornCut{.cut = &coarse}}).empty()) << "the first is full by itself";
}

// Cloth with no gap from its top to its hem is closed, wherever the hem is: an opening, or one side alone, is not.
TEST_F(FigureClothTest, ClothIsClosedWithNoGapDownToItsHem) {
	const auto closed = [](const char* garment, float hem) {
		const GarmentSlotDef& slot = slotOf(garment, GarmentSlot::Legs);
		return std::ranges::all_of(slot.cuts, [&](const auto& cut) { return closedRound(*cut, hem); });
	};
	EXPECT_TRUE(closed("SlotDress", 300.0F));
	EXPECT_FALSE(closed("OpenCoat", 240.0F));
	EXPECT_FALSE(closed("TuxedoJacket", 300.0F));

	GarmentDef dress = *human->garments.at("SlotDress");
	const auto legs = std::ranges::find(dress.slots, GarmentSlot::Legs, &GarmentSlotDef::slot);
	for (std::optional<SlotDrawing>& drawing : legs->drawings) {
		drawing->svg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 300"><path data-color="main" d="M0,0 H200 V130 H0 Z"/></svg>)";
	}
	std::vector<DrawingIssue>				issues;
	const std::shared_ptr<const GarmentDef> shorter = cutGarment(dress, *human->figure, issues);
	for (const auto& cut : shorter->slots[static_cast<size_t>(legs - dress.slots.begin())].cuts) {
		EXPECT_TRUE(closedRound(*cut, 130.0F)) << "in the middle of a row";
		EXPECT_FALSE(closedRound(*cut, 150.0F));
	}
}

// Far off, a row one shape fills is one patch. An opening stays open, and a plaid drawn as one stroke stays lines.
TEST_F(FigureClothTest, AWholeRowIsOnePatchOnlyWhereOneShapeFillsIt) {
	const GarmentDef&		 shirt = *human->garments.at("StripedShirt");
	std::vector<std::string> issues;
	const auto				 shapes = readSlotDrawing(
		  {.svg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 260">
			<path data-color="main" d="M0,0 H200 V50 H0 Z"/>
			<path data-color="stripe" d="M20,10 H180 V40 H20 Z"/>
			<path data-color="main" d="M0,50 H200 V165 H140 V60 H60 V165 H0 Z"/>
			<path data-color="stripe" fill="none" stroke="#000000" stroke-width="4" d="M0,190 H200 M0,240 H200 M20,170 V255 M180,170 V255"/></svg>)",
		   .file = "body-front.svg",
		   .slot = GarmentSlot::Body,
		   .colors = shirt.colors},
		  issues
	  );
	ASSERT_TRUE(issues.empty()) << issues.front();
	ClothCut cut{.grid = slotGrid(GarmentSlot::Body, 4, 0), .sides = {}};
	ASSERT_EQ(cut.grid.rows, (std::vector<float>{0.0F, 50.0F, 165.0F, 260.0F}));
	cut.sides[0] = cutSide(shapes, {}, GarmentSlot::Body, cut.grid, 4.0F);
	const std::vector<cedar::Color> colors = {{1.0F, 0.0F, 0.0F, 1.0F}, {0.0F, 1.0F, 0.0F, 1.0F}};
	const auto						rowOf = [&](size_t row, bool whole) {
		 return wrapCloth({
							 .cut = cut,
							 .firstRow = row,
							 .rowCount = 1,
							 .place = [](SlotSide /*side*/, glm::vec2 at) { return glm::vec3{at.x * 0.002F, 0.0F, (260.0F - at.y) * 0.002F}; },
							 .view = viewProjection(Viewpoint::Front, human->view),
							 .colors = colors,
							 .joined = whole ? JoinedPatches::All : JoinedPatches::None,
						 })
			 .nearSide.patches;
	};
	const auto areaOfAll = [](const std::vector<ClothPatch>& patches) {
		float area = 0.0F;
		for (const ClothPatch& patch : patches) {
			area += areaOf(patch.ring);
		}
		return area;
	};
	EXPECT_GT(rowOf(0, false).size(), 2U);
	const std::vector<ClothPatch> full = rowOf(0, true);
	ASSERT_EQ(full.size(), 2U) << "one of each shape";
	EXPECT_EQ(full[0].color.r, 1.0F) << "the shirt, and its stripe over it";
	EXPECT_EQ(full[1].color.g, 1.0F);
	EXPECT_NEAR(areaOf(full[0].ring), 0.4F * 0.1F, 1.0e-4F);
	EXPECT_NEAR(areaOf(full[1].ring), 0.32F * 0.06F, 1.0e-4F);

	const std::vector<ClothPatch> open = rowOf(1, true);
	EXPECT_EQ(open.size(), 3U) << "one each side of the opening, and one over it";
	EXPECT_LT(areaOfAll(open), 0.75F * 0.4F * 0.23F) << "the opening is not painted over";

	const std::vector<ClothPatch> plaid = rowOf(2, true);
	EXPECT_EQ(plaid.size(), rowOf(2, false).size());
	EXPECT_LT(areaOfAll(plaid), 0.25F * 0.4F * 0.19F) << "what is between the lines shows";
}

// Far off, a garment in one colour is one patch however many rows it is cut in, but where it is folded over its own
// stripe it stays over it.
TEST_F(FigureClothTest, RowsOfOneColorAreJoinedAndStayOverWhatTheyCover) {
	const GarmentDef&		 shirt = *human->garments.at("StripedShirt");
	std::vector<std::string> issues;
	const auto				 shapes = readSlotDrawing(
		  {.svg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 260">
			<path data-color="main" d="M0,0 H200 V260 H0 Z"/>
			<path data-color="stripe" d="M20,10 H180 V40 H20 Z"/></svg>)",
		   .file = "body-front.svg",
		   .slot = GarmentSlot::Body,
		   .colors = shirt.colors},
		  issues
	  );
	ASSERT_TRUE(issues.empty()) << issues.front();
	ClothCut cut{.grid = slotGrid(GarmentSlot::Body, 4, 0), .sides = {}};
	ASSERT_EQ(cut.grid.rows, (std::vector<float>{0.0F, 50.0F, 165.0F, 260.0F}));
	cut.sides[0] = cutSide(shapes, {}, GarmentSlot::Body, cut.grid, 4.0F);
	const std::vector<cedar::Color> colors = {{1.0F, 0.0F, 0.0F, 1.0F}, {0.0F, 1.0F, 0.0F, 1.0F}};
	// `heights` and `out` are the cloth's at the grid's four lines: how high, and how far toward the viewer.
	const auto redOrGreen = [&](const std::array<float, 4>& heights, const std::array<float, 4>& out) {
		const std::vector<ClothPatch> patches = wrapCloth({
			.cut = cut,
			.firstRow = 0,
			.rowCount = 3,
			.place = [&](SlotSide /*side*/, glm::vec2 at) {
				const size_t row = at.y < 50.0F ? 0 : at.y < 165.0F ? 1 : 2;
				const float	 down = (at.y - cut.grid.rows[row]) / (cut.grid.rows[row + 1] - cut.grid.rows[row]);
				return glm::vec3{at.x * 0.002F, std::lerp(out[row], out[row + 1], down), std::lerp(heights[row], heights[row + 1], down)};
			},
			.view = viewProjection(Viewpoint::Front, human->view),
			.colors = colors,
			.joined = JoinedPatches::All,
		}).nearSide.patches;
		std::string painted;
		for (const ClothPatch& patch : patches) {
			painted += patch.color.r > 0.5F ? 'r' : 'g';
		}
		return painted;
	};
	EXPECT_EQ(redOrGreen({0.52F, 0.42F, 0.19F, 0.0F}, {}), "rg");
	EXPECT_EQ(redOrGreen({0.50F, 0.30F, 0.45F, 0.20F}, {0.0F, 0.0F, 0.05F, 0.1F}), "rgr") << "the last row hangs over the stripe, and the one between is turned away";
}

// Two fronts of one colour, each drawn three times over: cloth on cloth is no more cloth, and the gap stays open.
TEST_F(FigureClothTest, AGapBesideClothDrawnOverItselfStaysOpen) {
	const GarmentDef&		 shirt = *human->garments.at("StripedShirt");
	const std::string		 fronts = R"(<path data-color="main" d="M0,0 H60 V260 H0 Z M140,0 H200 V260 H140 Z"/>)";
	std::vector<std::string> issues;
	const auto				 shapes = readSlotDrawing(
		  {.svg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 200 260">)" + fronts + fronts + fronts + "</svg>",
		   .file = "body-front.svg",
		   .slot = GarmentSlot::Body,
		   .colors = shirt.colors},
		  issues
	  );
	ASSERT_TRUE(issues.empty()) << issues.front();
	ClothCut cut{.grid = slotGrid(GarmentSlot::Body, 4, 0), .sides = {}};
	cut.sides[0] = cutSide(shapes, {}, GarmentSlot::Body, cut.grid, 4.0F);
	const std::vector<cedar::Color>	colors(2);
	const std::vector<ClothPatch>	patches = wrapCloth({
		  .cut = cut,
		  .firstRow = 0,
		  .rowCount = cut.grid.rowCount(),
		  .place = [](SlotSide /*side*/, glm::vec2 at) { return glm::vec3{at.x * 0.002F, 0.0F, (260.0F - at.y) * 0.002F}; },
		  .view = viewProjection(Viewpoint::Front, human->view),
		  .colors = colors,
		  .joined = JoinedPatches::All,
	  }).nearSide.patches;
	ASSERT_EQ(patches.size(), 2U) << "one each side of the gap";
	for (const ClothPatch& patch : patches) {
		EXPECT_NEAR(areaOf(patch.ring), 0.12F * 0.52F, 1.0e-4F);
	}
}

// A line that starts a cell behind the cloth is a run of its own, not joined to what it was in the cell before.
TEST_F(FigureClothTest, ALineThatGoesBehindIsBrokenThere) {
	ClothCut cut = *slotOf("SlotDress", GarmentSlot::Body).cuts.front();
	ASSERT_EQ(cut.grid.columns, (std::vector<float>{0.0F, 50.0F, 100.0F, 150.0F, 200.0F}));
	ASSERT_EQ(cut.grid.rows[1], 50.0F);
	cut.sides[1] = {};
	cut.sides[0].lines = {{.points = {{.at = {110.0F, 50.0F}, .row = 0, .column = 2}, {.at = {150.0F, 50.0F}, .row = 1, .column = 3}, {.at = {200.0F, 60.0F}, .row = 1, .column = 3}}}};
	// A flat sheet, folded back on itself at 150 below its first row.
	const std::vector<cedar::Color> colors(2);
	const WrappedCloth				wrapped = wrapCloth({
					 .cut = cut,
					 .firstRow = 0,
					 .rowCount = cut.grid.rowCount(),
					 .place =
						 [](SlotSide /*side*/, glm::vec2 at) {
				 const float across = at.y > 50.0F ? std::abs(at.x - 150.0F) : at.x;
				 return glm::vec3{across * 0.002F, 0.0F, (260.0F - at.y) * 0.002F};
			 },
					 .view = viewProjection(Viewpoint::Front, human->view),
					 .colors = colors,
	 });
	EXPECT_EQ(wrapped.nearSide.lines.size(), 2U);
}
