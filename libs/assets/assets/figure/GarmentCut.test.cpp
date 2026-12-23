// A garment's drawings cut into pieces, level by level (garment-slots.md, section 3).

#include "assets/figure/GarmentCut.h"

#include "assets/AssetDefinition.h"
#include "assets/figure/GarmentDrawings.test.h"
#include "assets/figure/GarmentSlots.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

using namespace assets;

namespace {

	float areaOf(const std::vector<glm::vec2>& ring) {
		float area = 0.0F;
		for (size_t i = 0; i < ring.size(); ++i) {
			const glm::vec2 current = ring[i];
			const glm::vec2 next = ring[(i + 1) % ring.size()];
			area += current.x * next.y - next.x * current.y;
		}
		return area / 2.0F;
	}

	class GarmentCutTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() {
			human = new HumanFigure(loadHumanFigure());
			test_support::TempFolder folder{"garment-cut"};
			addTestGarments(*human, folder.path());
		}
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override {
			ASSERT_NE(human->figure, nullptr);
			for (const ValidationIssue& issue : human->report.issues) {
				EXPECT_NE(issue.message.find("isn't drawn on a figure yet"), std::string::npos) << issue.defName << ": " << issue.message;
			}
		}

		[[nodiscard]] static const GarmentSlotDef& slotOf(const char* garment, GarmentSlot slot) {
			return *std::ranges::find(human->garments.at(garment)->slots, slot, &GarmentSlotDef::slot);
		}
		[[nodiscard]] static size_t levelOf(float density) {
			const std::vector<float>& levels = human->figure->detailLevels;
			return static_cast<size_t>(std::ranges::find(levels, density) - levels.begin());
		}

		static HumanFigure* human;
	};

	HumanFigure* GarmentCutTest::human = nullptr;

} // namespace

TEST_F(GarmentCutTest, PiecesAreConvexInTheirCellsAndCoverEveryShape) {
	const FigureDef& figure = *human->figure;
	for (const TestGarment& garment : testGarments()) {
		const GarmentDef& def = *human->garments.at(garment.name);
		for (const TestDrawing& drawing : garment.drawings) {
			for (const GarmentSlotDef& slot : def.slots) {
				for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
					if (slotFile(slot.slot, side) != drawing.file) {
						continue;
					}
					ASSERT_EQ(slot.cuts.size(), figure.detailLevels.size());
					for (size_t level = 0; level < slot.cuts.size(); ++level) {
						const std::string  where = garment.name + ", " + drawing.file + " at " + std::to_string(static_cast<int>(figure.detailLevels[level]));
						const ClothCut&	   cut = *slot.cuts[level];
						const ClothSide&   cloth = cut.sides[static_cast<size_t>(side)];
						std::vector<float> covered(cloth.shapes.size(), 0.0F);
						for (const ClothPiece& piece : cloth.pieces) {
							covered[piece.shape] += areaOf(piece.ring);
							for (size_t corner = 0; corner < piece.ring.size(); ++corner) {
								const glm::vec2 at = piece.ring[corner];
								const glm::vec2 before = at - piece.ring[(corner + piece.ring.size() - 1) % piece.ring.size()];
								const glm::vec2 after = piece.ring[(corner + 1) % piece.ring.size()] - at;
								EXPECT_GE(before.x * after.y - before.y * after.x, -2.0e-3F * std::sqrt((before.x * before.x + before.y * before.y) * (after.x * after.x + after.y * after.y))) << where;
								EXPECT_TRUE(
									at.x >= cut.grid.columns[piece.column] - 1.0e-3F && at.x <= cut.grid.columns[piece.column + 1] + 1.0e-3F &&
									at.y >= cut.grid.rows[piece.row] - 1.0e-3F && at.y <= cut.grid.rows[piece.row + 1] + 1.0e-3F
								) << where;
							}
						}
						std::vector<std::string>	  issues;
						const std::vector<DrawnShape> shapes =
							readSlotDrawing({.svg = drawingText(drawing), .file = drawing.file, .slot = slot.slot, .colors = def.colors, .curveTolerance = figure.tessellation.clothCurve[level]}, issues);
						std::vector<float> drawn;
						for (const DrawnShape& shape : shapes) {
							if (!drawnAt(shape.minPixelsPerMeter, figure.detailLevels[level])) {
								continue;
							}
							float area = 0.0F;
							for (size_t corner = 0; corner + 2 < shape.triangles.size(); corner += 3) {
								area += std::abs(areaOf({shape.triangles[corner], shape.triangles[corner + 1], shape.triangles[corner + 2]}));
							}
							drawn.push_back(area);
						}
						ASSERT_EQ(drawn.size(), covered.size()) << where;
						for (size_t shape = 0; shape < drawn.size(); ++shape) {
							// A head's drawing is cut off at its circle.
							if (slot.slot == GarmentSlot::Head) {
								EXPECT_LE(covered[shape], drawn[shape] * 1.001F) << where;
							} else {
								EXPECT_NEAR(covered[shape], drawn[shape], 0.002F * drawn[shape] + 0.05F) << where << ", shape " << shape;
							}
						}
					}
				}
			}
		}
	}
}

