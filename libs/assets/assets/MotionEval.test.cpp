// Motion clips: how a clip's drivers pose a part, and how a motion file resolves against its drawing.

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/MotionEval.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>
#include <string>
#include <unordered_map>
#include <vector>

using namespace assets;

namespace {

	constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0F;

	void expectNear(glm::vec2 actual, glm::vec2 expected) {
		EXPECT_NEAR(actual.x, expected.x, 1e-5F);
		EXPECT_NEAR(actual.y, expected.y, 1e-5F);
	}

	PartTransform poseOf(const MotionClip& clip, float phase, const std::string& part) {
		std::unordered_map<std::string, PartTransform> poses;
		evaluateClip(clip, phase, poses);
		return poses[part];
	}

} // namespace

TEST(MotionEvalTest, AnOffsetHoldsAPoseWithNoSwing) {
	const MotionClip clip{.name = "held", .drivers = {{.part = "leg", .channel = MotionChannel::Rotation, .offset = kQuarterTurn, .pivot = {1.0F, 1.0F}}}};
	// A quarter turn about (1,1) carries the point below the pivot to its left, at every phase.
	expectNear(poseOf(clip, 0.0F, "leg").apply({1.0F, 2.0F}), {0.0F, 1.0F});
	expectNear(poseOf(clip, 0.6F, "leg").apply({1.0F, 2.0F}), {0.0F, 1.0F});
}

TEST(MotionEvalTest, APartsDriversApplyInTheOrderWritten) {
	// Shorten the leg from its hip, then lay the figure down about another point: the laid-down leg is the
	// shortened one, which the reverse order would not give.
	const MotionClip clip{
		.name = "lie",
		.drivers = {
			{.part = "leg", .channel = MotionChannel::ScaleY, .offset = -0.5F, .pivot = {0.0F, 2.0F}},
			{.part = "leg", .channel = MotionChannel::Rotation, .offset = -kQuarterTurn, .pivot = {0.0F, 0.0F}},
			{.part = "leg", .channel = MotionChannel::PosX, .offset = 3.0F},
		},
	};
	// The foot at (0,4) is drawn up to (0,3), turned to (3,0), then moved to (6,0).
	expectNear(poseOf(clip, 0.0F, "leg").apply({0.0F, 4.0F}), {6.0F, 0.0F});
}

TEST(MotionEvalTest, AHalfSineLiftsForHalfTheCycleAndRestsForTheOther) {
	const MotionClip clip{.name = "step", .drivers = {{.part = "leg", .channel = MotionChannel::PosY, .wave = MotionWave::HalfSine, .amp = -2.0F}}};
	expectNear(poseOf(clip, 0.25F, "leg").apply({0.0F, 0.0F}), {0.0F, -2.0F});
	expectNear(poseOf(clip, 0.75F, "leg").apply({0.0F, 0.0F}), {0.0F, 0.0F});
}

TEST(MotionEvalTest, APoseCarriesIntoAFittedSpace) {
	const PartTransform pose = PartTransform::linearAbout(glm::mat2(0.0F, 1.0F, -1.0F, 0.0F), {1.0F, 1.0F});
	const float			scale = 4.0F;
	const glm::vec2		offset{10.0F, -3.0F};
	const glm::vec2		point{2.0F, 5.0F};
	// Posing in the fitted space is fitting the posed point.
	expectNear(pose.inSpace(scale, offset).apply(point * scale + offset), pose.apply(point) * scale + offset);
}

TEST(MotionDefTest, AFacingsOwnClipIsFoundBeforeTheSharedOne) {
	MotionDef motion;
	motion.clips = {{.name = "sit"}, {.name = "sit_left"}, {.name = "sleep"}};
	EXPECT_EQ(motion.findClip("sit", "_left")->name, "sit_left");
	EXPECT_EQ(motion.findClip("sit", "_up")->name, "sit");
	EXPECT_EQ(motion.findClip("sleep", "_left")->name, "sleep");
	EXPECT_EQ(motion.findClip("swim", "_left"), nullptr);
}

