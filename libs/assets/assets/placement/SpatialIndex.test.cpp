#include "SpatialIndex.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <unordered_set>

using namespace assets;

namespace {
	// The index measures from its chunk's middle, both ways on each axis.
	glm::dvec2 at(float x, float y) {
		return glm::dvec2(x, y);
	}

	ChunkOffset offsetAt(float x, float y) {
		return *ChunkOffset::fromMeters(at(x, y));
	}

	PlacedEntity placed(const std::string& defName, float x, float y) {
		return {.defName = defName, .offset = offsetAt(x, y)};
	}
} // namespace

// ============================================================================
// Basic Operations Tests
// ============================================================================

TEST(SpatialIndexTests, EmptyIndex) {
	SpatialIndex index;

	EXPECT_EQ(index.size(), 0);
}

TEST(SpatialIndexTests, InsertSingleEntity) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 20.0F));

	EXPECT_EQ(index.size(), 1);
}

TEST(SpatialIndexTests, InsertMultipleEntities) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 20.0F));
	index.insert(placed("Flower", 15.0F, 25.0F));
	index.insert(placed("Grass", 100.0F, 200.0F));

	EXPECT_EQ(index.size(), 3);
}

TEST(SpatialIndexTests, ClearIndex) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 20.0F));
	index.insert(placed("Flower", 15.0F, 25.0F));

	EXPECT_EQ(index.size(), 2);

	index.clear();

	EXPECT_EQ(index.size(), 0);
}

TEST(SpatialIndexTests, MemoryGrowsWithEachEntityAndCountsHeapNames) {
	SpatialIndex index;
	const SpatialIndex::Memory empty = index.memoryBytes();
	EXPECT_EQ(empty.entities, 0U);
	for (int i = 0; i < 200; ++i) {
		index.insert(placed("Grass", static_cast<float>(i % 50) - 25.0F, static_cast<float>(i / 50)));
	}
	const SpatialIndex::Memory shortNames = index.memoryBytes();
	EXPECT_GE(shortNames.entities, 200 * sizeof(PlacedEntity));
	EXPECT_GT(shortNames.cells, empty.cells);
	EXPECT_EQ(shortNames.defNames, 0U) << "a name in the string's own buffer holds no heap";

	const std::string longName = "GroundcoverMeadowTuftWithALongName";
	for (int i = 0; i < 200; ++i) {
		index.insert(placed(longName, static_cast<float>(i % 50) - 25.0F, static_cast<float>(i / 50) + 10.0F));
	}
	const SpatialIndex::Memory longNames = index.memoryBytes();
	EXPECT_GE(longNames.entities, 400 * sizeof(PlacedEntity));
	EXPECT_GE(longNames.defNames, 200 * (longName.size() + 1));
	EXPECT_EQ(longNames.total(), longNames.cells + longNames.entities + longNames.defNames);
}

// ============================================================================
// Query Radius Tests (All Types)
// ============================================================================

TEST(SpatialIndexTests, QueryRadiusEmpty) {
	SpatialIndex index;

	auto results = index.queryRadius(at(0.0F, 0.0F), 10.0F);
	EXPECT_TRUE(results.empty());
}

TEST(SpatialIndexTests, QueryRadiusFindsNearby) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 10.0F));

	auto results = index.queryRadius(at(10.0F, 10.0F), 1.0F);
	EXPECT_EQ(results.size(), 1);
	EXPECT_EQ(results[0]->defName, "Tree");
}

TEST(SpatialIndexTests, QueryRadiusExcludesFarAway) {
	SpatialIndex index;
	index.insert(placed("Tree", 100.0F, 100.0F));

	auto results = index.queryRadius(at(0.0F, 0.0F), 10.0F);
	EXPECT_TRUE(results.empty());
}

TEST(SpatialIndexTests, QueryRadiusBoundaryInclusive) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 0.0F)); // Exactly at radius distance

	auto results = index.queryRadius(at(0.0F, 0.0F), 10.0F);
	EXPECT_EQ(results.size(), 1);
}

TEST(SpatialIndexTests, QueryRadiusMultipleResults) {
	SpatialIndex index;
	index.insert(placed("Tree1", 5.0F, 0.0F));
	index.insert(placed("Tree2", -5.0F, 0.0F));
	index.insert(placed("Tree3", 0.0F, 5.0F));
	index.insert(placed("TreeFar", 100.0F, 100.0F));

	auto results = index.queryRadius(at(0.0F, 0.0F), 10.0F);
	EXPECT_EQ(results.size(), 3);
}