TEST_F(GarmentCutTest, ACellIsFullWhenOneShapeFillsIt) {
	// The shirt ends at 178, inside the row from 165 to 235.
	const ClothCut&	 cut = *slotOf("TuxedoShirt", GarmentSlot::Body).cuts[levelOf(24.0F)];
	const ClothSide& back = cut.sides[1];
	ASSERT_EQ(cut.grid.rows, (std::vector<float>{0.0F, 50.0F, 105.0F, 165.0F, 235.0F, 260.0F}));
	ASSERT_EQ(cut.grid.columnCount(), 4U);
	for (size_t row = 0; row < cut.grid.rowCount(); ++row) {
		for (size_t column = 0; column < cut.grid.columnCount(); ++column) {
			EXPECT_EQ(back.full[cut.grid.cell(row, column)] != 0, row < 3) << row << ", " << column;
		}
	}
	// A plain cloth is one square a cell.
	EXPECT_EQ(back.pieces.size(), 16U);
	EXPECT_TRUE(std::ranges::all_of(back.pieces, [](const ClothPiece& piece) { return piece.ring.size() == 4; }));
	// An open jacket fills no cell at its opening.
	const ClothSide& jacket = slotOf("TuxedoJacket", GarmentSlot::Body).cuts[levelOf(24.0F)]->sides[0];
	EXPECT_EQ(jacket.full[cut.grid.cell(1, 0)], 1);
	EXPECT_EQ(jacket.full[cut.grid.cell(1, 1)], 0);
	EXPECT_EQ(jacket.full[cut.grid.cell(1, 2)], 0);
}

TEST_F(GarmentCutTest, ALevelHoldsWhatItsLodsDraw) {
	const auto shapesAt = [&](float density) { return slotOf("TuxedoJacket", GarmentSlot::Body).cuts[levelOf(density)]->sides[0].shapes; };
	EXPECT_EQ(shapesAt(4.0F).size(), 4U);
	EXPECT_EQ(shapesAt(24.0F).size(), 4U);
	EXPECT_EQ(shapesAt(48.0F).size(), 9U) << "the handkerchief and the buttons";
	EXPECT_TRUE(shapesAt(24.0F)[0].big && shapesAt(24.0F)[1].big);
	EXPECT_FALSE(shapesAt(24.0F)[2].big) << "a lapel is a mark";
}

TEST_F(GarmentCutTest, APlainBackIsTheFrontSeenFromBehindInMain) {
	GarmentDef coat = *human->garments.at("OpenCoat");
	const auto legs = std::ranges::find(coat.slots, GarmentSlot::Legs, &GarmentSlotDef::slot);
	legs->drawings[1].reset();
	legs->plainBack = true;
	std::vector<DrawingIssue>				issues;
	const std::shared_ptr<const GarmentDef> plain = cutGarment(coat, *human->figure, issues);
	const ClothCut&							cut = *plain->slots[static_cast<size_t>(legs - coat.slots.begin())].cuts[levelOf(24.0F)];
	ASSERT_EQ(cut.sides[1].shapes.size(), cut.sides[0].shapes.size());
	float front = 0.0F;
	float back = 0.0F;
	for (const ClothPiece& piece : cut.sides[0].pieces) {
		front += areaOf(piece.ring);
	}
	for (const ClothPiece& piece : cut.sides[1].pieces) {
		back += areaOf(piece.ring);
		EXPECT_EQ(cut.sides[1].shapes[piece.shape].color.garmentColor, 0U);
	}
	EXPECT_NEAR(front, back, 1.0F);
}

TEST_F(GarmentCutTest, AMirroredSlotIsItsSourcesCloth) {
	EXPECT_EQ(slotOf("TuxedoJacket", GarmentSlot::RightArm).cuts, slotOf("TuxedoJacket", GarmentSlot::LeftArm).cuts);
	EXPECT_FLOAT_EQ(slotOf("TuxedoJacket", GarmentSlot::RightArm).looseEnd, 0.030F);
}

namespace {

