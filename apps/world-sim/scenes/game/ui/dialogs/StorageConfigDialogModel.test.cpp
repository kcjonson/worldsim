// The storage dialog's rule edits reach the storage container list colonists' chains read.

#include "StorageConfigDialogModel.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ColonyMembership.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/AIDecisionSystem.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <utility>

namespace world_sim {
	namespace {

		constexpr const char* kStone = "Test_DialogStone";
		constexpr const char* kStorageContainer = "Test_DialogStorageContainer";

		class StorageConfigDialogModelTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				auto&					registry = assets::AssetRegistry::Get();
				assets::AssetDefinition stone;
				stone.defName = kStone;
				stone.label = kStone;
				stone.category = assets::ItemCategory::RawMaterial;
				stone.capabilities.carryable = assets::CarryableCapability{1};
				stone.itemProperties = assets::ItemProperties{};
				stone.itemProperties->stackSize = 50;
				registry.registerTestDefinition(std::move(stone));
				assets::AssetDefinition containerDef;
				containerDef.defName = kStorageContainer;
				containerDef.label = kStorageContainer;
				containerDef.capabilities.storage = assets::StorageCapability{};
				registry.registerTestDefinition(std::move(containerDef));

				world.registerSystem<ecs::AIDecisionSystem>(registry, assets::RecipeRegistry::Get(), ecs::testing::shippedActions(), 7U);
				container = world.createEntity();
				world.addComponent<ecs::Position>(container, ecs::Position{{0.0F, 0.0F}});
				world.addComponent<ecs::Appearance>(container, ecs::Appearance{kStorageContainer});
				ecs::Inventory inventory = ecs::Inventory::createForStorage();
				inventory.addItem(kStone, 4);
				world.addComponent<ecs::Inventory>(container, std::move(inventory));
				world.addComponent<ecs::StorageConfiguration>(container, ecs::StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));

				const ecs::EntityID colonist = world.createEntity();
				ecs::Memory			memory;
				memory.rememberWorldEntity({0.0F, 0.0F}, registry.getDefNameId(kStorageContainer), static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Storage)));
				world.addComponent<ecs::Memory>(colonist, std::move(memory));
				ecs::joinColony(world, colonist);

				model.setContainer(container, kStorageContainer);
				ASSERT_EQ(model.refresh(world, registry), StorageConfigDialogModel::UpdateType::Full);
				model.selectItem(kStone);
			}

			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			/// The priority the storage container list gives the storage container's stones.
			[[nodiscard]] ecs::StoragePriority listedPriority() {
				uint64_t stamp = 0;
				for (const queries::KnownStorageContainer& known : world.getSystem<ecs::AIDecisionSystem>().storageContainers(stamp)) {
					if (known.storageContainer == container) {
						return static_cast<ecs::StoragePriority>(known.priority);
					}
				}
				ADD_FAILURE() << "the storage container list has no entry for the storage container";
				return ecs::StoragePriority::Low;
			}

			ecs::World				 world;
			ecs::EntityID			 container = ecs::kInvalidEntity;
			StorageConfigDialogModel model;
		};

		TEST_F(StorageConfigDialogModelTest, EveryRuleEditReachesTheStorageContainerList) {
			ASSERT_EQ(listedPriority(), ecs::StoragePriority::Medium);

			model.setPriority(ecs::StoragePriority::High);
			ASSERT_TRUE(model.addRule(world));
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::High) << "a rule naming the item";

			model.removeRule(world, 0);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Low) << "a rule removed";

			ASSERT_TRUE(model.addCategoryWildcard(world));
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Medium) << "a category wildcard";

			model.removeAllRules(world);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Low) << "every rule removed";

			model.addAllCategories(world);
			EXPECT_EQ(listedPriority(), ecs::StoragePriority::Medium) << "every category accepted";
		}

	} // namespace
} // namespace world_sim
