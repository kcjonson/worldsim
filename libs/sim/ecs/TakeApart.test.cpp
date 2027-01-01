#include "TakeApart.h"

#include "EntityPosition.h"
#include "GoalTaskRegistry.h"
#include "ItemCounts.test.h"
#include "LandingPoints.test.h"
#include "Ownership.h"
#include "StoreOrDrop.h"
#include "UniqueItems.h"
#include "WorkingStation.h"
#include "World.h"
#include "components/Action.h"
#include "components/Appearance.h"
#include "components/Inventory.h"
#include "components/Packaged.h"
#include "components/StorageConfiguration.h"
#include "components/StructureBlueprint.h"
#include "components/WorkQueue.h"
#include "systems/ConstructionSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/PartsAsset.h>
#include <assets/RecipeRegistry.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace ecs;
using ecs::test::fromLanding;

namespace {

	using Counts = std::map<std::string, std::uint32_t>;

	// A box of 5 Test_Stick, a mat of nothing, and a table no recipe makes.
	class TakeApartTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			auto& registry = assets::AssetRegistry::Get();
			registry.clearDefinitions();
			assets::RecipeRegistry::Get().clear();
			for (const char* name : {"Test_Stick", "Test_Coat"}) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.category = assets::ItemCategory::RawMaterial;
				definition.itemProperties = assets::ItemProperties{};
				definition.itemProperties->stackSize = 10;
				registry.registerTestDefinition(std::move(definition));
			}
			for (const char* name : {"Test_Box", "Test_Mat", "Test_Table"}) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.parts = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
				registry.registerTestDefinition(std::move(definition));
			}
			assets::RecipeDef box;
			box.defName = "Recipe_Box";
			box.workAmount = 3000.0F;
			box.inputs.push_back({.defName = "Test_Stick", .count = 5});
			box.outputs.push_back({.defName = "Test_Box"});
			assets::RecipeRegistry::Get().registerTestRecipe(box);
			assets::RecipeDef mat;
			mat.defName = "Recipe_Mat";
			mat.outputs.push_back({.defName = "Test_Mat"});
			assets::RecipeRegistry::Get().registerTestRecipe(mat);
			construction = &world.registerSystem<ConstructionSystem>();
		}
		void TearDown() override {
			GoalTaskRegistry::Get().clear();
			assets::RecipeRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		EntityID item(const char* defName) {
			const EntityID entity = world.createEntity();
			setPosition(world, entity, fromLanding(3.0F, 4.0F));
			world.addComponent<Appearance>(entity, Appearance{.defName = defName});
			return entity;
		}
		[[nodiscard]] DropResourceCallback landing() {
			return countedDrops([this](const std::string& defName, world::WorldPoint, std::uint32_t quantity, world::WorldPoint) {
				landed[defName] += quantity;
			});
		}

		World				world;
		ConstructionSystem* construction = nullptr;
		Counts				landed;
	};

	TEST_F(TakeApartTest, AnOrderHoldsWhatTheRecipeTookAndTheWorkOfMakingIt) {
		const EntityID box = item("Test_Box");
		EXPECT_FALSE(isOrderedApart(world, box));
		ASSERT_TRUE(orderApart(world, box));
		EXPECT_TRUE(isOrderedApart(world, box));
		const auto& order = *world.getComponent<StructureBlueprint>(box);
		EXPECT_EQ(order.salvage(50.0F), (std::vector<std::pair<std::string, std::uint32_t>>{{"Test_Stick", 2}})) << "rounded down";
		EXPECT_FLOAT_EQ(order.workTotal, assets::jobWorkSeconds(3000.0F) * constructionWorkRate(0.0F));
		EXPECT_FLOAT_EQ(order.workDone, order.workTotal);
		EXPECT_FALSE(orderApart(world, box)) << "ordered already";
	}

	TEST_F(TakeApartTest, OnlyAPlacedItemARecipeMakesAndNobodyCarriesIsTakenApart) {
		EXPECT_FALSE(orderApart(world, item("Test_Table"))) << "no recipe";
		EXPECT_FALSE(orderApart(world, item("Test_Stick"))) << "not placeable";
		EXPECT_FALSE(orderApart(world, kInvalidEntity));
		const EntityID crate = item("Test_Box");
		world.addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(8.0F, 4.0F), .beingCarried = true});
		EXPECT_FALSE(orderApart(world, crate)) << "in somebody's hands";
		EXPECT_TRUE(world.getComponent<Packaged>(crate)->targetPosition.has_value());

		world.getComponent<Packaged>(crate)->beingCarried = false;
		EXPECT_TRUE(orderApart(world, crate));
		ASSERT_TRUE(world.hasComponent<Packaged>(crate)) << "taken apart where its crate lies";
		EXPECT_FALSE(world.getComponent<Packaged>(crate)->targetPosition.has_value()) << "and no longer waits to be installed";
		EXPECT_TRUE(isMadeOfNothing("Test_Mat"));
		EXPECT_FALSE(isMadeOfNothing("Test_Box"));
		EXPECT_FALSE(isMadeOfNothing("Test_Table"));
	}

	TEST_F(TakeApartTest, AnOrderIsTakenBackOnlyBeforeItsWorkBegins) {
		const EntityID box = item("Test_Box");
		EXPECT_FALSE(cancelApart(world, box)) << "no order";
		ASSERT_TRUE(orderApart(world, box));
		EXPECT_TRUE(cancelApart(world, box));
		EXPECT_FALSE(world.hasComponent<StructureBlueprint>(box));

		ASSERT_TRUE(orderApart(world, box));
		world.getComponent<StructureBlueprint>(box)->teardownBegun = true;
		EXPECT_FALSE(cancelApart(world, box));
		EXPECT_TRUE(isOrderedApart(world, box));
	}

	// The ordered container itself is in reach of where its things are put down, and takes none of them back.
	TEST_F(TakeApartTest, AFullContainerGivesBackAllItHolds) {
		const EntityID box = item("Test_Box");
		world.addComponent<StorageConfiguration>(box, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));
		auto& store = world.addComponent<Inventory>(box, Inventory{});
		store.maxCapacity = 2;
		ASSERT_EQ(addItem(store, "Test_Stick", 10), 10U);
		ASSERT_EQ(addItem(store, "Test_Coat", 10), 10U);
		ASSERT_TRUE(orderApart(world, box));
		putDownContents(world, box, landing());
		EXPECT_EQ(landed, (Counts{{"Test_Stick", 10}, {"Test_Coat", 10}}));
		EXPECT_TRUE(world.getComponent<Inventory>(box)->items.empty());

		putDownContents(world, box, landing());
		EXPECT_EQ(landed, (Counts{{"Test_Stick", 10}, {"Test_Coat", 10}})) << "once";
	}

	TEST_F(TakeApartTest, AStationGivesBackTheMaterialsOfAPartDoneCraft) {
		const EntityID station = item("Test_Box");
		auto&		   queue = world.addComponent<WorkQueue>(station);
		queue.addJob("Recipe_Box", 2);
		queue.jobs.front().workDone = 1500.0F;
		ASSERT_EQ(addItem(world.addComponent<Inventory>(station, Inventory::createForStorage()), "Test_Stick", 5), 5U);
		ASSERT_TRUE(isWorkingStation(world, station));
		ASSERT_TRUE(orderApart(world, station));
		EXPECT_FALSE(isWorkingStation(world, station)) << "nobody crafts at it";
		EXPECT_TRUE(isInstalledStation(world, station));
		EXPECT_EQ(world.getComponent<WorkQueue>(station)->jobs.front().workDone, 1500.0F) << "kept for a cancel";
		ASSERT_TRUE(cancelApart(world, station));
		EXPECT_TRUE(isWorkingStation(world, station));

		ASSERT_TRUE(orderApart(world, station));
		putDownContents(world, station, landing());
		EXPECT_EQ(landed, (Counts{{"Test_Stick", 5}}));
	}

	// What it holds waits for the work, so a cancel before it costs nothing.
	TEST_F(TakeApartTest, TheOrderKeepsOneGoalAndThingsComeOutOnceItsWorkBegins) {
		construction->setDropResourceCallback(landing());
		const EntityID box = item("Test_Box");
		ASSERT_EQ(addItem(world.addComponent<Inventory>(box, Inventory::createForStorage()), "Test_Stick", 7), 7U);
		ASSERT_TRUE(orderApart(world, box));
		const auto poll = [this] {
			for (std::uint32_t update = 0; update < ConstructionSystem::kUpdateFrameInterval; ++update) {
				world.update(0.016F);
			}
		};
		auto& registry = GoalTaskRegistry::Get();
		poll();
		const GoalTask* goal = registry.getGoalByDestination(box);
		ASSERT_NE(goal, nullptr);
		EXPECT_EQ(goal->type, GoalType::Deconstruct);
		EXPECT_EQ(goal->status, GoalStatus::Available);
		const std::uint64_t id = goal->id;
		poll();
		ASSERT_NE(registry.getGoalByDestination(box), nullptr);
		EXPECT_EQ(registry.getGoalByDestination(box)->id, id);
		EXPECT_EQ(landed, Counts{});

		ASSERT_TRUE(cancelApart(world, box));
		EXPECT_EQ(registry.getGoalByDestination(box), nullptr);
		poll();
		EXPECT_EQ(registry.goalCount(), 0U);

		ASSERT_TRUE(orderApart(world, box));
		poll();
		world.getComponent<StructureBlueprint>(box)->teardownBegun = true;
		world.update(0.016F);
		EXPECT_EQ(landed, (Counts{{"Test_Stick", 7}}));
	}

	// Without it what comes out of something taken apart far from storage lies there for good.
	TEST_F(TakeApartTest, WhatComesOutIsAskedForUntilItIsStored) {
		const EntityID box = item("Test_Box");
		ASSERT_EQ(addItem(world.addComponent<Inventory>(box, Inventory::createForStorage()), "Test_Stick", 7), 7U);
		ASSERT_TRUE(orderApart(world, box));
		std::vector<std::pair<std::uint32_t, bool>> out; // units, and whether they are asked for
		const DropResourceCallback land = [&](Goods goods, world::WorldPoint, world::WorldPoint) {
			const bool askedFor = goods.askedFor;
			out.emplace_back(unitsOf(std::move(goods)), askedFor);
		};
		putDownContents(world, box, land);
		EXPECT_EQ(out, (std::vector<std::pair<std::uint32_t, bool>>{{7U, true}}));

		// A container beside it takes some of the salvage. Out of there again those are like any other, the rest still asked for.
		const EntityID beside = item("Test_Box");
		world.addComponent<StorageConfiguration>(beside, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));
		world.addComponent<Inventory>(beside, Inventory{}).maxCapacity = 1;
		const std::uint32_t room = world.getComponent<Inventory>(beside)->addableCount("Test_Stick");
		out.clear();
		EXPECT_EQ(storeOrDrop(world, makeSalvage(world, "Test_Stick", room + 5), placeOf(world, box), land), room);
		EXPECT_EQ(out, (std::vector<std::pair<std::uint32_t, bool>>{{5U, true}}));
		out.clear();
		land(world.getComponent<Inventory>(beside)->takeFromSlot(0, room), placeOf(world, box), placeOf(world, box));
		EXPECT_EQ(out, (std::vector<std::pair<std::uint32_t, bool>>{{room, false}}));
	}

	TEST_F(TakeApartTest, AnOwnedThingPutDownStaysItsOwners) {
		assets::AssetDefinition axe;
		axe.defName = "Test_Axe";
		axe.category = assets::ItemCategory::Tool;
		axe.itemProperties = assets::ItemProperties{};
		axe.itemProperties->stackSize = 1;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
		const EntityID owner = world.createEntity();
		const EntityID ordered = item("Test_Box");
		const EntityID beside = item("Test_Box");
		for (const EntityID box : {ordered, beside}) {
			world.addComponent<StorageConfiguration>(box, StorageConfiguration::createAcceptAll({assets::ItemCategory::Tool}));
			world.addComponent<Inventory>(box, Inventory::createForStorage());
		}
		ASSERT_EQ(addItem(world, *world.getComponent<Inventory>(ordered), "Test_Axe", 1), 1U);
		const EntityID axeItem = world.getComponent<Inventory>(ordered)->items.front().uniqueItem;
		setOwner(world, axeItem, owner);
		ASSERT_TRUE(orderApart(world, ordered));
		putDownContents(world, ordered, landing());
		EXPECT_TRUE(holdsItem(*world.getComponent<Inventory>(beside), axeItem));
		EXPECT_EQ(ownerOf(world, axeItem), owner);
		EXPECT_EQ(landed, Counts{});
	}

} // namespace
