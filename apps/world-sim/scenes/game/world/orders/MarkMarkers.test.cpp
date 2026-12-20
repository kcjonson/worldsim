// What the pointer over a waiting mark's badge reads (colony-orders.md, How a mark looks): why it waits, as data; when
// the thing's own drawing of the mark stands in for the badge; and how overlapping badges merge.

#include "MarkMarkers.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetMarks.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <vector>

namespace world_sim {

	TEST(MarkMarkers, AWaitingMarkReadsWhyAndAWorkableOneNothing) {
		EXPECT_EQ(markWaitReason(ecs::MarkWait::None, "Axe"), "");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NeedsTool, "Axe"), "Needs: Axe");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NeedsTool, ""), "Needs a tool");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::NotRipe, ""), "Not ripe");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::Unreachable, ""), "Can't reach");
		EXPECT_EQ(markWaitReason(ecs::MarkWait::Unseen, ""), "Not seen");
	}

	TEST(MarkMarkers, TheOwnMarkHidesTheBadgeUpCloseAndTheBadgeReturnsFarOut) {
		constexpr float			kPixelsPerMeter = 8.0F;
		constexpr float			kTreeMeters = 10.0F;
		// The zoom at which the tree is exactly as tall on screen as an own mark needs to read.
		constexpr float			kCutoffZoom = assets::kOwnMarkMinScreenHeight / (kTreeMeters * kPixelsPerMeter);
		assets::AssetDefinition oak;
		oak.marks = {"chop"};
		world::WorldCamera camera;

		camera.setZoom(kCutoffZoom * 2.0F);
		EXPECT_FALSE(markBadgeShows(&oak, "chop", kTreeMeters, camera, kPixelsPerMeter)) << "the sign reads: no badge";
		EXPECT_TRUE(markBadgeShows(&oak, "harvest", kTreeMeters, camera, kPixelsPerMeter)) << "a kind it doesn't draw";

		camera.setZoom(kCutoffZoom * 0.9F);
		EXPECT_TRUE(markBadgeShows(&oak, "chop", kTreeMeters, camera, kPixelsPerMeter)) << "too small to read: the badge";

		camera.setZoom(kCutoffZoom * 1.1F);
		EXPECT_FALSE(markBadgeShows(&oak, "chop", kTreeMeters, camera, kPixelsPerMeter)) << "back in: the badge goes again";

		EXPECT_TRUE(markBadgeShows(nullptr, "chop", kTreeMeters, camera, kPixelsPerMeter)) << "no def: the badge";
	}

	namespace {
		constexpr float kDiameter = 28.0F;
	} // namespace

	TEST(BadgeClusters, ApartBadgesStaySingleAndOverlappingOnesOfAGroupMergeAtTheirCentroid) {
		BadgeClusters clusters;
		// Two badges a hair over a diameter apart don't touch; a third of another group overlaps the first.
		const std::vector<BadgePoint> apart = {{{0.0F, 0.0F}, 0}, {{kDiameter + 0.5F, 0.0F}, 0}, {{5.0F, 0.0F}, 1}};
		clusters.build(apart, kDiameter);
		ASSERT_EQ(clusters.clusters().size(), 3U) << "near zoom: every badge draws alone, and groups never merge";
		for (std::size_t index = 0; index < apart.size(); ++index) {
			EXPECT_EQ(clusters.clusters()[clusters.clusterOf(index)].count, 1U);
			EXPECT_EQ(clusters.clusters()[clusters.clusterOf(index)].first, index);
		}

		const std::vector<BadgePoint> close = {{{0.0F, 0.0F}, 0}, {{10.0F, 0.0F}, 0}, {{0.0F, 20.0F}, 0}};
		clusters.build(close, kDiameter);
		ASSERT_EQ(clusters.clusters().size(), 1U);
		EXPECT_EQ(clusters.clusters()[0].count, 3U);
		EXPECT_FLOAT_EQ(clusters.clusters()[0].centre.x, 10.0F / 3.0F);
		EXPECT_FLOAT_EQ(clusters.clusters()[0].centre.y, 20.0F / 3.0F);
	}

	TEST(BadgeClusters, ADenseStandMergesUntilNoneOverlapAndAPanChangesNothing) {
		// The regression pass's dense forest at far zoom: 21 x 21 trees 6 px apart on the screen, two looks.
		std::vector<BadgePoint> stand;
		for (int column = 0; column < 21; ++column) {
			for (int row = 0; row < 21; ++row) {
				stand.push_back({{static_cast<float>(column) * 6.0F, static_cast<float>(row) * 6.0F}, (column + row) % 2 == 0 ? 0U : 1U});
			}
		}
		BadgeClusters clusters;
		clusters.build(stand, kDiameter);
		const std::vector<BadgeClusters::Cluster> merged(clusters.clusters().begin(), clusters.clusters().end());
		uint32_t total = 0;
		for (std::size_t index = 0; index < merged.size(); ++index) {
			total += merged[index].count;
			for (std::size_t other = index + 1; other < merged.size(); ++other) {
				if (merged[index].group == merged[other].group) {
					EXPECT_GE(glm::length(merged[index].centre - merged[other].centre), kDiameter) << "no two clusters of a group overlap";
				}
			}
		}
		EXPECT_EQ(total, stand.size());
		EXPECT_LT(merged.size(), stand.size() / 10) << "the blob is a handful of counted badges";

		// The same stand panned by an awkward offset: the same clusters, moved by it.
		const glm::vec2 pan{1234.37F, -517.81F};
		std::vector<BadgePoint> panned = stand;
		for (BadgePoint& point : panned) {
			point.centre += pan;
		}
		clusters.build(panned, kDiameter);
		ASSERT_EQ(clusters.clusters().size(), merged.size());
		for (std::size_t index = 0; index < merged.size(); ++index) {
			EXPECT_EQ(clusters.clusters()[index].count, merged[index].count);
			EXPECT_NEAR(clusters.clusters()[index].centre.x, merged[index].centre.x + pan.x, 0.01F);
			EXPECT_NEAR(clusters.clusters()[index].centre.y, merged[index].centre.y + pan.y, 0.01F);
		}
	}

} // namespace world_sim
