#include "LockMarks.h"

#include "BaseShader.h"
#include "scenes/game/world/PlayerVisibilityFixture.test.h"

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <cedar/backend/NullBackend.h>
#include <cedar/primitives/Primitives.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/OpeningGeometry.h>
#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/systems/DoorSystem.h>
#include <theme/Icons.h>

#include <memory>
#include <numbers>
#include <vector>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace {

	using construction::DoorSetting;
	using construction::OpeningId;
	using world_sim::LockMarks;
	using world_sim::testing::kPixelsPerMeter;
	using world_sim::testing::kViewportHeight;
	using world_sim::testing::kViewportWidth;
	using worldview::WallLook;

	constexpr float kZoom = 10.0F; // the farthest out a door has one
	constexpr float kDensity = kPixelsPerMeter * kZoom;
	constexpr float kTolerance = 0.2F; // px

	class LockMarksTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::ConstructionRegistry::Get().clear();
			ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(test_support::repoRoot() / "assets" / "config", assets::kViewConfigFile));
			doors = &seen.world.registerSystem<ecs::DoorSystem>();
			doors->setConstructionWorld(&walls);
			seen.vision.setConstructionWorld(&walls);
			seen.visibility.setConstructionWorld(&walls);
			seen.camera.setZoom(kZoom);
		}
		void TearDown() override { assets::ConstructionRegistry::Get().clear(); }

		// A door in the middle of a wall of its own, from `from` to `to` (mm).
		OpeningId doorIn(geometry::Vec2i64 from, geometry::Vec2i64 to) {
			const construction::SegmentCommitResult wall = walls.commitSegment(
				construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, walls.version()
			);
			EXPECT_TRUE(wall.ok());
			EXPECT_TRUE(walls.setSegmentState(wall.id, construction::FoundationState::Built));
			const OpeningId door = walls.addOpening(wall.id, 0.5F, "Door", "Wood", "Regular");
			EXPECT_TRUE(walls.setOpeningState(door, construction::FoundationState::Built));
			return door;
		}

		void lock(OpeningId door) { ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::LockedClosed)); }

		[[nodiscard]] LockMarks::View view(WallLook look, float uiScale = 1.0F) {
			return {
				.world = seen.world,
				.construction = walls,
				.camera = seen.camera,
				.viewportWidth = kViewportWidth,
				.viewportHeight = kViewportHeight,
				.pixelsPerMeter = kPixelsPerMeter,
				.uiScale = uiScale,
				.look = look,
			};
		}

		std::vector<OpeningId> marked() {
			std::vector<OpeningId> ids;
			for (const LockMarks::Mark& mark : marks.marksIn(view(WallLook::ShortWalls))) {
				ids.push_back(mark.door);
			}
			return ids;
		}

		// The one mark's middle, in metres from the middle of the view, where the door stands.
		glm::vec2 placeOfTheOne(WallLook look) {
			const std::vector<LockMarks::Mark>& shown = marks.marksIn(view(look));
			EXPECT_EQ(shown.size(), 1U);
			if (shown.empty()) {
				return {};
			}
			return glm::vec2(shown.front().centre.x - kViewportWidth * 0.5F, shown.front().centre.y - kViewportHeight * 0.5F) / kDensity;
		}

		world_sim::testing::SeenWorld	seen;
		construction::ConstructionWorld walls;
		ecs::DoorSystem*				doors = nullptr;
		LockMarks						marks;
	};

	TEST_F(LockMarksTest, ALockedDoorHasOneOnceBuiltAndWhereItHasBeenSeen) {
		const OpeningId door = doorIn({-3000, 0}, {3000, 0});
		const OpeningId unseen = doorIn({52000, 0}, {58000, 0});
		EXPECT_TRUE(marked().empty());
		lock(door);
		lock(unseen);
		EXPECT_EQ(marked(), std::vector<OpeningId>{door});
		seen.camera.setCenter(ecs::test::pointFromLanding({55.0F, 0.0F}));
		EXPECT_TRUE(marked().empty()) << "never seen";
		seen.visibility.setRevealed(true);
		EXPECT_EQ(marked(), std::vector<OpeningId>{unseen}) << "with player visibility off";
		seen.visibility.setRevealed(false);
		seen.camera.setCenter(ecs::test::pointFromLanding({0.0F, 0.0F}));

		ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::AlwaysOpen));
		EXPECT_TRUE(marked().empty());
		lock(door);
		ASSERT_TRUE(walls.setOpeningState(door, construction::FoundationState::Blueprint));
		EXPECT_TRUE(marked().empty()) << "a blueprint";
	}

	// A door last seen open and locked with nobody looking says nothing of it until somebody sees it shut.
	TEST_F(LockMarksTest, ADoorLastSeenOpenHasNoneUntilItIsSeenShut) {
		const OpeningId door = doorIn({-3000, 0}, {3000, 0});
		ASSERT_TRUE(walls.setDoorSetting(door, DoorSetting::AlwaysOpen));
		const ecs::EntityID watcher = seen.addColonist({0.0F, 3.0F}, 10.0F);
		seen.look();
		ASSERT_TRUE(ecs::PlayerVisibilitySystem::showsDoorOpen(seen.world, door));

		ecs::setPosition(seen.world, watcher, ecs::test::pointFromLanding({0.0F, 30.0F}));
		seen.look();
		lock(door);
		seen.look();
		ASSERT_FALSE(doors->stateOf(door).value().isOpen);
		EXPECT_TRUE(marked().empty()) << "last seen open";

		ecs::setPosition(seen.world, watcher, ecs::test::pointFromLanding({0.0F, 3.0F}));
		seen.look();
		EXPECT_EQ(marked(), std::vector<OpeningId>{door});
	}

	// Short walls: the leaf's top. Full height: its face, half way up the door, on the side toward the viewer; or the top of
	// the wall over it, 2.5 m up, where the wall runs up the screen.
	TEST_F(LockMarksTest, ItIsOnTheLeafOrOverItOnTheWall) {
		const float wallHeight = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		const float head = assets::ConstructionRegistry::Get().getOpeningType("Door")->headMeters;
		const assets::ViewConfig& config = assets::GameViewConfig::Get().config();
		const auto				  expectAt = [&](WallLook look, glm::vec2 expected) {
			   const glm::vec2 place = placeOfTheOne(look);
			   EXPECT_NEAR(place.x, expected.x, kTolerance / kDensity);
			   EXPECT_NEAR(place.y, expected.y, kTolerance / kDensity);
		};
		struct Case {
			const char*		  name;
			geometry::Vec2i64 end; // of a wall through the middle of the view, from the point opposite
			glm::vec2		  outward; // of the face that shows, square to the wall; y down the screen
			bool			  isFaceShown;
		};
		const float slanted = std::numbers::sqrt2_v<float> / 2.0F;
		for (const Case& wall : {Case{"across", {3000, 0}, {0.0F, 1.0F}, true},
								 Case{"slanted", {3000, 3000}, {-slanted, slanted}, true},
								 Case{"slanted the other way", {-3000, 3000}, {slanted, slanted}, true},
								 Case{"up the screen", {0, 3000}, {}, false}}) {
			SCOPED_TRACE(wall.name);
			walls = construction::ConstructionWorld{};
			marks = LockMarks{};
			const OpeningId door = doorIn({-wall.end.x, -wall.end.y}, wall.end);
			lock(door);
			const float halfThickness = static_cast<float>(construction::openingHalfThicknessMm(*walls.getOpening(door))) / 1000.0F;
			ASSERT_GT(halfThickness, 0.0F);
			ASSERT_GT(halfThickness * slanted * kDensity, 2.0F * kTolerance) << "too thin for the test to tell the face from the middle";
			expectAt(WallLook::ShortWalls, {0.0F, -wallHeight * config.walls.shortLift});
			expectAt(
				WallLook::FullHeight,
				wall.isFaceShown ? wall.outward * halfThickness - glm::vec2(0.0F, head * 0.5F * config.heightRatio)
								 : glm::vec2(0.0F, -wallHeight * config.heightRatio)
			);
		}
	}

	TEST_F(LockMarksTest, ItIsVerySmallAndOnlyUpClose) {
		lock(doorIn({-3000, 0}, {3000, 0}));
		const auto sizeAt = [&](float zoom, float uiScale) {
			seen.camera.setZoom(zoom);
			const std::vector<LockMarks::Mark>& shown = marks.marksIn(view(WallLook::ShortWalls, uiScale));
			return shown.size() == 1 ? shown.front().size : 0.0F;
		};
		for (const float zoom : world::kZoomLevels) {
			EXPECT_FLOAT_EQ(sizeAt(zoom, 1.0F), zoom < kZoom ? 0.0F : 10.0F) << "zoom " << zoom;
		}
		EXPECT_FLOAT_EQ(sizeAt(20.0F, 1.5F), 15.0F);
	}

	TEST_F(LockMarksTest, ItDrawsThePadlockAndNothingWithNoneLocked) {
		cedar::Primitives::init(std::make_unique<cedar::backend::NullBackend>(), base_shader::source());
		cedar::Primitives::setViewport(kViewportWidth, kViewportHeight);
		const OpeningId door = doorIn({-3000, 0}, {3000, 0});
		{
			sitka::IconService icons;
			ASSERT_TRUE(icons.add(theme::iconAtlas()));
			const sitka::Theme look;
			const auto		   drawn = [&] {
				cedar::Primitives::beginFrameStats();
				cedar::Primitives::beginFrame();
				marks.render(view(WallLook::ShortWalls), icons, look);
				cedar::Primitives::endFrame();
				return cedar::Primitives::getStats().instanceCount;
			};
			EXPECT_EQ(drawn(), 0U);
			lock(door);
			EXPECT_EQ(drawn(), 2U) << "the padlock and its rim";
		}
		cedar::Primitives::shutdown();
	}

} // namespace