// ============================================================================
// HasNearby Tests
// ============================================================================

TEST(SpatialIndexTests, HasNearbyReturnsTrueWhenPresent) {
	SpatialIndex index;
	index.insert(placed("Tree", 5.0F, 0.0F));

	EXPECT_TRUE(index.hasNearby(at(0.0F, 0.0F), 10.0F, "Tree"));
}

TEST(SpatialIndexTests, HasNearbyReturnsFalseWhenAbsent) {
	SpatialIndex index;
	index.insert(placed("Tree", 100.0F, 100.0F));

	EXPECT_FALSE(index.hasNearby(at(0.0F, 0.0F), 10.0F, "Tree"));
}

TEST(SpatialIndexTests, HasNearbyReturnsFalseForWrongType) {
	SpatialIndex index;
	index.insert(placed("Tree", 5.0F, 0.0F));

	EXPECT_FALSE(index.hasNearby(at(0.0F, 0.0F), 10.0F, "Flower"));
}

TEST(SpatialIndexTests, HasNearbyReturnsFalseOnEmpty) {
	SpatialIndex index;

	EXPECT_FALSE(index.hasNearby(at(0.0F, 0.0F), 10.0F, "Tree"));
}

// ============================================================================
// Cell Size Tests
// ============================================================================

TEST(SpatialIndexTests, CustomCellSize) {
	SpatialIndex index(*world::CellSize::fromMillimeters(8'000));
	index.insert(placed("Tree", 5.0F, 5.0F));
	index.insert(placed("Flower", 15.0F, 5.0F));

	// Should find tree within radius of first cell
	auto results = index.queryRadius(at(0.0F, 0.0F), 10.0F);
	EXPECT_EQ(results.size(), 1);
}

// ============================================================================
// Negative Coordinate Tests
// ============================================================================

TEST(SpatialIndexTests, NegativeCoordinates) {
	SpatialIndex index;
	index.insert(placed("Tree", -10.0F, -10.0F));

	auto results = index.queryRadius(at(-10.0F, -10.0F), 5.0F);
	EXPECT_EQ(results.size(), 1);
}

TEST(SpatialIndexTests, CrossOriginQuery) {
	SpatialIndex index;
	index.insert(placed("Tree1", -5.0F, 0.0F));
	index.insert(placed("Tree2", 5.0F, 0.0F));
	index.insert(placed("Tree3", 0.0F, -5.0F));
	index.insert(placed("Tree4", 0.0F, 5.0F));

	auto results = index.queryRadius(at(0.0F, 0.0F), 10.0F);
	EXPECT_EQ(results.size(), 4);
}

// ============================================================================
// Large Scale Tests
// ============================================================================

TEST(SpatialIndexTests, ManyEntitiesPerformance) {
	SpatialIndex index;

	// Insert a grid of entities
	for (int x = 0; x < 100; x++) {
		for (int y = 0; y < 100; y++) {
			index.insert(placed("Grass", static_cast<float>(x), static_cast<float>(y)));
		}
	}

	EXPECT_EQ(index.size(), 10000);

	// Query should only check nearby cells, not all entities
	auto results = index.queryRadius(at(50.0F, 50.0F), 5.0F);
	// Should find entities in a circle of radius 5 around (50, 50)
	EXPECT_GT(results.size(), 0);
	EXPECT_LT(results.size(), 100); // Much fewer than total
}

// ============================================================================
// Edge Case Tests
// ============================================================================

TEST(SpatialIndexTests, ZeroRadius) {
	SpatialIndex index;
	index.insert(placed("Tree", 0.0F, 0.0F));

	// Zero radius should still find entity at exact position
	auto results = index.queryRadius(at(0.0F, 0.0F), 0.0F);
	EXPECT_EQ(results.size(), 1);
}

TEST(SpatialIndexTests, VeryLargeRadius) {
	SpatialIndex index;
	index.insert(placed("Tree1", 0.0F, 0.0F));
	index.insert(placed("Tree2", 250.0F, 250.0F));
	index.insert(placed("Tree3", -250.0F, -250.0F));

	auto results = index.queryRadius(at(0.0F, 0.0F), 400.0F);
	EXPECT_EQ(results.size(), 3);
}

TEST(SpatialIndexTests, EntitiesAtSamePosition) {
	SpatialIndex index;
	index.insert(placed("Tree1", 10.0F, 10.0F));
	index.insert(placed("Tree2", 10.0F, 10.0F));
	index.insert(placed("Flower", 10.0F, 10.0F));

	auto results = index.queryRadius(at(10.0F, 10.0F), 1.0F);
	EXPECT_EQ(results.size(), 3);
}

// ============================================================================
// Remove Tests
// ============================================================================

TEST(SpatialIndexTests, RemoveExistingEntity) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 20.0F));

	EXPECT_EQ(index.size(), 1);
	EXPECT_TRUE(index.contains(at(10.0F, 20.0F), "Tree"));

	bool removed = index.remove(offsetAt(10.0F, 20.0F), "Tree");
	EXPECT_TRUE(removed);
	EXPECT_EQ(index.size(), 0);
	EXPECT_FALSE(index.contains(at(10.0F, 20.0F), "Tree"));
}

