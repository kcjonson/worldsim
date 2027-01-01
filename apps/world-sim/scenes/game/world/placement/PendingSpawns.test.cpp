#include "scenes/game/world/placement/PendingSpawns.h"

#include <ecs/ItemCounts.test.h>
#include <ecs/World.h>

#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Leaving the game with drops still queued ends their goods; nothing is left to land after.
TEST(PendingSpawnsTest, DropsQueuedWhenTheSceneEndsAreSpent) {
	ecs::World				 world;
	world_sim::PendingSpawns pending;
	pending.addCrate("Shelf", {});
	assets::AssetDefinition coat;
	coat.defName = "Coat";
	coat.itemProperties = assets::ItemProperties{};
	coat.itemProperties->stackSize = 1;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));
	ecs::Goods			coats = ecs::makeGoods(world, "Coat", 1);
	const ecs::EntityID item = coats.uniqueItems().front();
	pending.addDrop(std::move(coats), {}, {});
	pending.discard(world);
	EXPECT_FALSE(world.isAlive(item));
	assets::AssetRegistry::Get().clearDefinitions();

	int			landed = 0;
	const auto count = [&landed](auto&&...) { ++landed; };
	pending.land(count, count, count);
	EXPECT_EQ(landed, 0);
}

TEST(PendingSpawnsTest, LandsWhatWasQueuedInOrderAndOnce) {
	ecs::World				 world;
	world_sim::PendingSpawns pending;
	pending.addDrop(ecs::makeGoods(world, "Wood", 5), {}, {}, ecs::DropOrder::CloseFirst, /*keepsOffParts=*/true);
	pending.addCrate("Shelf", {});
	pending.addThing("Hole", {}, 3);

	std::vector<std::string> landed;
	for (int drain = 0; drain < 2; ++drain) {
		pending.land(
			[&](const std::string& crate, world::WorldPoint) { landed.push_back(crate); },
			[&](const std::string& thing, world::WorldPoint, std::uint32_t turnQuanta) { landed.push_back(thing + std::to_string(turnQuanta)); },
			[&](ecs::Goods goods, world::WorldPoint, world::WorldPoint, ecs::DropOrder order, bool keepsOffParts) {
				EXPECT_EQ(order, ecs::DropOrder::CloseFirst);
				EXPECT_TRUE(keepsOffParts);
				landed.push_back(goods.defName());
				EXPECT_EQ(ecs::unitsOf(std::move(goods)), 5U);
			}
		);
	}
	EXPECT_EQ(landed, (std::vector<std::string>{"Wood", "Shelf", "Hole3"}));
}
