// A hut 4 m square, its corner at the landing, with a door in the middle of its front wall and another in its back.

#include "LockedInWarning.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ColonyMembership.h>
#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Colonist.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/RoomDetectionSystem.h>
#include <ecs/systems/TimeSystem.h>

#include <glm/vec2.hpp>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace world_sim {
	namespace {

		using construction::DoorSetting;
		using construction::FoundationState;
		using construction::OpeningId;
		using construction::SegmentId;

		constexpr float		kTick = 1.0F / 60.0F;
		constexpr glm::vec2 kInside{2.0F, 2.0F};
		constexpr glm::vec2 kOutside{2.0F, -4.0F};
		constexpr glm::vec2 kFrontDoorway{2.0F, 0.0F};

		class LockedInWarningTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::ConstructionRegistry::Get().clear();
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
				front = buildDoor(buildWall({0, 0}, {4000, 0}));
				buildWall({4000, 0}, {4000, 4000});
				back = buildDoor(buildWall({4000, 4000}, {0, 4000}));
				buildWall({0, 4000}, {0, 0});
				world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
				world.registerSystem<ecs::DoorSystem>().setConstructionWorld(&walls);
				world.registerSystem<ecs::RoomDetectionSystem>().setConstructionWorld(&walls);
			}
			void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

			SegmentId buildWall(geometry::Vec2i64 from, geometry::Vec2i64 to) {
				const construction::SegmentCommitResult built = walls.commitSegment(
					construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, walls.version()
				);
				EXPECT_TRUE(built.ok());
				EXPECT_TRUE(walls.setSegmentState(built.id, FoundationState::Built));
				return built.id;
			}

			OpeningId buildDoor(SegmentId in) {
				const OpeningId id = walls.addOpening(in, 0.5F, "Door", "Wood", "Regular");
				EXPECT_TRUE(walls.setOpeningState(id, FoundationState::Built));
				return id;
			}

			ecs::EntityID settle(const std::string& name, glm::vec2 at) {
				const ecs::EntityID person = world.createEntity();
				ecs::setPosition(world, person, ecs::test::kLanding + at);
				world.addComponent<ecs::Colonist>(person, ecs::Colonist{name});
				world.addComponent<ecs::AgentRadius>(person, ecs::AgentRadius{0.3F});
				ecs::joinColony(world, person);
				return person;
			}

			void walk(ecs::EntityID person, glm::vec2 to) { ecs::setPosition(world, person, ecs::test::kLanding + to); }

			void set(OpeningId door, DoorSetting setting) { ASSERT_TRUE(walls.setDoorSetting(door, setting)); }
			void lockBoth() {
				set(front, DoorSetting::LockedClosed);
				set(back, DoorSetting::LockedClosed);
			}

			void frame() {
				world.update(kTick);
				warning.update(world, walls);
			}

			// The player closes the warning, as GameUI's toast tells of it.
			void dismiss() {
				ASSERT_FALSE(up.empty());
				up.clear();
				std::exchange(onDismissed, nullptr)();
			}

			construction::ConstructionWorld walls;
			ecs::World						world;
			OpeningId						front = construction::kInvalidOpening;
			OpeningId						back = construction::kInvalidOpening;

			std::string			  up; // the names on the warning up; empty with none
			ecs::EntityID		  first = ecs::kInvalidEntity;
			int					  shows = 0;
			std::function<void()> onDismissed;
			LockedInWarning		  warning{LockedInWarning::Args{
				 .show =
					 [this](ecs::EntityID firstNamed, const std::string& names, std::function<void()> dismissed) {
						 up = names;
						 first = firstNamed;
						 onDismissed = std::move(dismissed);
						 ++shows;
					 },
				 .takeDown = [this] { up.clear(); },
			 }};
		};

		// It names everybody inside at once, in one warning, and stays the same one until somebody comes or goes or has a way
		// out. Somebody outside is never named, nor anybody in a hut with one door still unlocked.
		TEST_F(LockedInWarningTest, ItNamesEverybodyWithNoWayOutUntilTheyHaveOne) {
			const ecs::EntityID ada = settle("Ada", kInside);
			settle("Bob", kInside + glm::vec2{0.7F, 0.0F});
			const ecs::EntityID cid = settle("Cid", kOutside);
			frame();
			set(front, DoorSetting::LockedClosed);
			frame();
			EXPECT_EQ(up, "") << "the back door is a way out";

			set(back, DoorSetting::LockedClosed);
			for (int frames = 0; frames < 5; ++frames) {
				frame();
			}
			EXPECT_EQ(up, "Ada and Bob");
			EXPECT_EQ(first, ada);
			EXPECT_EQ(shows, 1);

			walk(cid, kInside + glm::vec2{-0.7F, 0.0F});
			frame();
			EXPECT_EQ(up, "Ada, Bob, and Cid");
			walk(ada, kOutside);
			frame();
			EXPECT_EQ(up, "Bob and Cid");
			EXPECT_EQ(shows, 3);

			set(back, DoorSetting::Ordinary);
			frame();
			EXPECT_EQ(up, "");
			EXPECT_EQ(shows, 3);
		}

		// A lock with somebody in the doorway holds nobody until he is out of it and the door shuts.
		TEST_F(LockedInWarningTest, ADoorStillOpenIsAWayOut) {
			settle("Ada", kInside);
			const ecs::EntityID bob = settle("Bob", kFrontDoorway);
			set(front, DoorSetting::AlwaysOpen);
			set(back, DoorSetting::LockedClosed);
			frame();
			set(front, DoorSetting::LockedClosed);
			frame();
			ASSERT_TRUE(world.getSystem<ecs::DoorSystem>().stateOf(front).value().isOpen);
			EXPECT_EQ(up, "");
			walk(bob, kOutside);
			frame();
			frame();
			EXPECT_EQ(up, "Ada");
		}

		// Dismissed, it stays gone for those it named, whoever else is locked in; somebody let out and locked in again is named
		// again.
		TEST_F(LockedInWarningTest, ADismissalHoldsUntilSomebodyIsLetOut) {
			settle("Ada", kInside);
			lockBoth();
			frame();
			ASSERT_EQ(up, "Ada");
			dismiss();
			frame();
			EXPECT_EQ(up, "");

			const ecs::EntityID bob = settle("Bob", kInside + glm::vec2{0.7F, 0.0F});
			frame();
			EXPECT_EQ(up, "Bob") << "Ada's was dismissed";
			walk(bob, kOutside);
			frame();
			EXPECT_EQ(up, "");

			set(front, DoorSetting::Ordinary);
			frame();
			set(front, DoorSetting::LockedClosed);
			frame();
			EXPECT_EQ(up, "Ada");
		}

		// The locked doors taken down leave the walls solid: those already named stay named until there is a way out, and
		// nobody else is, as no lock keeps him in.
		TEST_F(LockedInWarningTest, TheLockedDoorsTakenDownStillLeaveThemShutIn) {
			settle("Ada", kInside);
			lockBoth();
			frame();
			ASSERT_EQ(up, "Ada");
			const SegmentId frontWall = walls.getOpening(front)->segment;
			ASSERT_TRUE(walls.removeOpening(front));
			ASSERT_TRUE(walls.removeOpening(back));
			settle("Bob", kInside + glm::vec2{0.7F, 0.0F});
			for (int frames = 0; frames < 3; ++frames) {
				frame();
			}
			EXPECT_EQ(up, "Ada");
			EXPECT_EQ(shows, 1);

			buildDoor(frontWall);
			frame();
			EXPECT_EQ(up, "");
		}

		TEST_F(LockedInWarningTest, ADismissalOutlastsTheLockedDoors) {
			settle("Ada", kInside);
			lockBoth();
			frame();
			ASSERT_EQ(up, "Ada");
			dismiss();
			const SegmentId frontWall = walls.getOpening(front)->segment;
			ASSERT_TRUE(walls.removeOpening(front));
			ASSERT_TRUE(walls.removeOpening(back));
			frame();
			const OpeningId another = buildDoor(frontWall);
			set(another, DoorSetting::LockedClosed);
			frame();
			EXPECT_EQ(up, "") << "she has had no way out since";

			set(another, DoorSetting::Ordinary);
			frame();
			set(another, DoorSetting::LockedClosed);
			frame();
			EXPECT_EQ(up, "Ada");
		}

		// Doors take up a setting once time runs, so nobody is locked in, or let out, during a pause.
		TEST_F(LockedInWarningTest, NothingChangesInAPause) {
			settle("Ada", kInside);
			frame();
			auto& time = world.getSystem<ecs::TimeSystem>();
			time.setSpeed(ecs::GameSpeed::Paused);
			lockBoth();
			frame();
			EXPECT_EQ(up, "");
			time.setSpeed(ecs::GameSpeed::Normal);
			frame();
			ASSERT_EQ(up, "Ada");
			dismiss();

			time.setSpeed(ecs::GameSpeed::Paused);
			set(front, DoorSetting::Ordinary);
			frame();
			set(front, DoorSetting::LockedClosed);
			frame();
			time.setSpeed(ecs::GameSpeed::Normal);
			frame();
			EXPECT_EQ(up, "") << "unlocked and locked again in a pause let nobody out";
		}

		// A wall that changes in the frame leaves the detected rooms a version behind.
		TEST_F(LockedInWarningTest, AWallTakenDownLetsThemOut) {
			settle("Ada", kInside);
			lockBoth();
			frame();
			ASSERT_EQ(up, "Ada");
			const std::vector<construction::Opening> openings = walls.openings();
			SegmentId								 plain = construction::kInvalidSegment;
			for (const construction::WallSegment& wall : walls.segments()) {
				bool hasDoor = false;
				for (const construction::Opening& opening : openings) {
					hasDoor = hasDoor || opening.segment == wall.id;
				}
				plain = hasDoor ? plain : wall.id;
			}
			ASSERT_TRUE(walls.removeSegment(plain));
			warning.update(world, walls);
			EXPECT_EQ(up, "Ada") << "until the rooms are read again";
			frame();
			EXPECT_EQ(up, "");
		}

	} // namespace
} // namespace world_sim