namespace {

	class MotionFileTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			// 100 units tall at worldHeight 1: a unit is a centimetre, and the pivot frame's origin is (30, 50).
			folder.write(
				"Test_Mover/mover.svg",
				"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 60 100\">"
				"<g id=\"leg\"><path d=\"M20,60 L40,60 L40,100 L20,100 Z\" fill=\"#403a45\"/></g>"
				"<g id=\"torso\"><path d=\"M30,0 L45,0 L45,60 L15,60 Z\" fill=\"#808080\"/></g></svg>"
			);
			folder.write(
				"Test_Mover/mover.motion.xml",
				"<Motion>"
				"<clip name=\"walk\" stride=\"0.8\"><drive part=\"leg\" channel=\"rotation\" amp=\"14\"/></clip>"
				"<clip name=\"sleep\" period=\"4\">"
				"<drive part=\"leg\" channel=\"posY\" offset=\"-10\"/>"
				"<drive part=\"*\" channel=\"rotation\" pivotPart=\"torso\" node=\"1\" offset=\"-90\"/>"
				"</clip></Motion>"
			);
			folder.write(
				"Test_Mover/Test_Mover.xml",
				"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Test_Mover</defName><assetType>simple</assetType>"
				"<svgPath>mover.svg</svgPath><motion>mover.motion.xml</motion><worldHeight>1.0</worldHeight></AssetDef></AssetDefinitions>"
			);
			AssetRegistry& registry = AssetRegistry::Get();
			registry.clearDefinitions();
			registry.loadDefinitionsFromFolder(folder.root.string(), AssetChecks::Authoring);
			motion = registry.getMotion("Test_Mover");
		}

		void TearDown() override { AssetRegistry::Get().clearDefinitions(); }

		TempAssetFolder	 folder;
		const MotionDef* motion = nullptr;
	};

} // namespace

TEST_F(MotionFileTest, AClipIsPacedByTravelOrByTime) {
	ASSERT_NE(motion, nullptr);
	const MotionClip* walk = motion->findClip("walk");
	const MotionClip* sleep = motion->findClip("sleep");
	ASSERT_NE(walk, nullptr);
	ASSERT_NE(sleep, nullptr);
	EXPECT_FALSE(walk->timed());
	EXPECT_FLOAT_EQ(walk->stride, 0.8F);
	EXPECT_TRUE(sleep->timed());
	EXPECT_FLOAT_EQ(sleep->period, 4.0F);
}

