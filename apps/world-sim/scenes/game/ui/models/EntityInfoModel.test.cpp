#include "scenes/game/ui/models/EntityInfoModel.h"

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>
#include <ecs/EntityPosition.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/ConstructionSystem.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <variant>
#include <vector>

using world_sim::EntityInfoModel;

// GameScene hands the model a live selection (LiveSelection.h), so a thing that went reaches it as no selection.
TEST(EntityInfoModelTest, TheEndOfASelectionHidesThePanelOnce) {
	ecs::World		world;
	EntityInfoModel model;
	const worldview::DrawnMovers movers;
	const auto		refresh = [&](const world_sim::Selection& selection) {
		 return model.refresh(
			 selection, world, movers, assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), EntityInfoModel::Callbacks{}, 0.0
		 );
	};
	EXPECT_EQ(refresh(world_sim::NoSelection{}), EntityInfoModel::UpdateType::None);
	EXPECT_EQ(
		refresh(world_sim::WorldEntitySelection{.defName = "Test_InfoModelTree", .point = world::test::origin()}), EntityInfoModel::UpdateType::Show
	);
	EXPECT_TRUE(model.isVisible());
	EXPECT_EQ(refresh(world_sim::NoSelection{}), EntityInfoModel::UpdateType::Hide);
	EXPECT_FALSE(model.isVisible());
	EXPECT_EQ(refresh(world_sim::NoSelection{}), EntityInfoModel::UpdateType::None);
}

TEST(EntityInfoModelTest, AStationIsMovedFromItsPanelAsFurnitureIs) {
	ecs::World			world;
	const ecs::EntityID station = world.createEntity();
	world.addComponent<ecs::WorkQueue>(station);
	EntityInfoModel				 model;
	const worldview::DrawnMovers movers;
	int							 moves = 0;
	EntityInfoModel::Callbacks	 callbacks;
	callbacks.onMoveFurniture = [&moves] { ++moves; };
	const world_sim::Selection selection = world_sim::CraftingStationSelection{station, "Test_InfoModelStation", world::test::origin()};
	EXPECT_EQ(
		model.refresh(selection, world, movers, assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), callbacks, 0.0),
		EntityInfoModel::UpdateType::Show
	);
	for (const world_sim::InfoSlot& slot : model.content().slots) {
		if (const auto* button = std::get_if<world_sim::ActionButtonSlot>(&slot); button != nullptr && button->label == "Move") {
			button->onClick();
		}
	}
	EXPECT_EQ(moves, 1);
}

TEST(EntityInfoModelTest, ASiteHasOnlyItsOrdersButtonAndWhatIsDugThereIsNotMoved) {
	constexpr const char*	kSite = "Test_InfoModelSite";
	constexpr const char*	kHole = "Test_InfoModelHole";
	auto&					registry = assets::AssetRegistry::Get();
	assets::AssetDefinition siteDef;
	siteDef.defName = kSite;
	siteDef.capabilities.harvestable = assets::HarvestableCapability{.orderKind = "dig", .becomes = kHole};
	registry.registerTestDefinition(std::move(siteDef));
	assets::AssetDefinition holeDef;
	holeDef.defName = kHole;
	registry.registerTestDefinition(std::move(holeDef));

	ecs::World	world;
	const auto	point = world::test::origin();
	std::string pressed;
	EntityInfoModel::Callbacks callbacks;
	callbacks.onMoveFurniture = [] { FAIL() << "moved"; };
	callbacks.markOrders.buttonFor = [](const world_sim::Selection&) { return world_sim::MarkButton{.label = "Cancel dig", .cancels = true}; };
	callbacks.markOrders.toggle = [&](const world_sim::Selection& thing) {
		const auto* placed = std::get_if<world_sim::WorldEntitySelection>(&thing);
		ASSERT_NE(placed, nullptr);
		EXPECT_EQ(placed->point, point);
		pressed = placed->defName;
	};
	std::string subtitle;
	const auto	buttonsOf = [&](const char* defName) {
		const ecs::EntityID thing = world.createEntity();
		ecs::setPosition(world, thing, point);
		world.addComponent<ecs::Appearance>(thing, ecs::Appearance{.defName = defName});
		EntityInfoModel				 model;
		const worldview::DrawnMovers movers;
		(void)model.refresh(
			world_sim::FurnitureSelection{thing, defName, point, false}, world, movers, registry, assets::RecipeRegistry::Get(), callbacks, 0.0
		);
		subtitle = model.content().subtitle;
		std::vector<world_sim::ActionButtonSlot> buttons;
		for (const world_sim::InfoSlot& slot : model.content().slots) {
			if (const auto* button = std::get_if<world_sim::ActionButtonSlot>(&slot); button != nullptr) {
				buttons.push_back(*button);
			}
		}
		return buttons;
	};
	const auto site = buttonsOf(kSite);
	EXPECT_EQ(subtitle, "") << "nothing is harvested from it";
	ASSERT_EQ(site.size(), 1U);
	EXPECT_EQ(site.front().label, "Cancel dig");
	site.front().onClick();
	EXPECT_EQ(pressed, kSite);
	EXPECT_TRUE(buttonsOf(kHole).empty());
	registry.clearDefinitions();
}

// A field drawn while the game is paused isn't polled until it runs again. Without the look of its own the panel says
// nothing of it till then.
TEST(EntityInfoModelTest, AFieldNobodyPolledYetHasItsStateAllTheSame) {
	ecs::World world;
	world.registerSystem<ecs::ConstructionSystem>();
	fields::FieldStore store{fields::test::kRules};
	const auto		   added = store.add(construction::test::landingFrame(), {{0, 0}, {8'000, 0}, {8'000, 8'000}, {0, 8'000}}, 0);
	ASSERT_EQ(added.refusal, "");
	store.setEntity(added.id, world.createEntity());
	EntityInfoModel				 model;
	const worldview::DrawnMovers movers;
	EXPECT_EQ(
		model.refresh(
			world_sim::FieldSelection{added.id}, world, movers, assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(),
			EntityInfoModel::Callbacks{}, 0.0, nullptr, nullptr, &store
		),
		EntityInfoModel::UpdateType::Show
	);
	const auto isState = [](const world_sim::InfoSlot& slot) {
		const auto* text = std::get_if<world_sim::TextSlot>(&slot);
		return text != nullptr && text->label == "State" && text->value == "Clear";
	};
	EXPECT_EQ(std::ranges::count_if(model.content().slots, isState), 1);
}
