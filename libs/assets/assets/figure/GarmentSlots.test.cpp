// Where a slot's template lies on a posed body (garment-slots.md, section 2).

#include "assets/figure/GarmentSlots.h"

#include "assets/figure/Figure.test.h"
#include "assets/figure/FigurePose.h"

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <optional>
#include <vector>

using namespace assets;

namespace {

	constexpr std::array<GarmentSlot, 9> kOnBones = {
		GarmentSlot::Body,	  GarmentSlot::LeftArm,	 GarmentSlot::RightArm, GarmentSlot::LeftHand, GarmentSlot::RightHand,
		GarmentSlot::LeftLeg, GarmentSlot::RightLeg, GarmentSlot::LeftFoot, GarmentSlot::RightFoot,
	};

	class GarmentSlotsTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() { human = new HumanFigure(loadHumanFigure()); }
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override {
			ASSERT_NE(human->figure, nullptr);
			const FigureDef& figure = *human->figure;
			const ClipDef&	 clip = *figure.clip("walk");
			pose = poseFigure(figure, human->body, clip, evaluateClip(figure, clip, 0.2F, human->body.girth), {}, 0.7F);
			spans = figurePartSpans(figure.skeleton, pose);
		}

		/// The lofts of a slot's bones, with every key.
		[[nodiscard]] std::vector<LoftSpec> specsOf(const SlotBones& bones) const {
			std::vector<LoftSpec> specs;
			for (size_t bone = 0; bone < bones.boneCount; ++bone) {
				const size_t		  part = bones.spine ? 0 : human->figure->skeleton.limbPart(bones.limb, bones.side, bones.firstBone + bone);
				const FigurePartSpan& span = spans[part];
				LoftSpec&			  spec = specs.emplace_back(makeLoftSpec(span.start, span.end, pose.across, pose.front, span.trunk));
				spec.keys = human->body.sections[span.bone];
			}
			return specs;
		}

		/// A ring's middle: half-way between the wearer's left and right.
		[[nodiscard]] static glm::vec3 middleOf(SlotSurface& surface, float y) { return (surface.point(1.0F, y) + surface.point(3.0F, y)) / 2.0F; }

		static HumanFigure*			human;
		FigurePose					pose;
		std::vector<FigurePartSpan> spans;
	};

	HumanFigure* GarmentSlotsTest::human = nullptr;

} // namespace

TEST_F(GarmentSlotsTest, EachMarkIsAtItsJointOrKey) {
	const SlotBones	   torso = *slotBones(GarmentSlot::Body, human->figure->skeleton, human->body);
	const auto		   torsoSpecs = specsOf(torso);
	SlotSurface		   body(GarmentSlot::Body, torso, torsoSpecs, {});
	const std::array<float, kBodySlotKeys> marks = {0.0F, 50.0F, 105.0F, 165.0F, 235.0F, 260.0F};
	const std::span<const SectionKey>	   keys = torsoSpecs[0].keys;
	ASSERT_EQ(keys.size(), kBodySlotKeys);
	for (size_t mark = 0; mark < marks.size(); ++mark) {
		const SectionKey& key = keys[keys.size() - 1 - mark];
		const glm::vec3	  want = torsoSpecs[0].start + torsoSpecs[0].along * (key.at * torsoSpecs[0].length) + torsoSpecs[0].front * key.forward;
		EXPECT_LT(glm::distance(middleOf(body, marks[mark]), want), 1.0e-4F) << marks[mark];
	}

	const auto check = [&](GarmentSlot slot, float y, size_t bone, float fraction) {
		const SlotBones bones = *slotBones(slot, human->figure->skeleton, human->body);
		const auto		specs = specsOf(bones);
		SlotSurface		surface(slot, bones, specs, {.start = 0.01F, .end = 0.02F});
		const glm::vec3 want = specs[bone].start + specs[bone].along * (fraction * specs[bone].length) + specs[bone].front * sectionAt(specs[bone].keys, fraction).forward;
		EXPECT_LT(glm::distance(middleOf(surface, y), want), 1.0e-4F) << slotName(slot) << " at " << y;
	};
	check(GarmentSlot::LeftArm, 30.0F, 0, 0.0F);
	check(GarmentSlot::LeftArm, 85.0F, 0, 0.5F);
	check(GarmentSlot::RightArm, 240.0F, 1, 1.0F);
	check(GarmentSlot::RightLeg, 30.0F, 0, 0.0F);
	check(GarmentSlot::LeftLeg, 330.0F, 1, 1.0F);
	check(GarmentSlot::RightHand, 0.0F, 0, 0.0F);
	check(GarmentSlot::LeftHand, 100.0F, 0, 1.0F);
	check(GarmentSlot::LeftFoot, 40.0F, 0, 0.0F);
	check(GarmentSlot::RightFoot, 140.0F, 0, 1.0F);
	EXPECT_FALSE(slotBones(GarmentSlot::Head, human->figure->skeleton, human->body).has_value());
	EXPECT_FALSE(slotBones(GarmentSlot::Legs, human->figure->skeleton, human->body).has_value());
}

// An elbow bends as one tube: its ring is the mean of the two bones' there, and there is no step going into the bend.
TEST_F(GarmentSlotsTest, AnElbowAndAKneeBendWithoutAStep) {
	for (const auto& [slot, joint] : {std::pair{GarmentSlot::LeftArm, 140.0F}, std::pair{GarmentSlot::RightLeg, 180.0F}}) {
		const SlotBones bones = *slotBones(slot, human->figure->skeleton, human->body);
		const auto		specs = specsOf(bones);
		SlotSurface		surface(slot, bones, specs, {.start = 0.02F, .end = 0.02F});
		for (const float around : {0.0F, 0.6F, 1.0F, 2.3F, 3.9F}) {
			for (const float edge : {joint - 14.0F, joint + 14.0F}) {
				EXPECT_LT(glm::distance(surface.point(around, edge - 0.01F), surface.point(around, edge + 0.01F)), 1.0e-3F) << slotName(slot) << " at " << edge;
			}
		}
		const glm::vec3 first = specs[0].start + specs[0].along * specs[0].length + specs[0].front * specs[0].keys.back().forward;
		const glm::vec3 second = specs[1].start + specs[1].front * specs[1].keys.front().forward;
		EXPECT_LT(glm::distance(middleOf(surface, joint), (first + second) / 2.0F), 1.0e-3F) << slotName(slot);
	}
}