TEST(MotionDefTest, WhatIsWrongInAMotionFileIsReportedByTheLoad) {
	TempAssetFolder folder;
	// The arm's node 1 is 1,000 m off once its transform is left out, though it draws within reach.
	folder.write(
		"Mover/mover.svg",
		"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 60 100\">"
		"<g id=\"arm\" transform=\"translate(-100000 0)\"><path d=\"M100000,0 L100060,0 L100060,100 L100000,100 Z\" fill=\"#403a45\"/></g>"
		"<g id=\"leg\"><path d=\"M0,0 L60,0 L60,100 L0,100 Z\" fill=\"#808080\"/></g><circle id=\"eye\" cx=\"30\" cy=\"50\" r=\"5\"/></svg>"
	);
	folder.write(
		"Mover/mover.motion.xml",
		"<Motion><clip name=\"walk\" stride=\"0.8\">"
		"<drive part=\"arm\" channel=\"rotation\" node=\"1\" amp=\"14\"/><drive part=\"arm\" channel=\"rotation\" node=\"1\" amp=\"3\"/>"
		"<drive part=\"arm\" channel=\"posY\" node=\"1\" amp=\"1\"/>"
		"<drive part=\"leg\" channel=\"rotation\" node=\"2\" amp=\"14\"/><drive part=\"leg\" channel=\"rotation\" node=\"40\" amp=\"14\"/>"
		"<drive part=\"eye\" channel=\"scaleY\" amp=\"0.1\"/>"
		"</clip></Motion>"
	);
	folder.write("Broken/mover.motion.xml", "<Motion><clip></Motion>");
	folder.write("Empty/mover.motion.xml", "<Motion/>");
	folder.write("Still/mover.motion.xml", "<Motion><clip name=\"walk\" stride=\"0\"/></Motion>");
	for (const std::string name : {"Broken", "Empty", "Lost", "Still"}) {
		folder.write(name + "/mover.svg", "<svg viewBox=\"0 0 1 1\"><rect id=\"leg\" width=\"1\" height=\"1\"/></svg>");
	}
	for (const std::string name : {"Mover", "Broken", "Empty", "Lost", "Still"}) {
		folder.write(
			name + "/" + name + ".xml",
			"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>" + name + "</defName><assetType>simple</assetType>"
			"<svgPath>mover.svg</svgPath><motion>mover.motion.xml</motion><worldHeight>1.0</worldHeight></AssetDef></AssetDefinitions>"
		);
	}
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.loadDefinitionsFromFolder(folder.root.string(), AssetChecks::Game);
	std::vector<std::string> issues;
	for (const ValidationIssue& issue : registry.getValidationReport().issues) {
		if (issue.field == "motion") {
			issues.push_back(issue.defName + (issue.severity == Severity::Error ? " error: " : " warning: ") + issue.message);
		}
	}
	std::ranges::sort(issues);
	EXPECT_EQ(issues, (std::vector<std::string>{
		"Broken error: mover.motion.xml can't be read: Start-end tags mismatch",
		"Empty error: mover.motion.xml has no <clip>",
		"Lost error: mover.motion.xml can't be read: File was not found",
		"Mover error: mover.motion.xml has a drive of 'walk' about node 1 of the part 'arm', which is past 100 m",
		"Mover error: mover.motion.xml has a drive of 'walk' about node 40 of the part 'leg', which has 4 nodes",
		"Mover warning: mover.motion.xml has a drive of 'walk' about node 0 of the part 'eye', which has no path, and only a path has nodes, so it turns about the def's pivot; name a part with a path in pivotPart",
		"Still error: mover.motion.xml has no clip that can play: each needs a period or a stride over 0",
	}));
	registry.clearDefinitions();
}

TEST_F(MotionFileTest, AStarDriveIsOneOfEveryPartAboutTheNamedPartsNode) {
	ASSERT_NE(motion, nullptr);
	const MotionClip* sleep = motion->findClip("sleep");
	ASSERT_NE(sleep, nullptr);
	// The leg's own drive, then the laying-down for the leg and for the torso, in the drawing's order.
	ASSERT_EQ(sleep->drivers.size(), 3U);
	EXPECT_EQ(sleep->drivers[0].part, "leg");
	EXPECT_NEAR(sleep->drivers[0].offset, -0.10F, 1e-5F) << "ten units up is ten centimetres";
	EXPECT_EQ(sleep->drivers[1].part, "leg");
	EXPECT_EQ(sleep->drivers[2].part, "torso");
	EXPECT_FALSE(sleep->drivers[0].wholeBody);
	// The body's transform is the laying-down alone: a point on the pivot stays, one below it swings to its right.
	const PartTransform body = evaluateBody(*sleep, 0.0F);
	expectNear(body.apply({0.15F, -0.50F}), {0.15F, -0.50F});
	expectNear(body.apply({0.15F, 0.50F}), {1.15F, -0.50F});
	for (const std::size_t index : {std::size_t{1}, std::size_t{2}}) {
		SCOPED_TRACE(index);
		EXPECT_TRUE(sleep->drivers[index].wholeBody);
		EXPECT_NEAR(sleep->drivers[index].offset, -kQuarterTurn, 1e-5F);
		// The torso's node 1 is (45,0): 15 cm right of the pivot frame's origin and 50 cm above it.
		expectNear(sleep->drivers[index].pivot, {0.15F, -0.50F});
	}
}
