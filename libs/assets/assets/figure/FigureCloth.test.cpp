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
#include <numbers>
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
			for (const ClothPatch& patch : wrapped.nearSide) {
				nearArea += areaOf(patch.ring);
				for (const glm::vec2 point : patch.ring) {
					widest = std::max(widest, std::abs(point.x));
				}
			}
			for (const ClothPatch& patch : wrapped.farSide) {
				farArea += areaOf(patch.ring);
			}
			const float strip = 0.4F * 0.52F * (1.0F + 16.0F / 260.0F);
			// A coarse grid cuts the drum's round to a few flats.
			const float coarse = cut->grid.columnCount() <= 2 ? 0.35F : cut->grid.columnCount() <= 4 ? 0.08F : 0.03F;
			EXPECT_NEAR(nearArea, strip, strip * coarse) << cut->grid.columnCount() << " columns, turn " << turn;
			EXPECT_NEAR(farArea, strip, strip * coarse) << cut->grid.columnCount() << " columns, turn " << turn;
			EXPECT_LE(widest, 0.2F + 1.0e-4F);
			EXPECT_FALSE(wrapped.hulls.empty());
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
		outfit.push_back(wornGarment(*human->garments.at(name), {.garment = name, .colors = {}}));
	}
	const std::vector<DressedBone> dressed = dressFigure(*human->figure, human->body, outfit, 24.0F, *human->figure->clip("stand"));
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

	// One sleeve is one arm.
	const std::vector<FigureWorn> striped = {wornGarment(*human->garments.at("StripedShirt"), {.garment = "StripedShirt", .colors = {}})};
	const std::vector<DressedBone> bare = dressFigure(*human->figure, human->body, striped, 24.0F, *human->figure->clip("stand"));
	const SlotBones				   left = *slotBones(GarmentSlot::LeftArm, skeleton, human->body);
	EXPECT_EQ(bare[arm.part(skeleton, 0)].cloth.size(), 1U);
	EXPECT_EQ(bare[left.part(skeleton, 0)].cloth.size(), 0U);
	EXPECT_EQ(bare[left.part(skeleton, 0)].wornBetween(0.0F, 1.0F), 0.0F);
}
