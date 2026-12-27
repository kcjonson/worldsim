#include "LockedRooms.h"

#include "ConstructionWorld.h"
#include "RoomDetection.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <core/Vec2i64.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

using namespace construction;
using assets::ConstructionRegistry;
using geometry::Vec2i64;

namespace {

	class LockedRoomsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			ConstructionRegistry::Get().clear();
			ASSERT_TRUE(ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		}
		void TearDown() override { ConstructionRegistry::Get().clear(); }

		// A built Standard Wood wall, by its ends in mm.
		SegmentId wall(Vec2i64 from, Vec2i64 to, FoundationId host = kInvalidFoundation) {
			const SegmentCommitResult result =
				world.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", host, world.version());
			EXPECT_TRUE(result.ok());
			for (const SegmentId id : result.createdSegments) {
				world.setSegmentState(id, FoundationState::Built);
			}
			return result.id;
		}

		// The walls of the rectangle from (left, bottom) to (right, top): bottom, right, top, left.
		std::vector<SegmentId>
		rectangle(std::int64_t left, std::int64_t bottom, std::int64_t right, std::int64_t top, FoundationId host = kInvalidFoundation) {
			return {
				wall({left, bottom}, {right, bottom}, host),
				wall({right, bottom}, {right, top}, host),
				wall({right, top}, {left, top}, host),
				wall({left, top}, {left, bottom}, host),
			};
		}

		OpeningId opening(SegmentId host, const char* type = "Door", bool built = true, float along = 0.5F) {
			const OpeningId id = world.addOpening(host, along, type, "Wood", "Regular");
			EXPECT_NE(id, kInvalidOpening);
			if (built) {
				world.setOpeningState(id, FoundationState::Built);
			}
			return id;
		}

		OpeningId lockedDoor(SegmentId host, float along = 0.5F) {
			const OpeningId id = opening(host, "Door", true, along);
			EXPECT_TRUE(world.setDoorSetting(id, DoorSetting::LockedClosed));
			return id;
		}

		// Whether locks keep somebody at the point (mm) in, with every locked door shut but `stillOpen`.
		[[nodiscard]] bool isLockedIn(Vec2i64 point, OpeningId stillOpen = kInvalidOpening) const {
			LockedDoors locked;
			locked.refresh(world);
			std::vector<OpeningId> impassable = locked.ids();
			std::erase(impassable, stillOpen);

			const std::vector<RoomFace> faces = detectRooms(world);
			std::vector<WalledRoom>		rooms;
			for (const RoomFace& face : faces) {
				rooms.push_back({.frame = face.frame, .ring = &face.ring, .holes = &face.holes, .areaDoubled = face.areaDoubled});
			}
			const std::vector<bool>			 lockedIn = lockedInRooms(world, rooms, impassable);
			const std::optional<std::size_t> room = smallestRoomAt(rooms, construction::test::at(point));
			return room.has_value() && lockedIn[*room];
		}

