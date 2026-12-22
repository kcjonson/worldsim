// The rooms' fills over real detection: each room's own area with the rooms inside it cut out, kept while its geometry
// stands and dropped with the room.

#include "world/rendering/RoomFillCache.h"
#include <construction/ConstructionPoints.test.h>

#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>
#include <ecs/World.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <polygon/Polygon.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>

namespace {

	using construction::SegmentId;
	using geometry::Vec2i64;
	using worldview::RoomFill;

	class RoomFillCacheTest : public ::testing::Test {
	  protected:
		void SetUp() override { detection.setConstructionWorld(&construction); }

		SegmentId buildWall(Vec2i64 from, Vec2i64 to) {
			const construction::SegmentCommitResult result = construction.commitSegment(
				construction::test::at(from), construction::test::at(to), "wood", "standard", construction::kInvalidFoundation, construction.version()
			);
			EXPECT_TRUE(result.ok());
			for (const SegmentId id : result.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
			return result.id;
		}

		SegmentId buildSquare(Vec2i64 corner, std::int64_t side) {
			const SegmentId first = buildWall(corner, {corner.x + side, corner.y});
			buildWall({corner.x + side, corner.y}, {corner.x + side, corner.y + side});
			buildWall({corner.x + side, corner.y + side}, {corner.x, corner.y + side});
			buildWall({corner.x, corner.y + side}, corner);
			return first;
		}

		void sync() {
			detection.update(0.0F);
			cache.sync(detection.rooms());
		}

		// The filled area of the room whose outer ring, holes ignored, is this large; -1 with none.
		double fillOfRing(double squareMeters) const {
			for (const auto& room : detection.rooms()) {
				if (std::fabs(geometry::signedAreaSquareMeters(room.ring) - squareMeters) < 1e-6) {
					const RoomFill* fill = cache.find(room.roomId);
					return fill == nullptr ? -1.0 : worldview::fillAreaSquareMeters(*fill);
				}
			}
			return -1.0;
		}

		ecs::World						world;
		ecs::RoomDetectionSystem&		detection = world.registerSystem<ecs::RoomDetectionSystem>();
		construction::ConstructionWorld construction;
		worldview::RoomFillCache		cache;
	};

} // namespace

TEST_F(RoomFillCacheTest, ARoomBuiltInsideAnotherIsCutOutOfIt) {
	buildSquare({0, 0}, 5000);
	sync();
	ASSERT_EQ(detection.rooms().size(), 1U);
	const std::uint64_t outer = detection.rooms().front().roomId;
	EXPECT_NEAR(worldview::fillAreaSquareMeters(*cache.find(outer)), 25.0, 1e-3);

	const SegmentId inner = buildSquare({2000, 2000}, 1000);
	sync();
	ASSERT_EQ(detection.rooms().size(), 2U);
	EXPECT_NEAR(worldview::fillAreaSquareMeters(*cache.find(outer)), 24.0, 1e-3);
	EXPECT_NEAR(fillOfRing(1.0), 1.0, 1e-3);

	std::uint64_t innerRoom = 0;
	for (const auto& room : detection.rooms()) {
		innerRoom = room.roomId == outer ? innerRoom : room.roomId;
	}
	construction.removeSegment(inner);
	sync();
	EXPECT_EQ(cache.find(innerRoom), nullptr);
	EXPECT_NEAR(worldview::fillAreaSquareMeters(*cache.find(outer)), 25.0, 1e-3);
}

TEST_F(RoomFillCacheTest, AnUnchangedRoomIsNotTessellatedAgain) {
	buildSquare({0, 0}, 5000);
	buildSquare({8000, 0}, 3000);
	sync();
	EXPECT_EQ(cache.tessellationCount(), 2U);
	sync();
	EXPECT_EQ(cache.tessellationCount(), 2U);

	buildSquare({1000, 1000}, 1000);
	sync();
	EXPECT_EQ(cache.tessellationCount(), 4U) << "the new room and the one it was built in, and not the one beside them";
}

TEST_F(RoomFillCacheTest, StubsAndTouchingRoomsFillTheirWholeFloor) {
	buildSquare({0, 0}, 10000);
	buildWall({0, 4000}, {3000, 4000});	   // a spur off the room's wall
	buildWall({5000, 5000}, {7000, 6000}); // a wall standing free
	sync();
	EXPECT_NEAR(fillOfRing(100.0), 100.0, 1e-3);

	// A diamond standing on the middle of its room's wall by one corner: one ring that meets itself there.
	buildSquare({20000, 0}, 5000);
	buildWall({22500, 0}, {23500, 1000});
	buildWall({23500, 1000}, {22500, 2000});
	buildWall({22500, 2000}, {21500, 1000});
	buildWall({21500, 1000}, {22500, 0});
	sync();
	EXPECT_NEAR(fillOfRing(23.0), 23.0, 1e-3);
	EXPECT_NEAR(fillOfRing(2.0), 2.0, 1e-3);
}