TEST_F(GarmentSlotsTest, TheFrontAndTheBackMeetAtBothSeams) {
	for (const GarmentSlot slot : kOnBones) {
		const SlotBones bones = *slotBones(slot, human->figure->skeleton, human->body);
		SlotSurface		surface(slot, bones, specsOf(bones), {.start = 0.01F, .end = 0.03F});
		const glm::vec2 size = slotSize(slot);
		for (const bool mirrored : {false, true}) {
			for (const float share : {0.0F, 0.1F, 0.5F, 0.9F, 1.0F}) {
				const float y = share * size.y;
				EXPECT_EQ(surface.point(aroundBody(slot, SlotSide::Front, size.x, mirrored), y), surface.point(aroundBody(slot, SlotSide::Back, 0.0F, mirrored), y));
				EXPECT_EQ(surface.point(aroundBody(slot, SlotSide::Front, 0.0F, mirrored), y), surface.point(aroundBody(slot, SlotSide::Back, size.x, mirrored), y));
			}
		}
	}
}

// Hanging cloth leaves the body at the waist, is on its loft's rings at their marks, and goes on straight below the hem.
TEST_F(GarmentSlotsTest, HangingClothRunsFromTheWaistThroughItsRings) {
	const std::vector<SectionKey> keys = {{.at = 0.0F, .width = 0.2F, .depth = 0.15F}, {.at = 0.5F, .width = 0.22F, .depth = 0.2F}, {.at = 1.0F, .width = 0.3F, .depth = 0.25F}};
	LoftSpec spec = makeLoftSpec({0.0F, 0.0F, 1.0F}, {0.0F, 0.0F, 0.2F}, {1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, false);
	spec.keys = keys;
	const ClothRing waist({0.0F, 0.0F, 0.9F}, spec.across, spec.front, {0.15F, 0.1F}, spec.exponent);
	HangSurface		joined(spec, {0.0F, 150.0F, 240.0F}, waist);
	HangSurface		loose(spec, {0.0F, 150.0F, 240.0F}, std::nullopt);
	const auto		near = [](glm::vec3 point, glm::vec3 wanted) { EXPECT_LT(glm::distance(point, wanted), 1.0e-4F) << point.x << ", " << point.y << ", " << point.z; };
	near(joined.point(1.0F, 0.0F), waist.point(1.0F));
	near(loose.point(1.0F, 0.0F), {0.2F, 0.0F, 1.0F});
	for (HangSurface* surface : {&joined, &loose}) {
		near(surface->point(1.0F, 150.0F), {0.22F, 0.0F, 0.6F});
		near(surface->point(1.0F, 240.0F), {0.3F, 0.0F, 0.2F});
		near(surface->point(3.0F, 285.0F), {-0.3F, 0.0F, 0.0F});
	}
	// From the waist to the knee it comes down evenly, and is wider all the way.
	for (float y = 15.0F; y <= 150.0F; y += 15.0F) {
		EXPECT_NEAR(joined.point(1.0F, y).z, 0.9F - 0.3F * y / 150.0F, 1.0e-4F) << y;
		EXPECT_GT(joined.point(1.0F, y).x, joined.point(1.0F, y - 15.0F).x) << y;
	}
}

TEST_F(GarmentSlotsTest, AMirroredPointIsTheMirrorImage) {
	const auto specsAt = [&](float side) {
		const std::array<glm::vec3, 3> joints = {glm::vec3{side * 0.2F, 0.0F, 1.4F}, glm::vec3{side * 0.3F, -0.1F, 1.1F}, glm::vec3{side * 0.25F, 0.2F, 1.0F}};
		std::vector<LoftSpec>		   specs;
		for (size_t bone = 0; bone < 2; ++bone) {
			LoftSpec& spec = specs.emplace_back(makeLoftSpec(joints[bone], joints[bone + 1], {1.0F, 0.0F, 0.0F}, {0.0F, 1.0F, 0.0F}, false));
			spec.keys = human->body.sections[SkeletonDef::limbBone(1, bone)];
		}
		return specs;
	};
	SlotSurface		   left(GarmentSlot::LeftArm, *slotBones(GarmentSlot::LeftArm, human->figure->skeleton, human->body), specsAt(1.0F), {.start = 0.01F, .end = 0.02F});
	SlotSurface		   right(GarmentSlot::RightArm, *slotBones(GarmentSlot::RightArm, human->figure->skeleton, human->body), specsAt(-1.0F), {.start = 0.01F, .end = 0.02F});
	for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
		for (const float x : {0.0F, 20.0F, 50.0F, 77.0F, 100.0F}) {
			for (const float y : {5.0F, 30.0F, 100.0F, 140.0F, 230.0F}) {
				const glm::vec3 drawn = left.point(aroundBody(GarmentSlot::LeftArm, side, x, false), y);
				const glm::vec3 mirrored = right.point(aroundBody(GarmentSlot::RightArm, side, x, true), y);
				EXPECT_LT(glm::distance(mirrored, glm::vec3{-drawn.x, drawn.y, drawn.z}), 1.0e-5F) << x << ", " << y;
			}
		}
	}
}
