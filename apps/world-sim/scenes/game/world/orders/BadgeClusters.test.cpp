// Mark badges merged where they crowd (colony-orders.md, How a mark looks): the cell a zoom bins them in, which badges
// merge, and that a cluster hangs only on its own cell's badges.

#include "BadgeClusters.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace world_sim {

	namespace {
		// Badges 2.5 m across that draw alone 7 m apart, in 8 m cells.
		constexpr float kDiameterMeters = 2.5F;
		constexpr float kSpacingMeters = 7.0F;

		struct Placed {
			world::WorldPoint place;
			uint32_t		  group = 0;
		};

		// A forest stand: `columns` x `rows` trees `spacing` metres apart from (east, north), every other one waiting.
		std::vector<Placed> stand(const world::test::TestPoints& at, double east, double north, int columns, int rows, double spacing) {
			std::vector<Placed> trees;
			for (int column = 0; column < columns; ++column) {
				for (int row = 0; row < rows; ++row) {
					trees.push_back({at(east + column * spacing, north + row * spacing), (column + row) % 2 == 0 ? 0U : 1U});
				}
			}
			return trees;
		}

		std::vector<BadgeClusters::Cluster> clustered(BadgeClusters& clusters, const std::vector<Placed>& badges) {
			clusters.begin(*world::CellSize::fromMillimeters(8000), kSpacingMeters, kDiameterMeters);
			for (uint32_t index = 0; index < badges.size(); ++index) {
				clusters.add(badges[index].place, badges[index].group, index);
			}
			clusters.build();
			return {clusters.clusters().begin(), clusters.clusters().end()};
		}

		bool same(const BadgeClusters::Cluster& left, const BadgeClusters::Cluster& right) {
			return left.cell == right.cell && left.group == right.group && left.count == right.count && left.centre == right.centre;
		}

		bool sameIn(const std::vector<BadgeClusters::Cluster>& clusters, const BadgeClusters::Cluster& cluster) {
			return std::ranges::any_of(clusters, [&](const BadgeClusters::Cluster& other) { return same(other, cluster); });
		}
	} // namespace

	TEST(BadgeClusters, TheCellIsTheNextPowerOfTwoMetresPastTheSpacing) {
		EXPECT_EQ(badgeCellSize(48.0F, 2.0F).nanometers(), 32'000'000'000) << "24 m spacing: 32 m cells";
		EXPECT_EQ(badgeCellSize(48.0F, 2.1F).nanometers(), 32'000'000'000) << "a small zoom change keeps the grid";
		EXPECT_EQ(badgeCellSize(48.0F, 60.0F).nanometers(), 1'000'000'000) << "up close: 1 m cells";
		EXPECT_EQ(badgeCellSize(48.0F, 0.01F).nanometers(), 512'000'000'000) << "never past a chunk";
	}

	TEST(BadgeClusters, SpacedBadgesStayAloneAndCloserOnesOfAGroupMergeInsideTheirCell) {
		world::WorldGrid::Scope			grid{world::test::smallWrappingSheet()};
		const world::test::TestPoints	at{world::test::origin()};
		BadgeClusters					clusters;

		// One cell: two badges the spacing apart, and a third of another group on top of the first.
		const std::vector<Placed> clear = {{at(0.5, 0.5), 0}, {at(7.9, 0.5), 0}, {at(1.0, 0.5), 1}};
		const auto				  alone = clustered(clusters, clear);
		ASSERT_EQ(alone.size(), 3U) << "spaced badges draw alone, and groups never merge";
		for (const BadgeClusters::Cluster& cluster : alone) {
			EXPECT_EQ(cluster.count, 1U);
			EXPECT_EQ(cluster.centre, clear[clusters.members(cluster).front()].place) << "a lone badge sits where it is";
		}

		// Two badges clear of each other but closer than the spacing thin to one badge counting two.
		const std::vector<Placed> near = {{at(0.5, 4.0), 0}, {at(4.0, 4.0), 0}};
		ASSERT_EQ(clustered(clusters, near).size(), 1U);
		EXPECT_EQ(clusters.clusters()[0].count, 2U);

		// Three in a corner of one cell: one badge counting three, held a radius in from the cell's edges.
		const std::vector<Placed> crowd = {{at(0.5, 0.5), 0}, {at(1.5, 0.5), 0}, {at(0.5, 1.5), 0}};
		const auto				  merged = clustered(clusters, crowd);
		ASSERT_EQ(merged.size(), 1U);
		EXPECT_EQ(merged[0].count, 3U);
		EXPECT_EQ(std::vector<uint32_t>(clusters.members(merged[0]).begin(), clusters.members(merged[0]).end()), (std::vector<uint32_t>{0, 1, 2}));
		const glm::dvec2 inCell = world::offsetExact(at(0.0, 0.0), merged[0].centre);
		EXPECT_NEAR(inCell.x, kDiameterMeters * 0.5, 0.001);
		EXPECT_NEAR(inCell.y, kDiameterMeters * 0.5, 0.001);
		EXPECT_NEAR(merged[0].low.x, 0.5 - kDiameterMeters * 0.5, 0.001) << "the members' extent, from the badge";
	}

	TEST(BadgeClusters, AMarkComingOrGoingChangesOnlyItsOwnCluster) {
		world::WorldGrid::Scope		  grid{world::test::smallWrappingSheet()};
		const world::test::TestPoints at{world::test::origin()};
		BadgeClusters				  clusters;
		// The regression pass's dense forest at far zoom: trees 2 m apart, 8 m cells.
		const std::vector<Placed>	  forest = stand(at, 0.0, 0.0, 40, 40, 2.0);
		const auto					  before = clustered(clusters, forest);
		uint32_t					  total = 0;
		for (std::size_t index = 0; index < before.size(); ++index) {
			total += before[index].count;
			for (std::size_t other = index + 1; other < before.size(); ++other) {
				if (before[index].group == before[other].group && before[index].count > 1 && before[other].count > 1) {
					EXPECT_GE(world::distanceMeters(before[index].centre, before[other].centre), kDiameterMeters - 0.001F)
						<< "merged badges never overlap";
				}
			}
		}
		EXPECT_EQ(total, forest.size());
		EXPECT_LT(before.size(), forest.size() / 4) << "the blob is a few counted badges";

		// One tree chopped: every cluster but its own is unchanged.
		std::vector<Placed> chopped = forest;
		chopped.erase(chopped.begin() + 410);
		const auto after = clustered(clusters, chopped);
		std::size_t changed = 0;
		for (const BadgeClusters::Cluster& cluster : before) {
			changed += sameIn(after, cluster) ? 0 : 1;
		}
		EXPECT_EQ(changed, 1U);

		// A far stand marked (or loaded into view): nothing here changes.
		std::vector<Placed> more = forest;
		const std::vector<Placed> far = stand(at, 300.0, 0.0, 30, 30, 1.0);
		more.insert(more.end(), far.begin(), far.end());
		const auto grown = clustered(clusters, more);
		for (const BadgeClusters::Cluster& cluster : before) {
			EXPECT_TRUE(sameIn(grown, cluster));
		}
	}

} // namespace world_sim
