// A figure's pose: the reach rule, the face cheats' strength, the lying pose, and the walk's planted foot.

#include "assets/figure/FigurePose.h"

#include "assets/figure/Figure.test.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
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

		[[nodiscard]] static FigurePose pose(const std::string& clipName, float phase, float turnDegrees, const FigurePins& pins = {}) {
			const ClipDef& clip = *human->figure->clip(clipName);
			return poseFigure(
				*human->figure, human->body, clip, evaluateClip(*human->figure, clip, phase, human->body.girth), pins,
				turnDegrees * std::numbers::pi_v<float> / 180.0F
			);
		}

		/// A stride clip's planted foot moves back at one speed, which the clip's written stride is.
		void keepsAPlantedFootStill(const std::string& clipName, size_t side);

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

// Section 5.17: seen at eye level he stands as his joints are, with none of what is done to read from above.
TEST_F(FigurePoseTest, AtEyeLevelTheJointsAreTrueAndTheFaceIsWhereTheHeadPutsIt) {
	const ClipDef& clip = *human->figure->clip("walk");
	const auto	   seen = [&](float steepCheats) {
		return poseFigure(
			*human->figure, human->body, clip, evaluateClip(*human->figure, clip, 0.25F, human->body.girth), {}, 0.0F, steepCheats
		);
	};
	const FigurePose level = seen(0.0F);
	for (size_t joint = 0; joint < level.joints.size(); ++joint) {
		EXPECT_NEAR(glm::distance(level.joints[joint], level.honest[joint]), 0.0F, 1.0e-5F) << joint;
	}
	EXPECT_EQ(level.strength, 0.0F);
	EXPECT_EQ(level.away, 0.0F);
	EXPECT_GT(seen(1.0F).strength, 0.9F);
}