		ConstructionWorld world;
	};

	// The one door's setting decides, and a locked one still standing open is a way out until it shuts.
	TEST_F(LockedRoomsTest, ARoomIsLockedInWhileItsOnlyDoorIsLockedAndShut) {
		const std::vector<SegmentId> walls = rectangle(0, 0, 4000, 4000);
		const OpeningId				 door = lockedDoor(walls[0]);
		EXPECT_TRUE(isLockedIn({2000, 2000}));
		EXPECT_TRUE(isLockedIn({0, 2000})) << "in the middle of its wall";
		EXPECT_FALSE(isLockedIn({2000, -2000})) << "outside";
		EXPECT_FALSE(isLockedIn({2000, 2000}, door)) << "still open";
		for (const DoorSetting setting : {DoorSetting::Ordinary, DoorSetting::AlwaysOpen}) {
			ASSERT_TRUE(world.setDoorSetting(door, setting));
			EXPECT_FALSE(isLockedIn({2000, 2000}));
		}
	}

	// Neither a window nor a door blueprint is a way out; another built door is.
	TEST_F(LockedRoomsTest, OnlyABuiltDoorIsAnotherWayOut) {
		const std::vector<SegmentId> walls = rectangle(0, 0, 4000, 4000);
		lockedDoor(walls[0]);
		opening(walls[1], "Window");
		const OpeningId second = opening(walls[2], "Door", false);
		EXPECT_TRUE(isLockedIn({2000, 2000}));
		ASSERT_TRUE(world.setOpeningState(second, FoundationState::Built));
		EXPECT_FALSE(isLockedIn({2000, 2000}));
	}

	// With no door out at all, no lock keeps anybody in, whatever is locked elsewhere.
	TEST_F(LockedRoomsTest, ARoomWithNoDoorOutIsNotLockedIn) {
		rectangle(0, 0, 4000, 4000);
		lockedDoor(rectangle(10000, 0, 14000, 4000)[0]);
		EXPECT_FALSE(isLockedIn({2000, 2000}));
		EXPECT_TRUE(isLockedIn({12000, 2000}));
	}

	// Two rooms side by side, an ordinary door between them and the way out from the east one.
	TEST_F(LockedRoomsTest, ARoomGoesByTheRoomsItsDoorsLeadTo) {
		wall({0, 0}, {4000, 0});
		const SegmentId bottomEast = wall({4000, 0}, {8000, 0});
		wall({8000, 0}, {8000, 4000});
		wall({8000, 4000}, {4000, 4000});
		wall({4000, 4000}, {0, 4000});
		wall({0, 4000}, {0, 0});
		const OpeningId between = opening(wall({4000, 0}, {4000, 4000}));
		const OpeningId out = lockedDoor(bottomEast);
		EXPECT_TRUE(isLockedIn({2000, 2000}));
		EXPECT_TRUE(isLockedIn({6000, 2000}));

		ASSERT_TRUE(world.setDoorSetting(out, DoorSetting::Ordinary));
		EXPECT_FALSE(isLockedIn({2000, 2000}));
		ASSERT_TRUE(world.setDoorSetting(between, DoorSetting::LockedClosed));
		EXPECT_TRUE(isLockedIn({2000, 2000}));
		EXPECT_FALSE(isLockedIn({6000, 2000}));
	}

	// A room standing free inside another: an open door of its own leads only into the outer one.
	TEST_F(LockedRoomsTest, ARoomInALockedRoomIsLockedInWithIt) {
		const OpeningId outer = lockedDoor(rectangle(0, 0, 12000, 12000)[0]);
		const OpeningId inner = opening(rectangle(4000, 4000, 8000, 8000)[0]);
		EXPECT_TRUE(isLockedIn({6000, 6000}));
		EXPECT_TRUE(isLockedIn({2000, 2000}));
		ASSERT_TRUE(world.setDoorSetting(outer, DoorSetting::Ordinary));
		ASSERT_TRUE(world.setDoorSetting(inner, DoorSetting::LockedClosed));
		EXPECT_TRUE(isLockedIn({6000, 6000}));
		EXPECT_FALSE(isLockedIn({2000, 2000}));
	}

	class LockedRoomsAcrossASeamTest : public LockedRoomsTest {
	  protected:
		// Two built 4 m square foundations meeting along x = 4000.
		void SetUp() override {
			LockedRoomsTest::SetUp();
			west = floorAt(0);
			east = floorAt(4000);
		}

		FoundationId floorAt(std::int64_t left) {
			const CommitResult floor = world.commitFoundation(
				construction::test::landingFrame(), geometry::Ring{{left, 0}, {left + 4000, 0}, {left + 4000, 4000}, {left, 4000}}, "Wood"
			);
			EXPECT_TRUE(floor.ok());
			world.setState(floor.id, FoundationState::Built);
			return floor.id;
		}

		FoundationId west = kInvalidFoundation;
		FoundationId east = kInvalidFoundation;
	};

	// One room of three walls on each foundation.
	TEST_F(LockedRoomsAcrossASeamTest, TheRoomIsOne) {
		wall({3898, 102}, {102, 102}, west);
		lockedDoor(wall({102, 102}, {102, 3898}, west));
		wall({102, 3898}, {3898, 3898}, west);
		wall({4102, 102}, {7898, 102}, east);
		wall({7898, 102}, {7898, 3898}, east);
		wall({7898, 3898}, {4102, 3898}, east);
		EXPECT_TRUE(isLockedIn({2000, 2000}));
		EXPECT_TRUE(isLockedIn({6000, 2000}));
	}

	// A room on each, their walls back to back at the seam with a door in both: the way through leads into the other room,
	// not out into the slot between the two walls.
	TEST_F(LockedRoomsAcrossASeamTest, DoorsBackToBackLeadFromRoomToRoom) {
		const std::vector<SegmentId> westWalls = rectangle(102, 102, 3898, 3898, west);
		const std::vector<SegmentId> eastWalls = rectangle(4102, 102, 7898, 3898, east);
		opening(westWalls[1]);
		opening(eastWalls[3]);
		const OpeningId out = lockedDoor(westWalls[3]);
		EXPECT_TRUE(isLockedIn({2000, 2000}));
		EXPECT_TRUE(isLockedIn({6000, 2000}));
		ASSERT_TRUE(world.setDoorSetting(out, DoorSetting::Ordinary));
		EXPECT_FALSE(isLockedIn({6000, 2000}));
	}

	// Two buildings far enough apart to be structures of their own, each room read in its own frame.
	TEST_F(LockedRoomsTest, EachStructuresRoomsAreItsOwn) {
		const OpeningId here = lockedDoor(rectangle(0, 0, 4000, 4000)[0]);
		lockedDoor(rectangle(200000, 0, 204000, 4000)[0]);
		ASSERT_EQ(world.structures().size(), 2U);
		EXPECT_TRUE(isLockedIn({2000, 2000}));
		EXPECT_TRUE(isLockedIn({202000, 2000}));
		ASSERT_TRUE(world.setDoorSetting(here, DoorSetting::Ordinary));
		EXPECT_FALSE(isLockedIn({2000, 2000}));
		EXPECT_TRUE(isLockedIn({202000, 2000}));
	}

	TEST_F(LockedRoomsTest, TheLockedDoorsAreReadAgainOnlyWhenOneMayHaveChanged) {
		const std::vector<SegmentId> walls = rectangle(0, 0, 4000, 4000);
		LockedDoors					 locked;
		EXPECT_FALSE(locked.isCurrent(world));
		locked.refresh(world);
		EXPECT_TRUE(locked.isCurrent(world));
		EXPECT_TRUE(locked.ids().empty());

		const OpeningId door = opening(walls[0], "Door", false);
		locked.refresh(world);
		ASSERT_TRUE(world.setDoorSetting(door, DoorSetting::LockedClosed));
		EXPECT_FALSE(locked.isCurrent(world)) << "a setting alone";
		locked.refresh(world);
		EXPECT_TRUE(locked.ids().empty()) << "a blueprint";
		world.setOpeningState(door, FoundationState::Built);
		EXPECT_FALSE(locked.isCurrent(world));
		locked.refresh(world);
		EXPECT_EQ(locked.ids(), std::vector<OpeningId>{door});
		EXPECT_TRUE(locked.isCurrent(world));
	}

} // namespace