TEST(SpatialIndexTests, RemoveNonExistentEntity) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 20.0F));

	bool removed = index.remove(offsetAt(100.0F, 200.0F), "Tree");
	EXPECT_FALSE(removed);
	EXPECT_EQ(index.size(), 1);
}

TEST(SpatialIndexTests, RemoveWrongDefName) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 20.0F));

	EXPECT_FALSE(index.contains(at(10.0F, 20.0F), "Flower"));
	bool removed = index.remove(offsetAt(10.0F, 20.0F), "Flower");
	EXPECT_FALSE(removed);
	EXPECT_EQ(index.size(), 1);
}

// A point converts back to metres a fraction of a millimetre off, which for an entity at a border can be the next cell.
TEST(SpatialIndexTests, EntityAtACellBorderIsFoundFromJustOverIt) {
	constexpr double kCell = 4.0;
	constexpr double kHair = 0.0004;
	for (const glm::dvec2 border : {glm::dvec2(kCell, 1.0), glm::dvec2(1.0, -kCell), glm::dvec2(0.0, 0.0), glm::dvec2(-kCell, kCell)}) {
		for (const double east : {-kHair, 0.0, kHair}) {
			for (const double south : {-kHair, 0.0, kHair}) {
				SCOPED_TRACE(::testing::Message() << border.x << ", " << border.y << " asked " << east << ", " << south);
				for (const double inside : {0.0, -0.000001}) { // the first and last micrometre either side of the border
					const glm::dvec2 stands = border + glm::dvec2(inside, inside);
					const glm::dvec2 asked = border + glm::dvec2(east, south);
					SpatialIndex	 index;
					index.insert({.defName = "Tree", .offset = *ChunkOffset::fromMeters(stands)});
					const PlacedEntity* const found = index.find(asked, "Tree");
					ASSERT_NE(found, nullptr);
					EXPECT_TRUE(index.contains(asked, "Tree"));
					EXPECT_EQ(index.find(asked, "Grass"), nullptr);
					EXPECT_TRUE(index.remove(found->offset, "Tree"));
					EXPECT_EQ(index.size(), 0U);
					EXPECT_EQ(index.find(stands, "Tree"), nullptr);
				}
			}
		}
	}
}

TEST(SpatialIndexTests, RemoveFromEmpty) {
	SpatialIndex index;

	bool removed = index.remove(offsetAt(10.0F, 20.0F), "Tree");
	EXPECT_FALSE(removed);
}

TEST(SpatialIndexTests, RemoveOneOfMultiple) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 20.0F));
	index.insert(placed("Tree", 10.0F, 20.0F)); // Same position
	index.insert(placed("Flower", 15.0F, 25.0F));

	EXPECT_EQ(index.size(), 3);

	// Should remove only one Tree at that position
	bool removed = index.remove(offsetAt(10.0F, 20.0F), "Tree");
	EXPECT_TRUE(removed);
	EXPECT_EQ(index.size(), 2);
}

TEST(SpatialIndexTests, RemoveVerifyQueryUpdated) {
	SpatialIndex index;
	index.insert(placed("Tree", 10.0F, 10.0F));
	index.insert(placed("Flower", 10.0F, 10.0F));

	auto results1 = index.queryRadius(at(10.0F, 10.0F), 1.0F);
	EXPECT_EQ(results1.size(), 2);

	index.remove(offsetAt(10.0F, 10.0F), "Tree");

	auto results2 = index.queryRadius(at(10.0F, 10.0F), 1.0F);
	EXPECT_EQ(results2.size(), 1);
	EXPECT_EQ(results2[0]->defName, "Flower");
}

