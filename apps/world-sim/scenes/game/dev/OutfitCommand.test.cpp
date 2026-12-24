// /api/dev/outfit: ticking places in an outfit by name.

#include "scenes/game/dev/OutfitCommand.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyClothing.h>
#include <ecs/World.h>
#include <ecs/components/Colonist.h>
#include <outfits/ClothingConditions.h>
#include <outfits/ColonyOutfits.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <cstddef>
#include <optional>

namespace world_sim::test {

	TEST(OutfitCommand, TicksEachPlaceInTheOutfitOfThatNameOrSaysWhichIsNone) {
		using Slot = assets::ClothingSlot;
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		registry.clear();
		registry.loadDefinitionsFromFolder(
			(test_support::repoRoot() / "assets" / "world" / "garments").string(), assets::AssetChecks::Authoring
		);
		const outfits::ClothingConditions conditions{};
		ecs::World						  world;
		ecs::setUpColonyOutfits(world, conditions);
		const ecs::EntityID ada = world.createEntity();
		world.addComponent<ecs::Colonist>(ada, ecs::Colonist{"Ada"});
		const outfits::ColonyOutfits& colony = *ecs::colonyOutfits(world);

		EXPECT_EQ(tickOutfit(world, "Winter", "Outerwear/Coats/LongCoat,Head/Hats", ada), "outfit: no 'Head/Hats' in the trees of types");
		EXPECT_TRUE(colony.outfits().empty());

		EXPECT_EQ(tickOutfit(world, "Winter", "Outerwear/Coats/LongCoat", ada), "");
		EXPECT_EQ(tickOutfit(world, "Winter", "Head/Nothing", std::nullopt), "");
		ASSERT_EQ(colony.outfits().size(), 1U);
		const outfits::Outfit& winter = colony.outfits()[0];
		EXPECT_EQ(colony.clothingOf(ada).assigned, winter.id);
		const outfits::TypeTicks& outerwear = winter.slots[static_cast<std::size_t>(Slot::Outerwear)];
		EXPECT_EQ(outerwear.stateOf({.branches = {"Coats"}, .garment = "LongCoat"}), outfits::TickState::Ticked);
		EXPECT_EQ(outerwear.stateOf({.branches = {"Jackets"}, .garment = {}}), outfits::TickState::Unticked);
		EXPECT_TRUE(winter.slots[static_cast<std::size_t>(Slot::Head)].nothing());
		registry.clear();
	}

} // namespace world_sim::test
