// Where the player last saw a hunted creature (colony-orders.md, How a mark looks): its badge top follows it while it
// is in sight, holds while it is not, and stays unset until a colonist first sees it; a click finds a held badge, and
// only a held one, within the badge's own radius.

#include "HuntSightings.h"

#include "BadgeClusters.h"

#include <assets/AssetRegistry.h>
#include <assets/AssetRegistry.test.h>
#include <ecs/EntityPosition.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/MarkRegistry.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Movement.h>
#include <ecs/components/WildAnimal.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/rendering/DrawnFrame.test.h>
#include <world/rendering/TurnedView.test.h>

#include <gtest/gtest.h>

#include <algorithm>

namespace world_sim {

	namespace {
		const world::GroundTurn kGround = worldview::test::groundRound(ecs::test::kLanding);
		constexpr const char* kDeer = "Hunt_Sightings_Test_Deer";

		// A deer drawn from a real one-metre template, so its top stands over it and its box is cached.
		class HuntSightingsTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				folder.write(
					"Hunt_Sightings_Test_Deer/deer.svg",
					"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 60 100\"><path d=\"M15,20 L45,20 L45,95 L15,95 Z\" fill=\"#806040\"/></svg>"
				);
				folder.write(
					"Hunt_Sightings_Test_Deer/Hunt_Sightings_Test_Deer.xml",
					"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Hunt_Sightings_Test_Deer</defName><assetType>simple</assetType>"
					"<svgPath>deer.svg</svgPath><worldHeight>1.0</worldHeight></AssetDef></AssetDefinitions>"
				);
				assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();
				registry.loadDefinitionsFromFolder(folder.root.string(), assets::AssetChecks::Authoring);
				ASSERT_NE(registry.getDefinition(kDeer), nullptr);
			}

