#include "assets/placement/FloraMeasure.h"

#include <world/coordinates/PlaceRoundingTestSupport.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <gtest/gtest.h>
#include <cmath>

#include <string>
#include <unordered_map>
#include <vector>

namespace assets {
	namespace {

		// A 2 m x 2 m crown centred on the trunk, in the template-local millimetre frame.
		const std::vector<geometry::Ring> kSquareCrown{{{-1000, -1000}, {1000, -1000}, {1000, 1000}, {-1000, 1000}}};

		// Every tree stands in the chunk whose middle the rects are measured from.
		world::ChunkCoordinate homeChunk() {
			return world::test::chunkAt(0, 0);
		}

		const std::vector<geometry::Ring>* squareCrowns(const PlacedEntity& /*tree*/) {
			return &kSquareCrown;
		}

		// In metres, as a ring in millimetres.
		geometry::Ring box(double lowX, double lowY, double highX, double highY) {
			const auto mm = [](double meters) {
				return std::llround(meters * 1000.0);
			};
			return {{mm(lowX), mm(lowY)}, {mm(highX), mm(lowY)}, {mm(highX), mm(highY)}, {mm(lowX), mm(highY)}};
		}

		PlacedEntity tree(const std::string& defName, float x, float y, bool tall = true, uint8_t ageClass = 0) {
			PlacedEntity e;
			e.defName = defName;
			e.offset = *ChunkOffset::fromMeters({x, y});
			e.isTallOccluder = tall;
			e.traits.ageClass = ageClass;
			return e;
		}

	} // namespace

	TEST(FloraMeasure, CountsTreesDensityCoverAndWoodWithoutDoubleCountingOverlap) {
		const std::unordered_map<std::string, FloraDefTraits> traits{
			{"Oak", {.isTree = true, .woodPerTree = 25.0}},
			{"Maple", {.isTree = true, .woodPerTree = 10.0}},
			{"Rock", {.isTree = false, .woodPerTree = 0.0}},
		};
		// Two oaks whose crowns overlap by 1 m x 2 m, one maple apart, a short plant, and a
		// tall rock that is not a tree and stays out of the totals and the cover.
		const std::vector<PlacedEntity> world{
			tree("Oak", 5.0F, 5.0F),
			tree("Oak", 6.0F, 5.0F),
			tree("Maple", 15.0F, 5.0F),
			tree("Oak", 12.0F, 5.0F, false),
			tree("Rock", 10.0F, 5.0F)
		};
		std::vector<PlacementExecutor::PlacedHit> entities;
		for (const auto& e : world) {
			entities.push_back({homeChunk(), &e, e.point(homeChunk())});
		}
		const geometry::Ring rect = box(0, 0, 20, 10);

		const FloraMeasurement all = measureFlora(world::test::origin(), rect, {rect}, entities, traits, squareCrowns);
		EXPECT_DOUBLE_EQ(all.measuredAreaM2, 200.0);
		EXPECT_EQ(all.treeCount, 3U);
		EXPECT_DOUBLE_EQ(all.treesPerThousandM2, 15.0);
		EXPECT_NEAR(all.canopyCover, 10.0 / 200.0, 1e-9); // 3x2 oak union plus 2x2 maple
		EXPECT_DOUBLE_EQ(all.woodPerThousandM2, 300.0);
		ASSERT_EQ(all.defs.size(), 2U);
		EXPECT_EQ(all.defs[0].defName, "Maple");
		EXPECT_EQ(all.defs[0].count, 1U);
		EXPECT_EQ(all.defs[1].defName, "Oak");
		EXPECT_EQ(all.defs[1].count, 2U);
		EXPECT_DOUBLE_EQ(all.defs[1].perThousandM2, 10.0);
		EXPECT_DOUBLE_EQ(all.defs[1].woodPerThousandM2, 250.0);
		ASSERT_EQ(all.otherTallOccluders.size(), 1U);
		EXPECT_EQ(all.otherTallOccluders[0].defName, "Rock");
		EXPECT_EQ(all.otherTallOccluders[0].count, 1U);

		// Only the west half loaded, with the two oaks on it: the densities and the cover are over that half.
		const FloraMeasurement half = measureFlora(world::test::origin(), rect, {box(0, 0, 10, 10)}, {entities[0], entities[1]}, traits, squareCrowns);
		EXPECT_DOUBLE_EQ(half.areaM2, 200.0);
		EXPECT_DOUBLE_EQ(half.measuredAreaM2, 100.0);
		EXPECT_EQ(half.treeCount, 2U);
		EXPECT_DOUBLE_EQ(half.treesPerThousandM2, 20.0);
		EXPECT_NEAR(half.canopyCover, 6.0 / 100.0, 1e-9);
	}

