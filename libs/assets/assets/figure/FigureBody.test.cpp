// The base human's lengths and sections, against the tables of skeleton-figures.md sections 4.3 and 4.4.

#include "assets/figure/FigureBody.h"

#include "assets/figure/Figure.test.h"

#include <gtest/gtest.h>

#include <vector>

using namespace assets;

TEST(FigureBody, BaseHumanLengths) {
	const HumanFigure human = loadHumanFigure();
	ASSERT_NE(human.figure, nullptr);
	const FigureBody& body = human.body;
	const float		  near = 5.0e-5F;
	EXPECT_NEAR(body.value("headScale"), 1.2515F, near);
	EXPECT_NEAR(body.value("thigh"), 0.3301F, near);
	EXPECT_NEAR(body.value("shin"), 0.3678F, near);
	EXPECT_NEAR(body.value("neck"), 0.2039F, near);
	EXPECT_NEAR(body.value("spine"), 0.5792F, near);
	EXPECT_NEAR(body.value("upperArm"), 0.2371F, near);
	EXPECT_NEAR(body.value("forearm"), 0.2020F, near);
	EXPECT_NEAR(body.value("hand"), 0.1012F, near);
	EXPECT_NEAR(body.value("foot"), 0.1214F, near);
	EXPECT_NEAR(body.value("shoulderOffset"), 0.2148F, near);
	EXPECT_NEAR(body.value("hipHalf"), 0.1740F, near);
	EXPECT_NEAR(body.value("hipOffset"), 0.0975F, near);
	EXPECT_NEAR(body.value("backDepth"), 0.1357F, near);
	EXPECT_NEAR(body.headRadii.x, 0.156F, 5.0e-4F);
	EXPECT_NEAR(body.headRadii.y, 0.175F, 5.0e-4F);
	EXPECT_NEAR(body.headRadii.z, 0.169F, 5.0e-4F);
	// The standing height is the parameter's: legs, spine, neck, and the head above its centre.
	EXPECT_NEAR(
		body.value("thigh") + body.value("shin") + 0.05F + 0.02F + body.value("spine") + body.value("neck") + 0.135F * body.value("headScale"), 1.72F, 1.0e-5F
	);
}

TEST(FigureBody, BaseHumanSections) {
	const HumanFigure human = loadHumanFigure();
	ASSERT_NE(human.figure, nullptr);
	const SkeletonDef& skeleton = human.figure->skeleton;
	struct Expected {
		const char*				 bone;
		std::vector<SectionKey> keys;
	};
	const std::vector<Expected> table = {
		{"torso",
		 {{0.0F, 0.1079F, 0.0890F, 0.0F},
		  {0.1472F, 0.1800F, 0.1235F, -0.0116F},
		  {0.4713F, 0.1585F, 0.1214F, 0.0315F},
		  {0.7271F, 0.1850F, 0.1348F, 0.0275F},
		  {0.9147F, 0.2028F, 0.1012F, 0.0F},
		  {1.0F, 0.0795F, 0.0665F, 0.0F}}},
		{"thigh", {{0.0F, 0.0989F, 0.1048F}, {0.5F, 0.0829F, 0.0846F}, {1.0F, 0.0633F, 0.0665F}}},
		{"shin", {{0.0F, 0.0633F, 0.0665F}, {0.3F, 0.0709F, 0.0758F, -0.012F}, {1.0F, 0.0439F, 0.0474F}}},
		{"foot", {{0.0F, 0.0477F, 0.0499F}, {0.6F, 0.0509F, 0.0390F}, {1.0F, 0.0434F, 0.0325F}}},
		{"upperArm", {{0.0F, 0.0647F, 0.0679F}, {0.45F, 0.0620F, 0.0629F}, {1.0F, 0.0493F, 0.0493F}}},
		{"forearm", {{0.0F, 0.0493F, 0.0493F}, {0.28F, 0.0550F, 0.0560F}, {1.0F, 0.0346F, 0.0380F}}},
		{"hand", {{0.0F, 0.0260F, 0.0325F}, {0.5F, 0.0282F, 0.0455F}, {1.0F, 0.0217F, 0.0347F}}},
		{"neck", {{0.0F, 0.0614F, 0.0614F}, {1.0F, 0.0614F, 0.0614F}}},
	};
	for (const Expected& expected : table) {
		SCOPED_TRACE(expected.bone);
		const std::vector<SectionKey>& keys = human.body.sections[*skeleton.boneIndex(expected.bone)];
		ASSERT_EQ(keys.size(), expected.keys.size());
		for (size_t key = 0; key < keys.size(); ++key) {
			EXPECT_NEAR(keys[key].at, expected.keys[key].at, 1.0e-4F);
			EXPECT_NEAR(keys[key].width, expected.keys[key].width, 1.0e-4F);
			EXPECT_NEAR(keys[key].depth, expected.keys[key].depth, 1.0e-4F);
			EXPECT_NEAR(keys[key].forward, expected.keys[key].forward, 1.0e-4F);
		}
	}
}

// Every body the ranges can roll is one the skeleton can stand up: each bone has a length and each section a size.
TEST(FigureBody, EveryCornerOfTheRangesIsABody) {
	const HumanFigure human = loadHumanFigure();
	ASSERT_NE(human.figure, nullptr);
	const BodyRanges& ranges = human.figure->body.ranges;
	for (unsigned corner = 0; corner < 256; ++corner) {
		const auto end = [corner, &ranges](unsigned bit, const BodyRange& range) { return (corner >> bit & 1U) != 0 ? ranges.most(range) : ranges.least(range); };
		BodyParameters person = human.figure->body.base;
		person.height = end(0, ranges.height);
		person.legs = end(1, ranges.legs);
		person.shoulders = end(2, ranges.shoulders);
		person.hips = end(3, ranges.hips);
		person.girth = end(4, ranges.girth);
		person.muscle = end(5, ranges.muscle);
		person.chest = end(6, ranges.chest);
		person.head = end(7, ranges.head);
		const FigureBody body = resolveBody(*human.figure, person);
		for (size_t bone = 0; bone < body.boneLengths.size(); ++bone) {
			EXPECT_GT(body.boneLengths[bone], 0.05F) << "corner " << corner << " bone " << bone;
			for (const SectionKey& key : body.sections[bone]) {
				EXPECT_GT(key.width, 0.01F) << "corner " << corner << " bone " << bone;
				EXPECT_GT(key.depth, 0.01F) << "corner " << corner << " bone " << bone;
			}
		}
	}
}
