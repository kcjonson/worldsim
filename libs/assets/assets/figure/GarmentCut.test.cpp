// A garment's drawings cut into pieces, level by level (garment-slots.md, section 3).

#include "assets/figure/GarmentCut.h"

#include "assets/figure/GarmentDrawings.test.h"
#include "assets/figure/GarmentSlots.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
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
				ADD_FAILURE() << issue.defName << ": " << issue.message;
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
	const ClothCut& cut = *slotOf("OpenCoat", GarmentSlot::Legs).cuts[levelOf(24.0F)];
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
