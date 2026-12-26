#include "ResourcesAdapter.h"

#include <assets/AssetRegistry.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/StorageConfiguration.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <string>
#include <vector>

namespace world_sim::adapters {

	// The Storage panel has a row for each cloth a garment is there in, summed over the storage containers.
	TEST(ResourcesAdapterTest, AGarmentIsARowForEachClothItIsThereIn) {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		registry.clear();
		for (const char* folder : {"garments", "materials"}) {
			registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / folder).string(), assets::AssetChecks::Authoring);
		}
		ecs::World world;
		const auto store = [&](const std::vector<std::string>& cloths) {
			const ecs::EntityID box = world.createEntity();
			world.addComponent<ecs::Location>(box);
			world.addComponent<ecs::StorageConfiguration>(box);
			auto& inventory = world.addComponent<ecs::Inventory>(box, ecs::Inventory::createForStorage());
			for (const std::string& cloth : cloths) {
				ASSERT_TRUE(inventory.addItem(ecs::makeGoods(world, "Shirt", 1, cloth)).empty());
			}
		};
		store({"MaterialOne", "MaterialTwo"});
		store({"MaterialOne"});

		const StorageResourcesData data = getStorageResources(world, registry);
		EXPECT_EQ(data.containerCount, 2U);
		EXPECT_EQ(
			data.rows, (std::vector<ResourceRowData>{
						   {.key = "Shirt.MaterialOne", .displayName = "Shirt, Material One", .count = 2},
						   {.key = "Shirt.MaterialTwo", .displayName = "Shirt, Material Two", .count = 1},
					   })
		);
		registry.clear();
	}

} // namespace world_sim::adapters