	// Cover is exact at any place and turn: crowns off any whole step, one turned, one with a notch, one over the
	// rect's corner, and a gap four crowns enclose, across the tiles the union is taken in.
	TEST(FloraMeasure, CoverIsTheAreaOfTheUnionOfTheOutlines) {
		const std::unordered_map<std::string, FloraDefTraits> traits{{"Oak", {.isTree = true}}, {"Elm", {.isTree = true}}};
		const std::vector<geometry::Ring> notched{{{-1000, -1000}, {1000, -1000}, {1000, 0}, {0, 0}, {0, 1000}, {-1000, 1000}}}; // 3 m2
		const auto						  crowns = [&notched](const PlacedEntity& placed) {
			   return placed.defName == "Elm" ? &notched : &kSquareCrown;
		};
		const auto cover = [&](const std::vector<PlacedEntity>& world, const geometry::Ring& rect, const std::vector<geometry::Ring>& loaded) {
			std::vector<PlacementExecutor::PlacedHit> entities;
			for (const auto& e : world) {
				entities.push_back({homeChunk(), &e, e.point(homeChunk())});
			}
			const FloraMeasurement measured = measureFlora(world::test::origin(), rect, loaded, entities, traits, crowns);
			return measured.canopyCover * measured.measuredAreaM2;
		};
		const geometry::Ring rect = box(0, 0, 30, 30);
		const double	tolerance = 0.01; // m2: outlines are in whole millimetres, simplified by one

		EXPECT_NEAR(cover({tree("Oak", 5.033F, 5.047F)}, rect, {rect}), 4.0, tolerance);
		EXPECT_NEAR(cover({tree("Elm", 5.0F, 5.0F)}, rect, {rect}), 3.0, tolerance);
		PlacedEntity turned = tree("Oak", 10.0F, 10.0F); // over the corner of four tiles
		turned.rotation = 0.7F;
		turned.scale = 1.5F;
		EXPECT_NEAR(cover({turned}, rect, {rect}), 9.0, tolerance);
		EXPECT_NEAR(cover({tree("Oak", 0.0F, 30.0F)}, rect, {rect}), 1.0, tolerance);
		EXPECT_NEAR(cover({tree("Oak", 15.0F, 5.0F)}, rect, {box(0, 0, 14.5, 30), box(15.5, 0, 30, 30)}), 2.0, tolerance)
			<< "an unloaded strip under the middle of the crown";

		std::vector<PlacedEntity> ring; // eight crowns round the 1 m x 1 m left at (24.5, 24.5)
		for (const glm::vec2 at : {glm::vec2{23.0F, 23.0F}, {25.0F, 23.0F}, {26.0F, 23.0F}, {26.0F, 25.0F}, {26.0F, 26.0F}, {24.0F, 26.0F}, {23.0F, 26.0F}, {23.0F, 24.0F}}) {
			ring.push_back(tree("Oak", at.x, at.y));
		}
		EXPECT_NEAR(cover(ring, rect, {rect}), 24.0, tolerance);
	}