	std::vector<DrawnShape> shapesOf(GarmentSlot slot, const std::string& shapes) {
		const glm::vec2			 size = slotSize(slot);
		std::vector<std::string> issues;
		std::vector<DrawnShape>	 drawn = readSlotDrawing(
			 {.svg = drawingText({"drawing.svg", std::to_string(static_cast<int>(size.x)) + " " + std::to_string(static_cast<int>(size.y)), shapes}),
			  .file = "drawing.svg",
			  .slot = slot,
			  .colors = {},
			  .curveTolerance = kFinestClothCurve},
			 issues
		 );
		for (const std::string& issue : issues) {
			ADD_FAILURE() << issue;
		}
		return drawn;
	}

	bool reaches(const std::vector<ClothLine>& lines, glm::vec2 at) {
		return std::ranges::any_of(lines, [&](const ClothLine& line) {
			return std::ranges::any_of(line.points, [&](const ClothLine::Point& point) { return std::abs(point.at.x - at.x) + std::abs(point.at.y - at.y) < 1.0e-2F; });
		});
	}

	std::string rectangle(float left, float top, float right, float bottom) {
		return "<path fill=\"#112233\" d=\"M" + std::to_string(left) + "," + std::to_string(top) + " H" + std::to_string(right) + " V" + std::to_string(bottom) + " H" +
			   std::to_string(left) + " Z\"/>";
	}

} // namespace

TEST_F(GarmentCutTest, AnEdgeKeepsItsCornersOnTheGridsLines) {
	const ClothGrid grid = slotGrid(GarmentSlot::Body, 8, 2);
	for (const float right : {75.0F, 80.0F}) {
		for (const float bottom : {200.0F, 206.0F, 235.0F}) {
			const ClothSide side = cutSide(shapesOf(GarmentSlot::Body, rectangle(0.0F, 0.0F, right, bottom)), {}, GarmentSlot::Body, grid, 48.0F);
			EXPECT_TRUE(reaches(side.lines, {right, bottom})) << right << ", " << bottom;
			EXPECT_TRUE(reaches(side.lines, {right, 0.0F})) << right << ", " << bottom;
		}
	}
}

TEST_F(GarmentCutTest, AnEdgeOnAGridLineIsInTheClothsOwnRow) {
	for (const auto& [slot, top, bottom] : {std::tuple{GarmentSlot::LeftLeg, 180.0F, 330.0F}, std::tuple{GarmentSlot::LeftArm, 140.0F, 240.0F}}) {
		const ClothGrid grid = slotGrid(slot, 8, 2);
		const std::vector<DrawnShape> shapes = shapesOf(slot, rectangle(0.0F, top, 100.0F, bottom));
		const ClothSide				  side = cutSide(shapes, shapes, slot, grid, 48.0F);
		bool			found = false;
		for (const ClothLine& line : side.lines) {
			for (size_t index = 0; index + 1 < line.points.size(); ++index) {
				if (line.points[index].at.y == top && line.points[index + 1].at.y == top) {
					found = true;
					EXPECT_EQ(grid.rows[line.points[index].row], top) << slotName(slot);
				}
			}
		}
		EXPECT_TRUE(found) << slotName(slot);
	}
}

// An edge at the open end of a slot is a hem, bled past the template or not; one down the seam is none only where the
// other side's cloth goes on from it.
TEST_F(GarmentCutTest, OnlyWhatGoesOnHasNoEdge) {
	const ClothGrid grid = slotGrid(GarmentSlot::LeftArm, 8, 2);
	const auto		lengthAt = [](const ClothSide& side, auto at) {
		 float length = 0.0F;
		 for (const ClothLine& line : side.lines) {
			 for (size_t index = 0; index + 1 < line.points.size(); ++index) {
				 const glm::vec2 from = line.points[index].at;
				 const glm::vec2 to = line.points[index + 1].at;
				 if (at(from) && at(to)) {
					 length += std::abs(to.x - from.x) + std::abs(to.y - from.y);
				 }
			 }
		 }
		 return length;
	};
	const auto atHem = [](glm::vec2 point) { return std::abs(point.y - 240.0F) < 1.0e-2F; };
	const auto atSeams = [](glm::vec2 point) { return std::abs(point.x) < 1.0e-2F || std::abs(point.x - 100.0F) < 1.0e-2F; };
	const std::vector<DrawnShape> whole = shapesOf(GarmentSlot::LeftArm, rectangle(0.0F, 0.0F, 100.0F, 240.0F));
	const std::vector<DrawnShape> bled = shapesOf(GarmentSlot::LeftArm, rectangle(-8.0F, -8.0F, 108.0F, 248.0F));
	const std::vector<DrawnShape> halves = shapesOf(GarmentSlot::LeftArm, rectangle(-8.0F, -8.0F, 50.0F, 248.0F) + rectangle(50.0F, -8.0F, 108.0F, 248.0F));
	for (const std::vector<DrawnShape>& shapes : {whole, bled, halves}) {
		const ClothSide side = cutSide(shapes, shapes, GarmentSlot::LeftArm, grid, 48.0F);
		EXPECT_NEAR(lengthAt(side, atHem), 100.0F, 0.1F);
		EXPECT_NEAR(lengthAt(side, atSeams), 0.0F, 0.1F);
		EXPECT_NEAR(lengthAt(cutSide(shapes, {}, GarmentSlot::LeftArm, grid, 48.0F), atSeams), 480.0F, 0.1F) << "nothing behind it";
	}
	// The front goes on 60 below the back, at both seams.
	const std::vector<DrawnShape> shorter = shapesOf(GarmentSlot::LeftArm, rectangle(0.0F, 0.0F, 100.0F, 180.0F));
	EXPECT_NEAR(lengthAt(cutSide(whole, shorter, GarmentSlot::LeftArm, grid, 48.0F), atSeams), 120.0F, 16.0F) << "to a step of the look along each";
	EXPECT_NEAR(lengthAt(cutSide(shorter, whole, GarmentSlot::LeftArm, grid, 48.0F), atSeams), 0.0F, 0.1F);
}

