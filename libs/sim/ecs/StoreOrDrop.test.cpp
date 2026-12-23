#include "StoreOrDrop.h"

#include "EntityPosition.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/StorageConfiguration.h"
#include "components/Transform.h"
#include "components/WorkQueue.h"

#include "assets/AssetRegistry.h"

#include "ItemCounts.test.h"

#include <gtest/gtest.h>
#include <ecs/LandingPoints.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

using namespace ecs;

namespace {

	class StoreOrDropTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			assets::AssetDefinition wood;
			wood.defName = "Wood";
			wood.label = "Wood";
			wood.handsRequired = 2;
			wood.category = assets::ItemCategory::RawMaterial;
			wood.itemProperties = assets::ItemProperties{};
			wood.itemProperties->stackSize = 40;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(wood));
		}

		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		EntityID createStorageContainer(glm::vec2 position) {
			const EntityID container = world.createEntity();
			ecs::setPosition(world, container, kLanding + position);
			Inventory store;
			store.maxCapacity = 4;
			world.addComponent<Inventory>(container, std::move(store));
			world.addComponent<StorageConfiguration>(container, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));
			return container;
		}

		World world;
	};

} // namespace

// A configured max below the physical room is what the storage container takes; a category it doesn't accept is 0.
TEST_F(StoreOrDropTest, StorageRoomForClampsToConfiguredMax) {
	StorageConfiguration config;
	config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .maxAmount = 10});
	Inventory store;
	store.maxCapacity = 2;
	addItem(store, "Wood", 3);
	ASSERT_EQ(store.addableCount("Wood"), 77U) << "37 left in the stack + one free slot of 40";

	EXPECT_EQ(storageRoomFor(world, config, store, "Wood", assets::ItemCategory::RawMaterial), 7U);
	EXPECT_EQ(storageRoomFor(world, config, store, "Wood", assets::ItemCategory::Food), 0U);
}

// A crafting station in reach only takes its recipe's bill, so store-first passes it for the storage container.
TEST_F(StoreOrDropTest, SkipsCraftingStationInReach) {
	const EntityID station = createStorageContainer({0.3F, 0.0F});
	world.addComponent<WorkQueue>(station, WorkQueue{});
	const EntityID container = createStorageContainer({1.2F, 0.0F});

	int		 dropCalls = 0;
	uint32_t stored = storeOrDrop(
		world, GoodsForTest::of("Wood", 5), fromLanding(0.0F, 0.0F),
		countedDrops([&](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) { ++dropCalls; })
	);

	EXPECT_EQ(stored, 5U);
	EXPECT_EQ(world.getComponent<Inventory>(station)->getQuantity("Wood"), 0U);
	EXPECT_EQ(world.getComponent<Inventory>(container)->getQuantity("Wood"), 5U);
	EXPECT_EQ(dropCalls, 0);
}
