// Where the player last saw a hunted creature (colony-orders.md, How a mark looks): its badge top follows it while it
// is in sight, holds while it is not, and stays unset until a colonist first sees it.

#include "HuntSightings.h"

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>

#include <gtest/gtest.h>

namespace world_sim {

	TEST(HuntSightings, TheTopFollowsWhileSeenHoldsWhileUnseenAndStaysUnsetUntilFirstSeen) {
		ecs::World					   world;
		worldview::TemplateBoundsCache boxes;
		const ecs::EntityID			   deer = world.createEntity();
		const world::WorldPoint		   firstAt = ecs::test::pointFromLanding({2.0F, 3.0F});
		const world::WorldPoint		   nextAt = ecs::test::pointFromLanding({6.0F, 1.0F});
		ecs::setPosition(world, deer, firstAt);
		world.addComponent<ecs::Appearance>(deer, ecs::Appearance{.defName = "Hunt_Sightings_Test_Deer"});
		const PlayerSight blind{.visible = [](world::WorldPoint) { return false; }};
		const PlayerSight seeing{};

		EXPECT_FALSE(followSighting(std::nullopt, world, deer, blind, boxes).has_value()) << "never seen: no top";

		const std::optional<world::WorldPoint> first = followSighting(std::nullopt, world, deer, seeing, boxes);
		ASSERT_TRUE(first.has_value());
		EXPECT_FLOAT_EQ(ecs::test::metersFromSheetZero(*first).x, 2.0F) << "over the box's middle, which a missing template puts at its feet";

		ecs::setPosition(world, deer, nextAt);
		const std::optional<world::WorldPoint> held = followSighting(first, world, deer, blind, boxes);
		EXPECT_EQ(held, first) << "out of sight, the top holds where it was last seen";
		const std::optional<world::WorldPoint> followed = followSighting(held, world, deer, seeing, boxes);
		ASSERT_TRUE(followed.has_value());
		EXPECT_FLOAT_EQ(ecs::test::metersFromSheetZero(*followed).x, 6.0F) << "back in sight, it follows";

		world.removeComponent<ecs::Appearance>(deer);
		EXPECT_EQ(followSighting(followed, world, deer, seeing, boxes), followed) << "nothing drawn: it holds";
		world.destroyEntity(deer);
		EXPECT_EQ(followSighting(followed, world, deer, seeing, boxes), followed) << "gone: it holds";
	}

} // namespace world_sim
