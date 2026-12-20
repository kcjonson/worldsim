// A figure's pose: the reach rule, the face cheats' strength, the lying pose, and the walk's planted foot.

#include "assets/figure/FigurePose.h"

#include "assets/figure/Figure.test.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

using namespace assets;

namespace {

	class FigurePoseTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() { human = new HumanFigure(loadHumanFigure()); }
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override { ASSERT_NE(human->figure, nullptr); }

		[[nodiscard]] static FigurePose pose(const char* clipName, float phase, float turnDegrees, const FigurePins& pins = {}) {
			const ClipDef& clip = *human->figure->clip(clipName);
			return poseFigure(
				*human->figure, human->body, clip, evaluateClip(*human->figure, clip, phase, human->body.girth), pins,
				turnDegrees * std::numbers::pi_v<float> / 180.0F
			);
		}

		static HumanFigure* human;
	};

	HumanFigure* FigurePoseTest::human = nullptr;

	const size_t kLeg = 0;
	const size_t kArm = 1;

} // namespace

TEST_F(FigurePoseTest, AlternateDrivesTheRightSideHalfACycleLater) {
	const ClipDef&		 walk = *human->figure->clip("walk");
	const FigureChannels early = evaluateClip(*human->figure, walk, 0.1F, 0.3F);
	const FigureChannels late = evaluateClip(*human->figure, walk, 0.6F, 0.3F);
	EXPECT_NEAR(early.limbs[kLeg][kLeftSide].swing, late.limbs[kLeg][kRightSide].swing, 1.0e-3F);
	EXPECT_NEAR(early.limbs[kLeg][kRightSide].bend, late.limbs[kLeg][kLeftSide].bend, 1.0e-3F);
	// perGirth: the stand clip holds the arms out 9 degrees and 9 more a unit of girth.
	EXPECT_NEAR(evaluateClip(*human->figure, *human->figure->clip("stand"), 0.0F, 0.5F).limbs[kArm][kLeftSide].out, 13.5F, 1.0e-4F);
}

TEST_F(FigurePoseTest, ReachRuleKeepsHeightsAndShortensGroundDistances) {
	const FigurePose walking = pose("walk", 0.25F, 30.0F);
	const auto		 check = [&](size_t joint, size_t parent, float share) {
		  const glm::vec3 honest = walking.honest[joint] - walking.honest[parent];
		  const glm::vec3 drawn = walking.joints[joint] - walking.joints[parent];
		  EXPECT_NEAR(drawn.z, honest.z, 1.0e-5F);
		  EXPECT_NEAR(drawn.x, honest.x * share, 1.0e-5F);
		  EXPECT_NEAR(drawn.y, honest.y * share, 1.0e-5F);
	};
	check(kSpineTopJoint, kRootJoint, 0.8F);
	check(kHeadJoint, kSpineTopJoint, 0.8F);
	for (const size_t side : {kLeftSide, kRightSide}) {
		check(limbJoint(kLeg, side, 0), kRootJoint, 1.0F);
		check(limbJoint(kLeg, side, 1), limbJoint(kLeg, side, 0), 0.8F);
		check(limbJoint(kLeg, side, 2), limbJoint(kLeg, side, 1), 0.8F);
		check(limbJoint(kLeg, side, 3), limbJoint(kLeg, side, 2), 1.0F);
		check(limbJoint(kArm, side, 0), kSpineTopJoint, 1.0F);
		check(limbJoint(kArm, side, 3), limbJoint(kArm, side, 2), 0.8F);
	}
	// Every joint keeps its true height, so the lower foot still stands a foot's clearance over the ground.
	float lowest = 1.0F;
	for (size_t joint = 0; joint < walking.joints.size(); ++joint) {
		EXPECT_NEAR(walking.joints[joint].z, walking.honest[joint].z, 1.0e-5F);
		lowest = std::min(lowest, walking.joints[joint].z);
	}
	EXPECT_NEAR(lowest, human->figure->skeleton.footClearance, 1.0e-4F);
}

TEST_F(FigurePoseTest, LyingFigureIsTrueAndPlacedByItsHead) {
	const FigurePose lying = pose("sleep", 0.0F, 65.0F, {.restTop = 0.3F});
	for (size_t joint = 0; joint < lying.joints.size(); ++joint) {
		EXPECT_NEAR(glm::distance(lying.joints[joint], lying.honest[joint]), 0.0F, 1.0e-5F);
	}
	EXPECT_NEAR(lying.rootHeight, 0.3F + human->body.value("backDepth") + 0.012F, 1.0e-5F);
	// The head's centre is over the origin, give or take the nod the clip gives it.
	EXPECT_LT(std::hypot(lying.joints[kHeadJoint].x, lying.joints[kHeadJoint].y), 0.08F);
	EXPECT_NEAR(lying.strength, 0.0F, 1.0e-3F);
	EXPECT_NEAR(lying.away, 0.0F, 1.0e-3F);
}