// A box finds exactly what is inside it, its edges included, on both sides of the chunk's middle.
TEST(SpatialIndexTests, QueryBoxFindsWhatIsInside) {
	SpatialIndex index;
	index.insert(placed("Tree", -30.0F, 5.0F));
	index.insert(placed("Tree", 40.0F, -12.0F));
	index.insert(placed("Rock", 100.0F, 100.0F));

	EXPECT_EQ(index.queryBox(at(-200.0F, -200.0F), {400.0F, 400.0F}).size(), 3U);
	EXPECT_EQ(index.queryBox(at(-50.0F, -50.0F), {100.0F, 100.0F}).size(), 2U);
	EXPECT_EQ(index.queryBox(at(-30.0F, -12.0F), {70.0F, 17.0F}).size(), 2U) << "the box's low and high edges hold";
	EXPECT_TRUE(index.queryBox(at(150.0F, 150.0F), {100.0F, 100.0F}).empty());
	EXPECT_TRUE(SpatialIndex().queryBox(at(-200.0F, -200.0F), {400.0F, 400.0F}).empty());
}

namespace {
	PlacedEntity placedTall(const std::string& defName, float x, float y) {
		PlacedEntity entity = placed(defName, x, y);
		entity.isTallOccluder = true;
		return entity;
	}

	struct Versions {
		explicit Versions(const SpatialIndex& index)
			: tall(index.tallVersion()),
			  membership(index.membershipVersion()) {}
		uint64_t tall;
		uint64_t membership;
	};
} // namespace

// A tree coming or going moves both versions; a template swapped on it moves tallVersion() alone, and only when it changes.
TEST(SpatialIndexTests, TallEntityMovesTallVersion) {
	SpatialIndex   index;
	const Versions empty(index);
	index.insert(placedTall("Tree", 1.0F, 1.0F));
	const Versions inserted(index);
	EXPECT_NE(inserted.tall, empty.tall);
	EXPECT_NE(inserted.membership, empty.membership);

	const ChunkOffset offset = placed("Tree", 1.0F, 1.0F).offset;
	ASSERT_TRUE(index.setTemplateId(offset, "Tree", 7));
	const Versions templated(index);
	EXPECT_NE(templated.tall, inserted.tall) << "what draws it draws it again";
	EXPECT_EQ(templated.membership, inserted.membership) << "the same entities";
	ASSERT_TRUE(index.setTemplateId(offset, "Tree", 7));
	EXPECT_EQ(index.tallVersion(), templated.tall) << "the template it had";

	ASSERT_TRUE(index.remove(offsetAt(1.0F, 1.0F), "Tree"));
	const Versions removed(index);
	EXPECT_NE(removed.tall, templated.tall);
	EXPECT_NE(removed.membership, templated.membership);
}

// A tuft leaves tallVersion() still, filed beside a tree in its cell, given another template, and taken out from before it.
TEST(SpatialIndexTests, ShortEntityLeavesTallVersionStill) {
	SpatialIndex index;
	index.insert(placed("Grass", 1.0F, 1.0F));
	index.insert(placedTall("Tree", 1.5F, 1.0F));
	const Versions before(index);

	index.insert(placed("Grass", 2.0F, 1.0F));
	const Versions inserted(index);
	EXPECT_EQ(inserted.tall, before.tall);
	EXPECT_NE(inserted.membership, before.membership);

	ASSERT_TRUE(index.setTemplateId(placed("Grass", 2.0F, 1.0F).offset, "Grass", 7));
	EXPECT_EQ(index.tallVersion(), before.tall);
	EXPECT_EQ(index.membershipVersion(), inserted.membership);

	ASSERT_TRUE(index.remove(offsetAt(1.0F, 1.0F), "Grass"));
	EXPECT_EQ(index.tallVersion(), before.tall);
	EXPECT_NE(index.membershipVersion(), inserted.membership);
}

// A copy and a cleared index hold other storage, whatever stood in them, so both versions move.
TEST(SpatialIndexTests, CopyAndClearMoveBothVersions) {
	SpatialIndex index;
	index.insert(placed("Grass", 1.0F, 1.0F));
	const Versions	   before(index);
	const SpatialIndex copy = index;
	EXPECT_NE(copy.tallVersion(), before.tall);
	EXPECT_NE(copy.membershipVersion(), before.membership);
	index.clear();
	EXPECT_NE(index.tallVersion(), before.tall);
	EXPECT_NE(index.membershipVersion(), before.membership);
}