TEST_F(GarmentCutTest, ADrawingInTooManyPiecesIsSaidOnceAndLeftOff) {
	std::string checks;
	for (int row = 0; row < 26; ++row) {
		for (int column = 0; column < 20; ++column) {
			checks += rectangle(static_cast<float>(column * 10), static_cast<float>(row * 10), static_cast<float>(column * 10 + 7), static_cast<float>(row * 10 + 7));
		}
	}
	GarmentDef garment;
	garment.slots.push_back({.slot = GarmentSlot::Body, .drawings = {}, .cuts = {}});
	garment.slots.front().drawings[0] = SlotDrawing{.file = "body-front.svg", .svg = drawingText({"body-front.svg", kBodySize, checks})};
	std::vector<DrawingIssue> issues;
	EXPECT_TRUE(cutGarment(garment, *human->figure, issues)->slots.front().cuts.empty());
	ASSERT_EQ(issues.size(), 1U);
	EXPECT_EQ(issues.front().file, "body-front.svg");
	EXPECT_NE(issues.front().message.find("at most 2000"), std::string::npos) << issues.front().message;

	// A head's drawing has fewer: about 1,900 corners are too many on a head and not on a body.
	std::string spots;
	for (int row = 0; row < 13; ++row) {
		for (int column = 0; column < 13; ++column) {
			const float x = 15.4F * static_cast<float>(column) + 3.8F;
			const float y = 15.4F * static_cast<float>(row) + 3.8F;
			spots += rectangle(x, y, x + 7.7F, y + 7.7F);
		}
	}
	garment.slots.front().drawings[0] = SlotDrawing{.file = "body-front.svg", .svg = drawingText({"body-front.svg", kBodySize, spots})};
	issues.clear();
	(void)cutGarment(garment, *human->figure, issues);
	EXPECT_TRUE(issues.empty());
	garment.slots.front() = {.slot = GarmentSlot::Head, .drawings = {}, .cuts = {}};
	garment.slots.front().drawings[0] = SlotDrawing{.file = "head-front.svg", .svg = drawingText({"head-front.svg", kHeadSize, spots})};
	EXPECT_TRUE(cutGarment(garment, *human->figure, issues)->slots.front().cuts.empty());
	ASSERT_EQ(issues.size(), 1U);
	EXPECT_NE(issues.front().message.find("at most 1400"), std::string::npos) << issues.front().message;
}

TEST_F(GarmentCutTest, CuttingAgainGivesTheSameCloth) {
	std::unordered_map<std::string, AssetDefinition> definitions;
	definitions["Human"].figure = human->figure;
	definitions["TuxedoJacket"].garment = human->garments.at("TuxedoJacket");
	ValidationReport report;
	cutGarments(definitions, report);
	const GarmentDef& again = *definitions["TuxedoJacket"].garment;
	EXPECT_TRUE(report.issues.empty());
	for (size_t slot = 0; slot < again.slots.size(); ++slot) {
		const GarmentSlotDef& before = human->garments.at("TuxedoJacket")->slots[slot];
		ASSERT_EQ(again.slots[slot].cuts.size(), before.cuts.size());
		for (size_t level = 0; level < before.cuts.size(); ++level) {
			EXPECT_EQ(cornersOf(again.slots[slot].cuts[level]->sides[0]), cornersOf(before.cuts[level]->sides[0]));
		}
	}
}
