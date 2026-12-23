// What the Inventory tab lists as owned and kept elsewhere: which things, under which places, and when it is read again.

#include "OwnedElsewhereModel.h"

#include <assets/AssetRegistry.h>
#include <ecs/Ownership.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/ItemCounts.test.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LaidByPack.h>
#include <ecs/components/ResourceStack.h>

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

namespace world_sim::test {

	class OwnedElsewhereTest : public ::testing::Test {
	  protected:
		using Places = std::vector<std::pair<std::string, std::vector<std::string>>>;

		void SetUp() override {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			for (const char* name : {"Axe", "Shirt", "Backpack"}) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.label = name;
				definition.itemProperties = assets::ItemProperties{};
				definition.itemProperties->stackSize = 1;
				registry.registerTestDefinition(std::move(definition));
			}
			for (const auto& [name, label] : {std::pair{"StorageBox", "Storage Box"}, std::pair{"Shelf", "Shelf"}, std::pair{"StrawBed", "Straw Bed"}}) {
				assets::AssetDefinition definition;
				definition.defName = name;
				definition.label = label;
				registry.registerTestDefinition(std::move(definition));
			}
			ecs::followDestroyedHoldersAndOwners(world);
			ada = person("Ada");
			bob = person("Bob");
		}

		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		ecs::EntityID person(const std::string& name) {
			const ecs::EntityID made = world.createEntity();
			world.addComponent<ecs::Colonist>(made, ecs::Colonist{name});
			world.addComponent<ecs::Inventory>(made, ecs::Inventory::createForColonist());
			return made;
		}

		ecs::EntityID furniture(const std::string& defName) {
			const ecs::EntityID made = world.createEntity();
			world.addComponent<ecs::Appearance>(made, ecs::Appearance{defName});
			return made;
		}

		ecs::EntityID container(const std::string& defName) {
			const ecs::EntityID made = furniture(defName);
			world.addComponent<ecs::Inventory>(made, ecs::Inventory::createForStorage());
			return made;
		}

		ecs::Inventory& inventoryOf(ecs::EntityID holder) { return *world.getComponent<ecs::Inventory>(holder); }

		/// A new `defName` in `holder`'s pack or store, `owner`'s.
		ecs::EntityID put(ecs::EntityID holder, const std::string& defName, ecs::EntityID owner, const std::string& material = {}) {
			ecs::Goods			goods = ecs::makeGoods(world, defName, 1, material);
			const ecs::EntityID item = goods.uniqueItems().front();
			ecs::setOwner(world, item, owner);
			EXPECT_TRUE(inventoryOf(holder).addItem(std::move(goods)).empty());
			return item;
		}

		/// A pile of the one item `goods` is.
		void lay(ecs::Goods goods) {
			ecs::ResourceStack pile;
			pile.quantity = 1;
			pile.uniqueItem = goods.uniqueItems().front();
			(void)goods.handOver(1);
			world.addComponent<ecs::ResourceStack>(furniture("Axe"), pile);
		}

		/// Each place's name and its rows, "Axe x2" for two.
		[[nodiscard]] Places places() const {
			Places shown;
			for (const OwnedPlace& place : model.owned().places) {
				std::vector<std::string>& rows = shown.emplace_back(place.name, std::vector<std::string>{}).second;
				for (const OwnedThings& things : place.things) {
					rows.push_back(things.name + (things.count > 1 ? " x" + std::to_string(things.count) : ""));
				}
			}
			return shown;
		}

		/// Long enough for the interval to pass.
		bool lookAgain() { return model.refresh(world, ada, OwnedElsewhereModel::kRefreshInterval); }
		/// The next frame.
		bool nextFrame() { return model.refresh(world, ada, 0.0F); }