	// Trees of a def with age classes are counted per class too, and the nearest-of-age
	// query lists one class, nearest first, filtered by def when asked.
	TEST(FloraMeasure, CountsAgeClassesAndFindsTheNearestOfAnAge) {
		const std::unordered_map<std::string, FloraDefTraits> traits{
			{"Oak", {.isTree = true, .woodPerTree = 25.0, .ageClassNames = {"sapling", "mature", "veteran"}}},
			{"Maple", {.isTree = true, .woodPerTree = 10.0, .ageClassNames = {"sapling", "mature", "veteran"}}},
			{"Pine", {.isTree = true, .woodPerTree = 10.0}},
		};
		const std::vector<PlacedEntity> world{
			tree("Oak", 5.0F, 5.0F, true, 0),
			tree("Oak", 9.0F, 5.0F, true, 2),
			tree("Oak", 2.0F, 5.0F, true, 0),
			tree("Maple", 16.0F, 5.0F, true, 0),
			tree("Pine", 3.0F, 3.0F),
		};
		std::vector<PlacementExecutor::PlacedHit> entities;
		for (const auto& e : world) {
			entities.push_back({homeChunk(), &e, e.point(homeChunk())});
		}
		const geometry::Ring rect = box(0, 0, 20, 10);

		const FloraMeasurement m = measureFlora(world::test::origin(), rect, {rect}, entities, traits, squareCrowns);
		ASSERT_EQ(m.defs.size(), 3U);
		const FloraDefMeasure& oak = m.defs[1];
		ASSERT_EQ(oak.defName, "Oak");
		ASSERT_EQ(oak.ageClasses.size(), 3U);
		EXPECT_EQ(oak.ageClasses[0].name, "sapling");
		EXPECT_EQ(oak.ageClasses[0].count, 2U);
		EXPECT_DOUBLE_EQ(oak.ageClasses[0].perThousandM2, 10.0);
		EXPECT_EQ(oak.ageClasses[1].count, 0U);
		EXPECT_EQ(oak.ageClasses[2].count, 1U);
		EXPECT_TRUE(m.defs[2].ageClasses.empty()); // Pine has none

		const world::WorldPoint near = tree("", 10.0F, 5.0F).point(homeChunk());
		const auto				saplings = nearestTreesOfAge(near, "sapling", "", kFloraNearestMax, entities, traits);
		ASSERT_EQ(saplings.size(), 3U);
		EXPECT_EQ(saplings[0].defName, "Oak");
		EXPECT_EQ(saplings[0].point, world[0].point(homeChunk()));
		EXPECT_EQ(saplings[1].defName, "Maple");
		EXPECT_EQ(saplings[2].ageClass, "sapling");
		EXPECT_NEAR(saplings[2].distance, 8.0, world::test::kPlaceRoundingMeters);

		EXPECT_EQ(nearestTreesOfAge(near, "sapling", "Maple", kFloraNearestMax, entities, traits).size(), 1U);
		EXPECT_EQ(nearestTreesOfAge(near, "sapling", "", 1, entities, traits).size(), 1U);
		EXPECT_EQ(nearestTreesOfAge(near, "veteran", "", kFloraNearestMax, entities, traits).front().point, world[1].point(homeChunk()));
	}

	// Chunks' outlines stand at any angle to the area, and where two meet along a slant the boxes round them overlap. The
	// ground is measured once all the same, and only what lies on one of them.
	TEST(FloraMeasure, GroundIsMeasuredByTheChunksOutlinesHoweverTheyStand) {
		const std::unordered_map<std::string, FloraDefTraits> traits{{"Oak", {.isTree = true}}};
		const PlacedEntity									  oak = tree("Oak", 10.0F, 10.0F);
		const geometry::Ring								  west{{-5000, -5000}, {5000, -5000}, {15000, 25000}, {-5000, 25000}};
		const geometry::Ring								  east{{5000, -5000}, {25000, -5000}, {25000, 25000}, {15000, 25000}};
		const auto measured = [&](const std::vector<geometry::Ring>& loaded) {
			return measureFlora(world::test::origin(), box(0, 0, 20, 20), loaded, {{homeChunk(), &oak, oak.point(homeChunk())}}, traits, squareCrowns);
		};
		const FloraMeasurement both = measured({west, east});
		EXPECT_NEAR(both.measuredAreaM2, 400.0, 0.05);
		EXPECT_NEAR(both.canopyCover * both.measuredAreaM2, 4.0, 0.01);

		const FloraMeasurement one = measured({west}); // its slanted side runs from (6.667, 0) to (13.333, 20)
		EXPECT_DOUBLE_EQ(one.areaM2, 400.0);
		EXPECT_NEAR(one.measuredAreaM2, 200.0, 0.05);
		EXPECT_NEAR(one.canopyCover * one.measuredAreaM2, 2.0, 0.01);
	}

} // namespace assets