TEST_F(FigurePoseTest, FaceCheatsAreFullFacingAndGoneFromBehind) {
	const FigurePose facing = pose("stand", 0.0F, 0.0F);
	EXPECT_GT(facing.strength, 0.99F);
	EXPECT_NEAR(facing.away, 0.0F, 1.0e-3F);
	const FigurePose behind = pose("stand", 0.0F, 180.0F);
	EXPECT_NEAR(behind.strength, 0.0F, 1.0e-3F);
	EXPECT_GT(behind.away, 0.99F);
}

TEST_F(FigurePoseTest, PinnedHandsRestOnTheSurface) {
	const FigurePose working = pose("workAtSurface", 0.0F, 40.0F, {.handSurface = 0.9F});
	for (const size_t side : {kLeftSide, kRightSide}) {
		// The wrist and hand are put back where they truly are; the reach counts 0.6 of the hand, so the hand's end
		// passes the target by the rest of it.
		EXPECT_NEAR(glm::distance(working.joints[limbJoint(kArm, side, 3)], working.honest[limbJoint(kArm, side, 3)]), 0.0F, 1.0e-6F);
		EXPECT_NEAR(working.joints[limbJoint(kArm, side, 3)].z, 0.93F, 0.06F);
	}
}

// The walk's stride is matched to the ground: over the frames a foot is planted its toe moves back at one speed, and
// the clip's stride is that speed over a cycle, so the game moving him that far a cycle leaves the foot where it is.
TEST_F(FigurePoseTest, WalkKeepsAPlantedFootStill) {
	const int				frames = 64;
	std::vector<FigurePose> cycle;
	for (int frame = 0; frame < frames; ++frame) {
		cycle.push_back(pose("walk", static_cast<float>(frame) / static_cast<float>(frames), 0.0F));
	}
	const auto contact = [&](int frame, size_t side) {
		return std::min(cycle[frame].joints[limbJoint(kLeg, side, 2)].z, cycle[frame].joints[limbJoint(kLeg, side, 3)].z);
	};
	const auto		 planted = [&](int frame) { return contact(frame, kLeftSide) <= contact(frame, kRightSide); };
	std::vector<int> stance;
	for (int start = 0; start < frames; ++start) {
		if (!planted(start) || planted((start + frames - 1) % frames)) {
			continue;
		}
		std::vector<int> run;
		for (int step = 0; step < frames && planted((start + step) % frames); ++step) {
			run.push_back((start + step) % frames);
		}
		if (run.size() > stance.size()) {
			stance = run;
		}
	}
	ASSERT_GT(stance.size(), 8U);

	// The least-squares speed of the planted toe, in metres a cycle, toward the figure's back.
	const auto	toe = [&](int frame) { return cycle[frame].joints[limbJoint(kLeg, kLeftSide, 3)].y; };
	const float count = static_cast<float>(stance.size());
	float		meanToe = 0.0F;
	for (const int frame : stance) {
		meanToe += toe(frame) / count;
	}
	float top = 0.0F;
	float bottom = 0.0F;
	for (size_t step = 0; step < stance.size(); ++step) {
		const float offset = static_cast<float>(step) - (count - 1.0F) / 2.0F;
		top += offset * (toe(stance[step]) - meanToe);
		bottom += offset * offset;
	}
	const float stride = -top / bottom * static_cast<float>(frames);
	float		low = 1.0F;
	float		high = -1.0F;
	for (size_t step = 0; step < stance.size(); ++step) {
		const float drift = toe(stance[step]) + stride * static_cast<float>(step) / static_cast<float>(frames);
		low = std::min(low, drift);
		high = std::max(high, drift);
	}
	float shortest = 1.0F;
	float longest = 0.0F;
	for (const FigurePose& frame : cycle) {
		const float shin = glm::distance(frame.joints[limbJoint(kLeg, kLeftSide, 1)], frame.joints[limbJoint(kLeg, kLeftSide, 2)]);
		shortest = std::min(shortest, shin);
		longest = std::max(longest, shin);
	}
	const float legLength = human->body.value("thigh") + human->body.value("shin");
	const float written = human->figure->clip("walk")->stride * legLength;
	std::printf(
		"walk: stride %.3f m measured, %.3f m written (%.3f leg lengths of %.4f m), %.2f cycles a second at 2 m/s, planted %.0f%% of the cycle, "
		"planted-toe drift %.4f m, drawn shin %.4f to %.4f m (true %.4f)\n",
		static_cast<double>(stride), static_cast<double>(written), static_cast<double>(stride / legLength), static_cast<double>(legLength),
		static_cast<double>(2.0F / written), static_cast<double>(100.0F * count / static_cast<float>(frames)), static_cast<double>(high - low),
		static_cast<double>(shortest), static_cast<double>(longest), static_cast<double>(human->body.value("shin"))
	);
	EXPECT_NEAR(written, stride, 0.02F * stride);
	EXPECT_NEAR(2.0F / written, 2.0F, 0.15F) << "the legs cycle about twice a second at the human's 2 m/s";
	EXPECT_LT(high - low, 0.03F);
	// Drawn bones change length under the reach rule; the shin stays within a fifth of its true length.
	EXPECT_GT(shortest, 0.8F * human->body.value("shin"));
	EXPECT_LE(longest, human->body.value("shin") + 1.0e-5F);
}
