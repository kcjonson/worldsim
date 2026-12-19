#include "EntityPosition.h"

#include "World.h"
#include "components/Location.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

namespace ecs {

	namespace {

		const world::test::TestPoints at{world::test::origin()};

	} // namespace

	TEST(EntityPosition, SetsTheLocation) {
		World		   world;
		const EntityID entity = world.createEntity();
		setPosition(world, entity, at(12.0, -8.5));
		ASSERT_NE(world.getComponent<Location>(entity), nullptr);
		EXPECT_EQ(world.getComponent<Location>(entity)->point, at(12.0, -8.5));

		setPosition(world, entity, at(-3.25, 40.0));
		EXPECT_EQ(world.getComponent<Location>(entity)->point, at(-3.25, 40.0));
	}

	TEST(EntityPosition, KeepsAPlayFrameValueFarFromTheLanding) {
		World			world;
		const EntityID	entity = world.createEntity();
		const glm::vec2 far{-123456.78F, 98765.43F};
		setPosition(world, entity, playFramePoint(far));
		EXPECT_EQ(playFrameMeters(world.getComponent<Location>(entity)->point), far);
	}

} // namespace ecs
