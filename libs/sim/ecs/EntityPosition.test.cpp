#include "EntityPosition.h"

#include "World.h"
#include "components/Location.h"
#include "components/Transform.h"

#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

namespace ecs {

	namespace {

		const world::test::TestPoints at{world::test::origin()};

	} // namespace

	TEST(EntityPosition, SetsTheLocationAndItsPlayFramePosition) {
		World		   world;
		const EntityID entity = world.createEntity();
		setPosition(world, entity, at(12.0, -8.5));
		ASSERT_NE(world.getComponent<Location>(entity), nullptr);
		ASSERT_NE(world.getComponent<Position>(entity), nullptr);
		EXPECT_EQ(world.getComponent<Location>(entity)->point, at(12.0, -8.5));
		EXPECT_EQ(world.getComponent<Position>(entity)->value, glm::vec2(12.0F, -8.5F));

		setPosition(world, entity, glm::vec2{-3.25F, 40.0F});
		EXPECT_EQ(world.getComponent<Location>(entity)->point, at(-3.25, 40.0));
		EXPECT_EQ(world.getComponent<Position>(entity)->value, glm::vec2(-3.25F, 40.0F));
		EXPECT_FALSE(findPositionOffLocation(world).has_value());
	}

	TEST(EntityPosition, KeepsAPlayFrameValueFarFromTheLanding) {
		World			world;
		const EntityID	entity = world.createEntity();
		const glm::vec2 far{-123456.78F, 98765.43F};
		setPosition(world, entity, far);
		EXPECT_EQ(world.getComponent<Position>(entity)->value, far);
		EXPECT_EQ(
			playFramePoint(playFrameMeters(world.getComponent<Location>(entity)->point)), world.getComponent<Location>(entity)->point
		);
	}

	TEST(EntityPosition, FindsAPositionWrittenPastSetPosition) {
		World		   world;
		const EntityID entity = world.createEntity();
		setPosition(world, entity, glm::vec2{1.0F, 2.0F});
		world.getComponent<Position>(entity)->value.x += 0.5F;
		EXPECT_EQ(findPositionOffLocation(world), entity);
	}

	TEST(EntityPosition, FindsAPositionOrLocationAlone) {
		World		   world;
		const EntityID positioned = world.createEntity();
		world.addComponent<Position>(positioned, Position{{1.0F, 2.0F}});
		EXPECT_EQ(findPositionOffLocation(world), positioned);

		World		   other;
		const EntityID located = other.createEntity();
		other.addComponent<Location>(located, Location{at(1.0, 2.0)});
		EXPECT_EQ(findPositionOffLocation(other), located);
	}

} // namespace ecs