// Whatever the body, the hands are on the surface: a body whose shoulders stand too far over it for its arms leans
// from the hips until they reach, his legs left as they stood, and one that reaches already stands as the clip has him.
TEST_F(FigurePoseTest, EveryBodyLeansUntilItsPinnedHandsReachTheSurface) {
	const ClipDef&	  clip = *human->figure->clip("workAtSurface");
	const FigurePins  pins{.handSurface = 0.85F};
	const BodyRanges& ranges = human->figure->body.ranges;
	const auto		  posedAs = [&](const FigureBody& body) {
		   return poseFigure(*human->figure, body, clip, evaluateClip(*human->figure, clip, 0.0F, body.girth), pins, 0.0F);
	};
	float mostLean = 0.0F;
	for (int corner = 0; corner < 256; ++corner) {
		const auto		 end = [&](int bit, const BodyRange& range) { return (corner >> bit & 1) != 0 ? ranges.most(range) : ranges.least(range); };
		BodyParameters parameters = human->figure->body.base;
		parameters.height = end(0, ranges.height);
		parameters.legs = end(1, ranges.legs);
		parameters.shoulders = end(2, ranges.shoulders);
		parameters.hips = end(3, ranges.hips);
		parameters.girth = end(4, ranges.girth);
		parameters.muscle = end(5, ranges.muscle);
		parameters.chest = end(6, ranges.chest);
		parameters.head = end(7, ranges.head);
		const FigureBody body = resolveBody(*human->figure, parameters);
		const FigurePose working = posedAs(body);
		for (const size_t side : {kLeftSide, kRightSide}) {
			// The reach counts 0.6 of the hand, so that point of it is the one on the surface, 0.03 m over it.
			const glm::vec3 wrist = working.honest[limbJoint(kArm, side, 2)];
			const glm::vec3 resting = wrist + (working.honest[limbJoint(kArm, side, 3)] - wrist) * 0.6F;
			ASSERT_NEAR(resting.z, 0.88F, 0.004F) << "corner " << corner;
			ASSERT_NEAR(resting.y, 0.46F, 0.004F) << "corner " << corner;
		}
		const float lean = glm::degrees(std::atan2(working.up.y, working.up.z));
		mostLean = std::max(mostLean, lean);
		// The feet are where the clip stood them, but for the turn of the hip joints 0.02 m under the hips.
		FigurePins free = pins;
		free.handSurface.reset();
		const FigurePose standing = poseFigure(*human->figure, body, clip, evaluateClip(*human->figure, clip, 0.0F, body.girth), free, 0.0F);
		for (const size_t side : {kLeftSide, kRightSide}) {
			ASSERT_NEAR(glm::distance(working.honest[limbJoint(kLeg, side, 2)], standing.honest[limbJoint(kLeg, side, 2)]), 0.0F, 0.015F) << "corner " << corner;
		}
	}
	EXPECT_GT(mostLean, 10.0F);
	EXPECT_LT(mostLean, 40.0F) << "no body in the ranges is left short at the most a figure leans";
	const FigurePose atAHighTop = pose("workAtSurface", 0.0F, 0.0F, {.handSurface = 1.1F});
	EXPECT_NEAR(glm::degrees(std::atan2(atAHighTop.up.y, atAHighTop.up.z)), 5.0F, 1.0e-3F) << "arms that reach leave the clip's lean";
	// A surface no lean brings within reach is not leaned to.
	for (const float surface : {3.0F, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
		const FigurePose outOfReach = pose("workAtSurface", 0.0F, 0.0F, {.handSurface = surface});
		EXPECT_NEAR(glm::degrees(std::atan2(outOfReach.up.y, outOfReach.up.z)), 5.0F, 1.0e-3F) << "surface " << surface;
	}
}

// Seated, every body in the ranges has his hips a thigh's thickness over the seat and both feet flat on the ground
// under his knees: a short one's thighs slope down to it, and a long-legged one's knees rise.
TEST_F(FigurePoseTest, EveryBodySitsWithHisHipsOnTheSeatAndHisFeetOnTheGround) {
	const ClipDef&	  clip = *human->figure->clip("sit");
	const FigurePins  pins{.restTop = 0.34F};
	const BodyRanges& ranges = human->figure->body.ranges;
	for (int corner = 0; corner < 16; ++corner) {
		const auto	   end = [&](int bit, const BodyRange& range) { return (corner >> bit & 1) != 0 ? ranges.most(range) : ranges.least(range); };
		BodyParameters parameters = human->figure->body.base;
		parameters.height = end(0, ranges.height);
		parameters.legs = end(1, ranges.legs);
		parameters.girth = end(2, ranges.girth);
		parameters.hips = end(3, ranges.hips);
		const FigureBody body = resolveBody(*human->figure, parameters);
		for (const float turn : {0.0F, 2.2F}) {
			const FigurePose sitting = poseFigure(*human->figure, body, clip, evaluateClip(*human->figure, clip, 0.3F, body.girth), pins, turn);
			EXPECT_NEAR(sitting.honest[kRootJoint].z, 0.34F + body.value("thighTop") + 0.03F, 1.0e-4F) << "corner " << corner;
			for (const size_t side : {kLeftSide, kRightSide}) {
				const glm::vec3 knee = sitting.honest[limbJoint(kLeg, side, 1)];
				const glm::vec3 ankle = sitting.honest[limbJoint(kLeg, side, 2)];
				const glm::vec3 toe = sitting.honest[limbJoint(kLeg, side, 3)];
				EXPECT_NEAR(std::min(ankle.z, toe.z), human->figure->skeleton.footClearance, 0.02F) << "corner " << corner;
				EXPECT_LT(glm::distance(glm::vec2{knee}, glm::vec2{ankle}), 0.03F) << "a shin straight down, corner " << corner;
			}
			const float kneesApart = glm::distance(sitting.honest[limbJoint(kLeg, kLeftSide, 1)], sitting.honest[limbJoint(kLeg, kRightSide, 1)]);
			const float hipsApart = glm::distance(sitting.honest[limbJoint(kLeg, kLeftSide, 0)], sitting.honest[limbJoint(kLeg, kRightSide, 0)]);
			EXPECT_LT(kneesApart, hipsApart + 0.08F) << "knees about as far apart as the hips, corner " << corner;
		}
	}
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
	int strides = 0;
	for (const ClipDef& clip : human->figure->clips) {
		if (clip.stride > 0.0F) {
			++strides;
			for (const size_t side : {kLeftSide, kRightSide}) {
				keepsAPlantedFootStill(clip.name, side);
			}
		}
	}
	EXPECT_EQ(strides, 6) << "walk, carry, and the walks of the four moods that have one";
}

// A mood's lean over a clip that walks (a load in the arms) is the trunk's alone: the legs go as the clip has them.
TEST_F(FigurePoseTest, APosturesLeanLeavesAWalkersFeetWhereTheyWere) {
	const FigureDef& figure = *human->figure;
	const ClipDef&	 carry = *figure.clip("carry");
	const float		 girth = human->body.girth;
	for (const PostureDef& posture : figure.postures) {
		for (const float phase : {0.0F, 0.2F, 0.6F}) {
			const FigureChannels channels = evaluateClip(figure, carry, phase, girth);
			const FigurePose	 plain = poseFigure(figure, human->body, carry, channels, {}, 0.0F);
			const FigurePose	 leaning = poseFigure(figure, human->body, carry, layPosture(figure, carry, channels, posture, girth), {}, 0.0F);
			for (const size_t side : {kLeftSide, kRightSide}) {
				const size_t toe = limbJoint(kLeg, side, 3);
				EXPECT_LT(glm::distance(plain.joints[toe], leaning.joints[toe]), 0.008F) << posture.name << " at " << phase;
			}
		}
	}
}

// A limp throws the trunk over the good right leg while it stands and brings it back for the bad one, and the legs are
// where they would be without it.
TEST_F(FigurePoseTest, ALimpLurchesOverTheGoodLegAndTheLegsStayPut) {
	const FigureDef& figure = *human->figure;
	const ClipDef&	 limp = *figure.clip("limp");
	const auto		 neckAside = [&](float phase) {
		  FigureChannels	channels = evaluateClip(figure, limp, phase, human->body.girth);
		  const FigurePose lurching = poseFigure(figure, human->body, limp, channels, {}, 0.0F);
		  channels.sway = 0.0F;
		  const FigurePose upright = poseFigure(figure, human->body, limp, channels, {}, 0.0F);
		  for (const size_t side : {kLeftSide, kRightSide}) {
			  for (const size_t joint : {size_t{0}, size_t{1}, size_t{2}, size_t{3}}) {
				  EXPECT_LT(glm::distance(lurching.joints[limbJoint(kLeg, side, joint)], upright.joints[limbJoint(kLeg, side, joint)]), 1.0e-5F);
			  }
		  }
		  return lurching.joints[kSpineTopJoint].x;
	};
	// Facing the viewer his left is +x.
	EXPECT_LT(neckAside(0.0F), -0.12F) << "over the right leg";
	EXPECT_GT(neckAside(0.5F), 0.0F) << "and back past upright";
}

// Arms under something carried are drawn where they truly are, so the thing rests on them at any turn.
TEST_F(FigurePoseTest, ArmsHoldingAreDrawnAtTheirTrueReach) {
	for (const char* clip : {"carry", "hold"}) {
		const FigurePose holding = pose(clip, 0.3F, 40.0F);
		for (const size_t side : {kLeftSide, kRightSide}) {
			for (const size_t joint : {size_t{2}, size_t{3}}) {
				EXPECT_NEAR(glm::distance(holding.joints[limbJoint(kArm, side, joint)], holding.honest[limbJoint(kArm, side, joint)]), 0.0F, 1.0e-5F) << clip;
			}
			EXPECT_GT(holding.joints[limbJoint(kArm, side, 3)].z, 0.8F) << "the hands are held up before him";
		}
	}
}

void FigurePoseTest::keepsAPlantedFootStill(const std::string& clipName, size_t side) {
	SCOPED_TRACE(clipName + (side == kLeftSide ? ", left foot" : ", right foot"));
	const int				frames = 64;
	std::vector<FigurePose> cycle;
	for (int frame = 0; frame < frames; ++frame) {
		cycle.push_back(pose(clipName, static_cast<float>(frame) / static_cast<float>(frames), 0.0F));
	}
	const auto contact = [&](int frame, size_t foot) {
		return std::min(cycle[frame].joints[limbJoint(kLeg, foot, 2)].z, cycle[frame].joints[limbJoint(kLeg, foot, 3)].z);
	};
	const auto		 planted = [&](int frame) { return contact(frame, side) <= contact(frame, 1 - side); };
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
	const auto	toe = [&](int frame) { return cycle[frame].joints[limbJoint(kLeg, side, 3)].y; };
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
		const float shin = glm::distance(frame.joints[limbJoint(kLeg, side, 1)], frame.joints[limbJoint(kLeg, side, 2)]);
		shortest = std::min(shortest, shin);
		longest = std::max(longest, shin);
	}
	const float legLength = human->body.value("thigh") + human->body.value("shin");
	const float written = human->figure->clip(clipName)->stride * legLength;
	EXPECT_NEAR(written, stride, 0.02F * stride)
		<< "the stride written is " << stride / legLength << " leg lengths of " << legLength << " m as measured, his foot planted "
		<< 100.0F * count / static_cast<float>(frames) << "% of the cycle";
	EXPECT_GT(2.0F / written, 1.85F) << "cycles a second at the human's 2 m/s: fewer and he glides";
	EXPECT_LT(2.0F / written, 2.45F) << "more and he scurries";
	EXPECT_LT(high - low, 0.03F);
	// Drawn bones change length under the reach rule; the shin stays within a fifth of its true length.
	EXPECT_GT(shortest, 0.8F * human->body.value("shin"));
	EXPECT_LE(longest, human->body.value("shin") + 1.0e-5F);
}

