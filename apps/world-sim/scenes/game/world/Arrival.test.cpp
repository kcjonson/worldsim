#include "scenes/game/world/Arrival.h"

#include "scenes/game/ui/adapters/ItemLabel.h"

#include <assets/AssetRegistry.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/figure/VariedWardrobe.test.h>
#include <ecs/figure/WornRoll.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <cstdint>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace world_sim::test {

	// A crew's ids follow one another, with no garment's between them, so each one's looks are those of their place in it,
	// and each garment says what it is made of and whose it is.
	TEST(ArrivalTest, ACrewIsSpawnedBeforeAnyOfItIsDressed) {
		const std::filesystem::path	   assets = test_support::repoRoot() / "assets" / "world";
		const test_support::TempFolder folder("arrival");
		std::filesystem::copy(assets / "creatures" / "Human", folder.path() / "Human");
		std::filesystem::copy(assets / "garments", folder.path() / "garments", std::filesystem::copy_options::recursive);
		std::filesystem::copy(assets / "materials", folder.path() / "materials", std::filesystem::copy_options::recursive);
		ecs::test::writeVariedWardrobe(folder.path()); // so that one place's looks are not another's
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		registry.clear();
		registry.loadDefinitionsFromFolder(folder.path().string(), assets::AssetChecks::Authoring);
		const assets::AssetDefinition* human = registry.getDefinition("Human");
		ASSERT_TRUE(human != nullptr && human->figure != nullptr);
		const auto rolledFrom = [&](ecs::EntityID colonist) {
			std::mt19937 rng(static_cast<std::uint32_t>(colonist));
			return ecs::rollWorn(*human->figure, registry, rng);
		};

		ecs::World						  world;
		const std::vector<Arrival>		  crew{{.point = {}, .name = "Ada"}, {.point = {}, .name = "Bo"}, {.point = {}, .name = "Cy"}};
		const std::vector<ecs::EntityID> spawned = spawnDressed(world, crew, [&](const Arrival& arrival, ecs::WornLooks& clothes) {
			const ecs::EntityID colonist = world.createEntity();
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{arrival.name});
			world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
			clothes = rolledFrom(colonist);
			return colonist;
		});
		ASSERT_EQ(spawned.size(), crew.size());
		for (std::size_t i = 0; i < spawned.size(); ++i) {
			EXPECT_EQ(spawned[i], spawned[0] + i);
			EXPECT_EQ(world.getComponent<ecs::Colonist>(spawned[i])->name, crew[i].name);
			const ecs::Inventory& inventory = *world.getComponent<ecs::Inventory>(spawned[i]);
			EXPECT_FALSE(inventory.worn.empty());
			EXPECT_EQ(ecs::wornLooks(world, inventory), rolledFrom(spawned[i])) << crew[i].name;
			for (const ecs::ItemStack& garment : inventory.worn) {
				const std::string label = oneLine(itemName(world, registry, garment));
				EXPECT_TRUE(label.starts_with(registry.labelOf(garment.defName) + ", ") && label.ends_with(" (" + crew[i].name + "'s)")) << label;
			}
		}
		EXPECT_TRUE(ecs::uniqueItemFaults(world).empty());
		registry.clear();
	}

} // namespace world_sim::test