		ecs::World			world;
		ecs::EntityID		ada{};
		ecs::EntityID		bob{};
		OwnedElsewhereModel model;
	};

	// A place for each container, for whoever has it, and for the ground: hers first, then the others by name, then people,
	// then the ground. What is on her and what isn't hers are in none.
	TEST_F(OwnedElsewhereTest, ThingsAreGroupedByWhereTheyAreWithACountOfAll) {
		const ecs::EntityID shelf = container("Shelf");
		const ecs::EntityID box = container("StorageBox");
		const ecs::EntityID hers = container("StorageBox");
		ecs::setOwner(world, hers, ada);
		ecs::setOwner(world, box, bob);
		ecs::setOwner(world, furniture("StrawBed"), ada);
		put(hers, "Shirt", ada);
		put(hers, "Axe", ada);
		put(shelf, "Axe", ada);
		put(shelf, "Axe", ada);
		put(shelf, "Shirt", bob);
		put(shelf, "Shirt", ecs::kInvalidEntity);
		put(box, "Shirt", ada);
		put(bob, "Axe", ada);
		put(ada, "Axe", ada);
		ecs::Goods lying = ecs::makeGoods(world, "Axe", 1);
		ecs::setOwner(world, lying.uniqueItems().front(), ada);
		lay(std::move(lying));

		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(
			places(),
			(Places{
				{"Ada's Storage Box", {"Axe", "Shirt"}},
				{"Bob's Storage Box", {"Shirt"}},
				{"Shelf", {"Axe x2"}},
				{"With Bob", {"Axe"}},
				{"On the ground", {"Axe", "Storage Box", "Straw Bed"}},
			})
		);
		EXPECT_EQ(model.owned().total, 9U);
	}

	// Alike in one place is one row with a count, down to one and to none; a shirt of another cloth is another row.
	TEST_F(OwnedElsewhereTest, ThingsAlikeInAPlaceAreOneRowWithACount) {
		const ecs::EntityID				 shelf = container("Shelf");
		const std::vector<ecs::EntityID> linen{
			put(shelf, "Shirt", ada, "Linen"), put(shelf, "Shirt", ada, "Linen"), put(shelf, "Shirt", ada, "Linen")
		};
		put(shelf, "Shirt", ada, "Denim");
		put(container("StorageBox"), "Shirt", ada, "Linen");
		const auto onTheShelf = [&](std::vector<std::string> rows, std::size_t count) {
			EXPECT_TRUE(nextFrame());
			EXPECT_EQ(places(), (Places{{"Shelf", std::move(rows)}, {"Storage Box", {"Shirt, Linen"}}}));
			EXPECT_EQ(model.owned().places.front().count, count);
			EXPECT_EQ(model.owned().total, count + 1U) << "things, not rows";
		};
		onTheShelf({"Shirt, Denim", "Shirt, Linen x3"}, 4);
		ecs::setOwner(world, linen[0], bob);
		onTheShelf({"Shirt, Denim", "Shirt, Linen x2"}, 3);
		ecs::setOwner(world, linen[1], bob);
		onTheShelf({"Shirt, Denim", "Shirt, Linen"}, 2);
		ecs::setOwner(world, linen[2], bob);
		onTheShelf({"Shirt, Denim"}, 1);
	}

	// Two shelves are two places, told apart by which they are and not by their name.
	TEST_F(OwnedElsewhereTest, ContainersOfOneNameAreAPlaceEach) {
		put(container("Shelf"), "Axe", ada);
		put(container("Shelf"), "Shirt", ada);
		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(places(), (Places{{"Shelf", {"Axe"}}, {"Shelf", {"Shirt"}}}));
	}

	// Between two containers it is seen on the interval; into her pack or out of it, on the next frame.
	TEST_F(OwnedElsewhereTest, AnItemIsUnderThePlaceItMovedTo) {
		const ecs::EntityID shelf = container("Shelf");
		const ecs::EntityID box = container("StorageBox");
		const ecs::EntityID axe = put(shelf, "Axe", ada);
		EXPECT_TRUE(nextFrame());
		EXPECT_FALSE(nextFrame()) << "nothing changed";
		EXPECT_FALSE(lookAgain()) << "read again, and the same";

		ASSERT_TRUE(inventoryOf(box).addItem(ecs::takeItem(inventoryOf(shelf), axe)).empty());
		EXPECT_FALSE(nextFrame()) << "not read every frame";
		EXPECT_TRUE(lookAgain());
		EXPECT_EQ(places(), (Places{{"Storage Box", {"Axe"}}}));

		ASSERT_TRUE(inventoryOf(ada).addItem(ecs::takeItem(inventoryOf(box), axe)).empty());
		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(places(), Places{});
		EXPECT_EQ(model.owned().total, 0U);

		lay(ecs::takeItem(inventoryOf(ada), axe));
		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(places(), (Places{{"On the ground", {"Axe"}}}));
	}

	// A pack laid by to sleep is a place of its own for what is in it, and itself on the ground.
	TEST_F(OwnedElsewhereTest, WhatIsInAPackLaidByIsUnderThatPack) {
		ecs::Goods			backpack = ecs::makeGoods(world, "Backpack", 1);
		const ecs::EntityID pack = backpack.uniqueItems().front();
		ecs::setOwner(world, pack, ada);
		lay(std::move(backpack));
		const ecs::EntityID axe = put(ada, "Axe", ada);
		ecs::LaidByPack		laidBy{.colonist = ada, .goods = ecs::Inventory::createForColonist()};
		ASSERT_TRUE(laidBy.goods.addItem(ecs::takeItem(inventoryOf(ada), axe)).empty());
		world.addComponent<ecs::LaidByPack>(pack, std::move(laidBy));
		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(places(), (Places{{"Ada's Backpack", {"Axe"}}, {"On the ground", {"Backpack"}}}));
		EXPECT_EQ(model.owned().total, 2U);
	}

	TEST_F(OwnedElsewhereTest, AChangeOfOwnerShowsOnTheNextFrame) {
		const ecs::EntityID axe = put(container("Shelf"), "Axe", ecs::kInvalidEntity);
		EXPECT_TRUE(nextFrame()) << "the first look is always news";
		EXPECT_EQ(places(), Places{});

		ecs::setOwner(world, axe, ada);
		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(places(), (Places{{"Shelf", {"Axe"}}}));

		ecs::setOwner(world, axe, bob);
		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(places(), Places{});
	}

	// A crate in somebody's hands is with them, and on her when they are hers.
	TEST_F(OwnedElsewhereTest, ACrateBeingCarriedIsWithItsCarrier) {
		const ecs::EntityID bed = furniture("StrawBed");
		ecs::setOwner(world, bed, ada);
		inventoryOf(bob).carryingPackagedEntity = bed;
		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(places(), (Places{{"With Bob", {"Straw Bed"}}}));

		inventoryOf(bob).carryingPackagedEntity.reset();
		inventoryOf(ada).carryingPackagedEntity = bed;
		EXPECT_TRUE(nextFrame());
		EXPECT_EQ(places(), Places{});
	}

	// Closed stays closed as things come and go, and is forgotten for another colonist.
	TEST_F(OwnedElsewhereTest, AClosedPlaceStaysClosedUntilItIsOpenedOrAnotherColonistIsShown) {
		const ecs::EntityID shelf = container("Shelf");
		put(shelf, "Axe", ada);
		EXPECT_TRUE(nextFrame());
		ASSERT_EQ(model.owned().places.size(), 1U);
		EXPECT_TRUE(model.owned().places[0].open);

		model.toggle(shelf);
		EXPECT_FALSE(model.owned().places[0].open);
		put(shelf, "Shirt", ada);
		EXPECT_TRUE(nextFrame());
		EXPECT_FALSE(model.owned().places[0].open);
		EXPECT_EQ(model.owned().places[0].count, 2U) << "its count is of all that's there";
		model.toggle(shelf);
		EXPECT_TRUE(model.owned().places[0].open);

		model.toggle(shelf);
		EXPECT_TRUE(model.refresh(world, bob, 0.0F)) << "somebody else's, though there is nothing";
		EXPECT_EQ(places(), Places{});
		EXPECT_TRUE(nextFrame());
		EXPECT_TRUE(model.owned().places[0].open);
	}

} // namespace world_sim::test