// A mood's stance over a clip (section 4.10): standing, every channel the posture drives is the posture's and the
// rest the clip's; over any other clip only the lean, the head, and the shoulders are, so a walker keeps his stride;
// a lying figure takes none of it.
TEST_F(FigurePoseTest, APostureIsLaidOverAClip) {
	const FigureDef&  figure = *human->figure;
	const PostureDef& upset = *figure.posture("upset");
	const float		  girth = human->body.girth;
	// What a posture's drives on one channel come to: for a limb's channel, on that limb and side.
	const auto driven = [&](const PostureDef& posture, FigureChannel channel, size_t limb = 0, size_t side = kLeftSide) {
		float sum = 0.0F;
		for (const ClipDrive& drive : posture.drives) {
			const bool thisSide = drive.side == DriveSide::Both || (drive.side == DriveSide::Left) == (side == kLeftSide);
			if (drive.channel == channel && (!isLimbChannel(channel) || (drive.limb == limb && thisSide))) {
				sum += drive.offset + drive.perGirth * girth;
			}
		}
		return sum;
	};

	const ClipDef&		 stand = *figure.clip("stand");
	const FigureChannels standing = evaluateClip(figure, stand, 0.0F, girth);
	const FigureChannels sulking = layPosture(figure, stand, standing, upset, girth);
	EXPECT_FLOAT_EQ(sulking.lean, driven(upset, FigureChannel::Lean));
	EXPECT_FLOAT_EQ(sulking.headPitch, driven(upset, FigureChannel::HeadPitch));
	EXPECT_FLOAT_EQ(sulking.shoulderDrop, driven(upset, FigureChannel::ShoulderDrop));
	EXPECT_NE(sulking.headPitch, standing.headPitch);
	for (const size_t side : {kLeftSide, kRightSide}) {
		// The posture's value, not the stand's with the posture's added to it.
		EXPECT_FLOAT_EQ(sulking.limbs[kArm][side].bend, driven(upset, FigureChannel::LimbBend, kArm, side));
		EXPECT_FLOAT_EQ(sulking.limbs[kArm][side].out, driven(upset, FigureChannel::LimbOut, kArm, side));
		EXPECT_NE(sulking.limbs[kArm][side].bend, standing.limbs[kArm][side].bend);
		EXPECT_FLOAT_EQ(sulking.limbs[kLeg][side].out, driven(upset, FigureChannel::LimbOut, kLeg, side));
		EXPECT_FLOAT_EQ(sulking.limbs[kLeg][side].swing, standing.limbs[kLeg][side].swing) << "a channel the posture leaves is the clip's";
	}
	// A drive for one side leaves the other side's to the clip.
	const PostureDef&	 easy = *figure.posture("content");
	const FigureChannels content = layPosture(figure, stand, standing, easy, girth);
	EXPECT_FLOAT_EQ(content.limbs[kArm][kLeftSide].swing, standing.limbs[kArm][kLeftSide].swing);
	EXPECT_FLOAT_EQ(content.limbs[kArm][kRightSide].swing, driven(easy, FigureChannel::LimbSwing, kArm, kRightSide));
	EXPECT_NE(content.limbs[kArm][kRightSide].swing, standing.limbs[kArm][kRightSide].swing);
	EXPECT_FLOAT_EQ(content.lean, standing.lean);

	// With a load in his arms the limbs stay the clip's, but for the legs taking back the trunk's lean.
	const ClipDef&		 carry = *figure.clip("carry");
	const FigureChannels carrying = evaluateClip(figure, carry, 0.3F, girth);
	const PostureDef&	 tired = *figure.posture("tired");
	const FigureChannels laden = layPosture(figure, carry, carrying, tired, girth);
	EXPECT_FLOAT_EQ(laden.lean, driven(tired, FigureChannel::Lean));
	EXPECT_FLOAT_EQ(laden.headRoll, driven(tired, FigureChannel::HeadRoll));
	EXPECT_FLOAT_EQ(laden.shoulderForward, driven(tired, FigureChannel::ShoulderForward));
	EXPECT_NE(laden.headRoll, carrying.headRoll);
	for (const size_t limb : {kLeg, kArm}) {
		for (const size_t side : {kLeftSide, kRightSide}) {
			EXPECT_FLOAT_EQ(laden.limbs[limb][side].swing, carrying.limbs[limb][side].swing + (limb == kLeg ? laden.lean - carrying.lean : 0.0F));
			EXPECT_FLOAT_EQ(laden.limbs[limb][side].bend, carrying.limbs[limb][side].bend);
			EXPECT_FLOAT_EQ(laden.limbs[limb][side].out, carrying.limbs[limb][side].out);
		}
	}
	// The posture's own walk is played as it is written.
	const ClipDef&		 trudge = *figure.clip(tired.walk);
	const FigureChannels trudging = evaluateClip(figure, trudge, 0.3F, girth);
	EXPECT_FLOAT_EQ(layPosture(figure, trudge, trudging, tired, girth).headRoll, trudging.headRoll);
	EXPECT_NE(trudging.headRoll, laden.headRoll);

	const ClipDef&		 sleep = *figure.clip("sleep");
	const FigureChannels sleeping = evaluateClip(figure, sleep, 0.0F, girth);
	const FigureChannels still = layPosture(figure, sleep, sleeping, upset, girth);
	EXPECT_FLOAT_EQ(still.lean, sleeping.lean);
	EXPECT_FLOAT_EQ(still.headPitch, sleeping.headPitch);
}

