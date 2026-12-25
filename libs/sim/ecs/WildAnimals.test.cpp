// Loading and spawning: every creature but the human is wild, with its own walk and sight.

#include "WildAnimals.h"

#include "ColonyMembership.h"
#include "World.h"
#include "components/Memory.h"
#include "components/Mood.h"
#include "components/Movement.h"
#include "components/WildAnimal.h"

#include <world/coordinates/WorldPointTestSupport.h>
#include <gtest/gtest.h>

#include <string>

namespace ecs::test {

	TEST(WildAnimalsTest, LoadsEveryCreatureButTheHumanAndSpawnsOnlyThose) {
		assets::EntryLibrary library;
		library.creatures.push_back(assets::CreatureEntry{.name = "RedDeer", .walkSpeed = 1.4F, .sightRadius = 12.0F});
		library.creatures.push_back(assets::CreatureEntry{.name = std::string(kHumanDefinition), .mood = true});
		WildAnimals animals;
		ASSERT_TRUE(animals.load(library).empty());
		EXPECT_TRUE(animals.isWild("RedDeer"));
		EXPECT_FALSE(animals.isWild(kHumanDefinition));
		EXPECT_FALSE(animals.isWild("Wolf"));

		World					world;
		const world::WorldPoint at = world::test::origin();
		EXPECT_EQ(animals.spawn(world, "Wolf", at), kInvalidEntity);
		EXPECT_EQ(animals.spawn(world, kHumanDefinition, at), kInvalidEntity);
		const EntityID deer = animals.spawn(world, "RedDeer", at);
		ASSERT_NE(deer, kInvalidEntity);
		EXPECT_TRUE(world.hasComponent<WildAnimal>(deer));
		EXPECT_FALSE(world.hasComponent<Mood>(deer));
		EXPECT_FLOAT_EQ(world.getComponent<MovementTarget>(deer)->speed, 1.4F) << "the creature's walkSpeed";
		EXPECT_FLOAT_EQ(world.getComponent<Memory>(deer)->sightRadius, 12.0F) << "the creature's sightRadius";
	}

} // namespace ecs::test