			void TearDown() override {
				ecs::GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

			ecs::EntityID deerAt(glm::vec2 at) {
				const ecs::EntityID deer = world.createEntity();
				ecs::setPosition(world, deer, ecs::test::pointFromLanding(at));
				world.addComponent<ecs::Appearance>(deer, ecs::Appearance{.defName = kDeer});
				world.addComponent<ecs::AgentRadius>(deer, ecs::AgentRadius{});
				world.addComponent<ecs::WildAnimal>(deer, ecs::WildAnimal{world.liveAnimals().nextLooseKey(ecs::test::kLanding.chunk())});
				worldview::test::showNow(world, movers);
				return deer;
			}

			[[nodiscard]] ecs::AnimalKey keyOf(ecs::EntityID deer) const { return world.getComponent<ecs::WildAnimal>(deer)->key; }

			void moveTo(ecs::EntityID deer, world::WorldPoint point) {
				ecs::setPosition(world, deer, point);
				worldview::test::showNow(world, movers);
			}

			assets::TempAssetFolder		   folder;
			ecs::World					   world;
			worldview::DrawnMovers		   movers;
			worldview::TemplateBoundsCache boxes;
			const PlayerSight			   blind{.visible = [](world::WorldPoint) { return false; }};
			const PlayerSight			   seeing{};
		};
	} // namespace

	TEST_F(HuntSightingsTest, TheTopFollowsWhileSeenHoldsWhileUnseenAndStaysUnsetUntilFirstSeen) {
		const ecs::EntityID deer = deerAt({2.0F, 3.0F});

		EXPECT_FALSE(followSighting(std::nullopt, world, movers, deer, blind, boxes, kGround).has_value()) << "never seen: no top";

		const std::optional<world::WorldPoint> first = followSighting(std::nullopt, world, movers, deer, seeing, boxes, kGround);
		ASSERT_TRUE(first.has_value());
		EXPECT_NEAR(ecs::test::metersFromLanding(*first).x, 2.0F, 0.01F) << "over the middle of its box";
		EXPECT_LT(ecs::test::metersFromLanding(*first).y, 3.0F - 0.25F) << "its top, above where it stands";

		const world::WorldPoint byThePole = world::test::pointAt(worldview::test::kTurningPlace);
		moveTo(deer, byThePole);
		world::GroundTurn quarterTurn;
		quarterTurn.setMiddle(worldview::test::middleTurning(byThePole, 90.0));
		const std::optional<world::WorldPoint> turned = followSighting(std::nullopt, world, movers, deer, seeing, boxes, quarterTurn);
		ASSERT_TRUE(turned.has_value());
		EXPECT_LT(world::offset(byThePole, *turned).x, -0.25F) << "in a view with west at the top, it stands up the screen still";
		EXPECT_NEAR(world::offset(byThePole, *turned).y, 0.0F, 0.01F);

		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const uint32_t		   templateId = registry.templateId(kDeer, {});
		const cedar::Rect	   cached = boxes.bounds(registry, templateId);
		EXPECT_GT(cached.height, 0.5F) << "the box read for the top is the template's, kept by its id";
		EXPECT_EQ(cached.height, worldview::templateBounds(registry.templateRecord(templateId).mesh).height);

		moveTo(deer, ecs::test::pointFromLanding({6.0F, 1.0F}));
		const std::optional<world::WorldPoint> held = followSighting(first, world, movers, deer, blind, boxes, kGround);
		EXPECT_EQ(held, first) << "out of sight, the top holds where it was last seen";
		const std::optional<world::WorldPoint> followed = followSighting(held, world, movers, deer, seeing, boxes, kGround);
		ASSERT_TRUE(followed.has_value());
		EXPECT_NEAR(ecs::test::metersFromLanding(*followed).x, 6.0F, 0.01F) << "back in sight, it follows";

		world.removeComponent<ecs::Appearance>(deer);
		EXPECT_EQ(followSighting(followed, world, movers, deer, seeing, boxes, kGround), followed) << "nothing drawn: it holds";
		world.destroyEntity(deer);
		EXPECT_EQ(followSighting(followed, world, movers, deer, seeing, boxes, kGround), followed) << "gone: it holds";
	}

	// A click finds a held badge within the badge's radius of where it draws (its lift above the held top), nearest
	// first, whether its deer is simulated or not; not a badge over a deer in sight, which selection finds by the deer itself,
	// nor one over a dead deer, whose mark its kill took off.
	TEST_F(HuntSightingsTest, AClickFindsAHeldBadgeWithinItsRadiusAndNoOtherNearestFirst) {
		// At 64 px a metre and a 12 px badge radius, 0.1 m is about 6 px: every deer's badge is within reach of the first's.
		const ecs::EntityID	 nearDeer = deerAt({0.0F, 0.0F});
		const ecs::EntityID	 takenOut = deerAt({0.07F, 0.0F});
		const ecs::EntityID	 deadDeer = deerAt({0.05F, 0.0F});
		const ecs::AnimalKey near = keyOf(nearDeer);
		const ecs::AnimalKey beside = keyOf(deerAt({0.1F, 0.0F}));
		const ecs::AnimalKey inSight = keyOf(deerAt({-0.1F, 0.0F}));
		const ecs::AnimalKey away = keyOf(takenOut);
		const ecs::AnimalKey dead = keyOf(deadDeer);
		ecs::MarkRegistry	 marks;
		for (const ecs::AnimalKey& deer : {near, beside, inSight, away, dead}) {
			marks.markCreature({.index = 0}, deer, 0, ecs::test::pointFromLanding({0.0F, 0.0F}), 0.0);
		}
		HuntSightings sightings;
		sightings.update(world, movers, marks, seeing, boxes, kGround);
		// Only the deer at -0.1 is still in sight; the others walked off out of sight, one is simulated no more, and one died.
		const world::WorldPoint inSightAt = ecs::test::pointFromLanding({-0.1F, 0.0F});
		const PlayerSight		partly{.visible = [&](world::WorldPoint point) { return point == inSightAt; }};
		world.destroyEntity(takenOut);
		world.destroyEntity(deadDeer);
		marks.settle(dead);
		moveTo(nearDeer, ecs::test::pointFromLanding({50.0F, 0.0F}));
		sightings.update(world, movers, marks, partly, boxes, kGround);

		world::WorldCamera camera;
		camera.setCenter(ecs::test::pointFromLanding({0.0F, 0.0F}));
		camera.setZoom(4.0F);
		constexpr float	  kUiScale = 1.5F;
		const BadgeScreen screen{.camera = camera, .viewportW = 1000, .viewportH = 1000, .pixelsPerMeter = 16.0F, .uiScale = kUiScale};
		const auto		  badgeOf = [&](const ecs::AnimalKey& deer) {
			   const cedar::Vec2 top = camera.worldToScreen(*sightings.lastSeen(deer), 1000, 1000, 16.0F);
			   return glm::vec2(top.x, top.y - badgeLiftPx(kUiScale));
		};

		const glm::vec2 atNear = badgeOf(near);
		EXPECT_EQ(sightings.heldBadgesUnder(atNear, screen, world, movers, partly), (std::vector{near, away, beside}))
			<< "nearest first; the one in sight and the dead one are not";

		const auto finds = [&](glm::vec2 at) {
			const std::vector<ecs::AnimalKey> found = sightings.heldBadgesUnder(at, screen, world, movers, partly);
			return std::ranges::find(found, near) != found.end();
		};
		EXPECT_TRUE(finds(atNear + glm::vec2(0.0F, -badgeRadiusPx(kUiScale) * 0.9F))) << "inside the plate's edge";
		EXPECT_FALSE(finds(atNear + glm::vec2(0.0F, -badgeRadiusPx(kUiScale) * 1.1F))) << "past the plate's edge";
		EXPECT_FALSE(finds(atNear + glm::vec2(0.0F, badgeLiftPx(kUiScale)))) << "on the top itself: the badge stands its lift above it";
	}

	// With the picture behind the simulation, a deer shows only while both where it is drawn and where it stands are in
	// sight. The badge is over it as drawn, holds over where it was truly seen last, and is clicked where it is.
	TEST_F(HuntSightingsTest, ABadgeIsWhereItsDeerIsDrawn) {
		const ecs::EntityID	 deer = deerAt({0.0F, 0.0F});
		const ecs::AnimalKey animal = keyOf(deer);
		const double		 before = movers.latest();
		world.addComponent<ecs::Velocity>(deer, ecs::Velocity{{1.0F, 0.0F}});
		ecs::setPosition(world, deer, ecs::test::pointFromLanding({1.0F, 0.0F}));
		movers.record(world, 1.0);
		movers.showAt(before);
		ecs::MarkRegistry marks;
		marks.markCreature({.index = 0}, animal, 0, ecs::placeOf(world, deer), 0.0);
		const PlayerSight onlyDrawn{.visible = [](world::WorldPoint point) { return ecs::test::metersFromLanding(point).x < 0.5F; }};
		const PlayerSight onlyTrue{.visible = [](world::WorldPoint point) { return ecs::test::metersFromLanding(point).x > 0.5F; }};
		HuntSightings	  sightings;
		for (const PlayerSight& half : {onlyDrawn, onlyTrue}) {
			EXPECT_FALSE(half.seesCreature(world, movers, deer));
			sightings.update(world, movers, marks, half, boxes, kGround);
			EXPECT_FALSE(sightings.lastSeen(animal).has_value());
		}
		EXPECT_TRUE(seeing.seesCreature(world, movers, deer));
		sightings.update(world, movers, marks, seeing, boxes, kGround);
		ASSERT_TRUE(sightings.lastSeen(animal).has_value());
		EXPECT_NEAR(ecs::test::metersFromLanding(*sightings.lastSeen(animal)).x, 0.0F, 0.01F) << "over it as drawn";

		sightings.update(world, movers, marks, onlyDrawn, boxes, kGround);
		EXPECT_NEAR(ecs::test::metersFromLanding(*sightings.lastSeen(animal)).x, 1.0F, 0.01F) << "where it was when last in sight";
		world::WorldCamera camera;
		camera.setCenter(ecs::test::kLanding);
		camera.setZoom(4.0F);
		const BadgeScreen screen{.camera = camera, .viewportW = 1000, .viewportH = 1000, .pixelsPerMeter = 16.0F, .uiScale = 1.0F};
		const cedar::Vec2 top = camera.worldToScreen(*sightings.lastSeen(animal), 1000, 1000, 16.0F);
		const glm::vec2	  badge(top.x, top.y - badgeLiftPx(1.0F));
		EXPECT_EQ(sightings.heldBadgesUnder(badge, screen, world, movers, onlyDrawn), std::vector{animal});
		const glm::vec2 asDrawn = badge - glm::vec2(64.0F, 0.0F);
		EXPECT_TRUE(sightings.heldBadgesUnder(asDrawn, screen, world, movers, onlyDrawn).empty());
	}

} // namespace world_sim