// Whatever his mood, a worker's hands are on the surface and a sitter's hips on the seat with his feet on the ground.
TEST_F(FigurePoseTest, EveryPostureKeepsPinnedHandsAndASeat) {
	const FigureDef& figure = *human->figure;
	ASSERT_EQ(figure.postures.size(), 5U);
	for (const PostureDef& posture : figure.postures) {
		const ClipDef&	 work = *figure.clip("workAtSurface");
		const FigurePose working = poseFigure(
			figure, human->body, work, layPosture(figure, work, evaluateClip(figure, work, 0.0F, human->body.girth), posture, human->body.girth),
			{.handSurface = 0.85F}, 0.0F
		);
		for (const size_t side : {kLeftSide, kRightSide}) {
			const glm::vec3 wrist = working.honest[limbJoint(kArm, side, 2)];
			const glm::vec3 resting = wrist + (working.honest[limbJoint(kArm, side, 3)] - wrist) * 0.6F;
			EXPECT_NEAR(resting.z, 0.88F, 0.004F) << posture.name;
			EXPECT_NEAR(resting.y, 0.46F, 0.004F) << posture.name;
		}
		const ClipDef&	 sit = *figure.clip("sit");
		const FigurePose sitting = poseFigure(
			figure, human->body, sit, layPosture(figure, sit, evaluateClip(figure, sit, 0.0F, human->body.girth), posture, human->body.girth),
			{.restTop = 0.34F}, 0.0F
		);
		EXPECT_NEAR(sitting.honest[kRootJoint].z, 0.34F + human->body.value("thighTop") + 0.03F, 1.0e-4F) << posture.name;
		for (const size_t side : {kLeftSide, kRightSide}) {
			const glm::vec3 ankle = sitting.honest[limbJoint(kLeg, side, 2)];
			const glm::vec3 toe = sitting.honest[limbJoint(kLeg, side, 3)];
			EXPECT_NEAR(std::min(ankle.z, toe.z), figure.skeleton.footClearance, 0.02F) << posture.name;
		}
	}
}
