#include "ChunkCoordinate.h"

#include <gtest/gtest.h>
#include <unordered_map>
#include <unordered_set>

using namespace world;

TEST(ChunkCoordinateTests, DefaultIsTheMainSheetsZero) {
	const ChunkCoordinate coord;

	EXPECT_EQ(coord.sheet(), Sheet::Main);
	EXPECT_EQ(coord.column(), 0);
	EXPECT_EQ(coord.row(), 0);
}

TEST(ChunkCoordinateTests, HoldsItsSheetColumnAndRow) {
	const ChunkCoordinate coord(Sheet::North, 5, -3);

	EXPECT_EQ(coord.sheet(), Sheet::North);
	EXPECT_EQ(coord.column(), 5);
	EXPECT_EQ(coord.row(), -3);
}

TEST(ChunkCoordinateTests, EqualityComparesSheetColumnAndRow) {
	const ChunkCoordinate a(Sheet::Main, 1, 2);

	EXPECT_EQ(a, ChunkCoordinate(Sheet::Main, 1, 2));
	EXPECT_NE(a, ChunkCoordinate(Sheet::Main, 1, 3));
	EXPECT_NE(a, ChunkCoordinate(Sheet::Main, 2, 2));
	EXPECT_NE(a, ChunkCoordinate(Sheet::South, 1, 2));
}

TEST(ChunkCoordinateTests, PlayFrameCornerIsWholeChunksOfMillimeters) {
	EXPECT_EQ(playFrameCornerMillimeters(ChunkCoordinate(Sheet::Main, 1, -2)), (geometry::Vec2i64{512'000, -1'024'000}));
}

// ============================================================================
// Hash Function Tests
// ============================================================================

// The loaded-chunk map's order follows the hash, so its values are pinned.
TEST(ChunkCoordinateHashTests, KeepsItsValues) {
	const std::hash<ChunkCoordinate> hasher;
	EXPECT_EQ(static_cast<uint64_t>(hasher(ChunkCoordinate(Sheet::Main, 3, 7))), 0x8070fade3326d87ULL);
	EXPECT_EQ(static_cast<uint64_t>(hasher(ChunkCoordinate(Sheet::Main, -5, 2))), 0xc579bc75e64690c8ULL);
	EXPECT_EQ(static_cast<uint64_t>(hasher(ChunkCoordinate(Sheet::North, 3, 7))), 0xf6f25ff22051915cULL);
}

TEST(ChunkCoordinateHashTests, DifferentCoordinatesDifferentHash) {
	const std::hash<ChunkCoordinate> hasher;
	const ChunkCoordinate			 a(Sheet::Main, 0, 0);
	const ChunkCoordinate			 b(Sheet::Main, 0, 1);
	const ChunkCoordinate			 c(Sheet::Main, 1, 0);

	EXPECT_NE(hasher(a), hasher(b));
	EXPECT_NE(hasher(a), hasher(c));
	EXPECT_NE(hasher(b), hasher(c));
	EXPECT_NE(hasher(a), hasher(ChunkCoordinate(Sheet::South, 0, 0)));
}

TEST(ChunkCoordinateHashTests, NegativeCoordinates) {
	const std::hash<ChunkCoordinate> hasher;
	const ChunkCoordinate			 positive(Sheet::Main, 5, 5);
	const ChunkCoordinate			 negative(Sheet::Main, -5, -5);
	const ChunkCoordinate			 mixed(Sheet::Main, 5, -5);

	EXPECT_NE(hasher(positive), hasher(negative));
	EXPECT_NE(hasher(positive), hasher(mixed));
	EXPECT_NE(hasher(negative), hasher(mixed));
}

TEST(ChunkCoordinateHashTests, SymmetryBreaking) {
	const std::hash<ChunkCoordinate> hasher;
	EXPECT_NE(hasher(ChunkCoordinate(Sheet::Main, 3, 7)), hasher(ChunkCoordinate(Sheet::Main, 7, 3)));
}

TEST(ChunkCoordinateHashTests, UsableInUnorderedMap) {
	std::unordered_map<ChunkCoordinate, int> map;

	map[ChunkCoordinate(Sheet::Main, 0, 0)] = 100;
	map[ChunkCoordinate(Sheet::Main, 1, 0)] = 200;
	map[ChunkCoordinate(Sheet::Main, -1, -1)] = 300;
	map[ChunkCoordinate(Sheet::Main, 100, 100)] = 400;

	EXPECT_EQ(map[ChunkCoordinate(Sheet::Main, 0, 0)], 100);
	EXPECT_EQ(map[ChunkCoordinate(Sheet::Main, 1, 0)], 200);
	EXPECT_EQ(map[ChunkCoordinate(Sheet::Main, -1, -1)], 300);
	EXPECT_EQ(map[ChunkCoordinate(Sheet::Main, 100, 100)], 400);
	EXPECT_EQ(map.find(ChunkCoordinate(Sheet::Main, 5, 5)), map.end());
}

TEST(ChunkCoordinateHashTests, NoCollisionsOnAGrid) {
	std::unordered_set<size_t>		 hashes;
	const std::hash<ChunkCoordinate> hasher;
	constexpr int					 kRange = 50;

	for (int column = -kRange; column <= kRange; column++) {
		for (int row = -kRange; row <= kRange; row++) {
			hashes.insert(hasher(ChunkCoordinate(Sheet::Main, column, row)));
		}
	}

	EXPECT_EQ(hashes.size(), static_cast<size_t>((2 * kRange + 1) * (2 * kRange + 1)));
}
