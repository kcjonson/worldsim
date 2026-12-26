// What the Equipped tab says of each clothing slot, and what each thing the player does there sets.

#include "EquippedModel.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Body.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Mood.h>
#include <outfits/ClothingConditions.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim::test {

	class EquippedModelTest : public ::testing::Test {
	  protected:
		using Slot = assets::ClothingSlot;

		void SetUp() override {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			for (const char* folder : {"garments", "materials"}) {
				registry.loadDefinitionsFromFolder(
					(test_support::repoRoot() / "assets" / "world" / folder).string(), assets::AssetChecks::Authoring
				);
			}
			ASSERT_NE(registry.getDefinition("LongCoat"), nullptr);
			ecs::setUpColonyOutfits(world, conditions);
			ada = colonist("Ada");
			bob = colonist("Bob");
		}
		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		ecs::EntityID colonist(const char* name) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Colonist>(entity, ecs::Colonist{name});
			ecs::joinColony(world, entity);
			world.addComponent<ecs::Mood>(entity);
			world.addComponent<ecs::Inventory>(entity, ecs::Inventory::createForColonist());
			world.addComponent<ecs::Appearance>(entity, ecs::Appearance{"Human"});
			return entity;
		}

		outfits::ColonyOutfits& colony() { return *ecs::colonyOutfits(world); }
		bool					refresh(float seconds = 0.0F) { return model.refresh(world, ada, seconds); }

		/// A slot's box after a refresh: "what is there | how it is set", with a ! for an issue.
		std::string box(Slot slot) {
			(void)refresh();
			const ClothingSlotBoxData& data = model.equipped().slots[static_cast<std::size_t>(slot)];
			return (data.hasIssue ? "! " : "") + data.text + " | " + data.setting;
		}
		const ClothingSlotSidebarData& sidebar() {
			(void)refresh();
			return model.equipped().sidebar;
		}

		/// An outfit called Winter that asks for coats and nothing else.
		outfits::OutfitId winterOutfit() {
			const outfits::OutfitId id = colony().createOutfit("Winter");
			outfits::TypeTicks		coats;
			coats.set(kCoats, true, assets::garmentTypes(assets::AssetRegistry::Get(), Slot::Outerwear));
			colony().setSlot(id, Slot::Outerwear, coats);
			return id;
		}

		/// As if Ada had chosen, and `slot` came out like that.
		void answer(Slot slot, const outfits::NotWorn& notWorn) {
			outfits::BySlot<outfits::SlotAnswer> answers;
			answers[static_cast<std::size_t>(slot)].notWorn = notWorn;
			ecs::keepSlotAnswers(world, ada, answers);
			model.invalidate();
		}

		const outfits::TypePath			  kCoats{.branches = {"Coats"}, .garment = {}};
		const outfits::ClothingConditions conditions{};
		ecs::World						  world;
		EquippedModel					  model;
		ecs::EntityID					  ada{};
		ecs::EntityID					  bob{};
	};

	TEST_F(EquippedModelTest, TheTabIsReadWhenTheirClothesChangeOrThePlayerActsAndElseOnAnInterval) {
		EXPECT_TRUE(refresh());
		EXPECT_EQ(model.equipped().person, (EquippedPerson{.defName = "Human", .body = std::nullopt, .worn = ecs::WornLooks{}}));
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | Auto");
		EXPECT_FALSE(refresh());

		const ecs::Body body{.height = 1.6F, .girth = 0.8F, .skin = 2, .hairColor = 1, .hairStyle = "Bob"};
		world.addComponent<ecs::Body>(ada, body);
		const ecs::WornLooks worn{{{.defName = "LongCoat", .material = "MaterialOne"}}};
		ecs::dressIn(world, ada, worn);
		EXPECT_TRUE(refresh()) << "at once";
		EXPECT_EQ(model.equipped().person, (EquippedPerson{.defName = "Human", .body = body, .worn = worn}));
		EXPECT_EQ(box(Slot::Outerwear), "Long Coat, Material One | Auto") << "two coats are told apart by their cloth";

		ecs::setOwner(world, ecs::wornItems(*world.getComponent<ecs::Inventory>(ada)).front(), bob);
		EXPECT_FALSE(refresh());
		EXPECT_TRUE(refresh(EquippedModel::kRefreshInterval));
		EXPECT_EQ(box(Slot::Outerwear), "Long Coat, Material One (Bob's) | Auto");
		EXPECT_FALSE(refresh(EquippedModel::kRefreshInterval)) << "read, and the same";

		model.choose(0);
		EXPECT_TRUE(refresh()) << "a press changes the control pressed, so it is set again whatever came of it";
	}

	TEST_F(EquippedModelTest, WhatIsWornInSeveralSlotsShowsInEachAndThePackInNone) {
		assets::AssetDefinition robe;
		robe.defName = "Robe";
		robe.label = "Robe";
		robe.itemProperties = assets::ItemProperties{};
		robe.itemProperties->stackSize = 1;
		auto garment = std::make_shared<assets::GarmentDef>();
		garment->wornIn = {Slot::Tops, Slot::Bottoms};
		robe.garment = garment;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(robe));
		for (const char* name : {"Robe", "Backpack"}) {
			ASSERT_TRUE(ecs::putOn(world, ada, ecs::makeGoods(world, name, 1)).empty()) << name;
		}
		(void)refresh();
		std::vector<std::string> filled;
		for (std::size_t slot = 0; slot < assets::kClothingSlotNames.size(); ++slot) {
			if (const ClothingSlotBoxData& data = model.equipped().slots[slot]; !data.isEmpty) {
				filled.push_back(std::string(assets::kClothingSlotNames[slot]) + " " + data.text);
			}
		}
		EXPECT_EQ(filled, (std::vector<std::string>{"Tops Robe", "Bottoms Robe"}));
	}

	// By hand comes before the assigned outfit, and told to wear one garment before both.
	TEST_F(EquippedModelTest, EachSlotSaysHowItIsSet) {
		const outfits::OutfitId winter = winterOutfit();
		(void)refresh();
		ASSERT_EQ(model.equipped().outfits.size(), 2U);
		model.assign(model.equipped().outfits[1].value);
		EXPECT_EQ(colony().clothingOf(ada).assigned, winter);
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | Winter");
		EXPECT_EQ(box(Slot::Tops), "Nothing | Auto") << "the outfit says nothing about it";

		model.select(Slot::Outerwear);
		EXPECT_EQ(sidebar().choices, (std::vector<std::string>{"Winter: Coats", "Only these"}));
		EXPECT_EQ(sidebar().chosen, 0);
		EXPECT_TRUE(sidebar().types.empty()) << "no tree until it is off the outfit";

		model.choose(1);
		EXPECT_EQ(sidebar().chosen, 1);
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | All outerwear, Nothing");
		model.tick(kCoats, false);
		model.tick(std::nullopt, false);
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | Jackets");

		ecs::Goods coat = ecs::makeGoods(world, "LongCoat", 1, "MaterialOne");
		colony().tellToWear(ada, {.item = coat.uniqueItems().front(), .slots = {Slot::Outerwear}});
		model.invalidate();
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | Told to wear");
		EXPECT_EQ(sidebar().choices, (std::vector<std::string>{"Winter: Coats", "Only these", "Told to wear"}));
		EXPECT_EQ(sidebar().detail, "Long Coat, Material One");
		EXPECT_EQ(sidebar().chosen, 2);

		model.choose(0);
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | Winter");
		EXPECT_EQ(sidebar().choices.size(), 2U);
		model.assign("");
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | Auto");
		EXPECT_EQ(sidebar().choices.front(), "Auto");
		ecs::spend(world, std::move(coat));
	}

	// The tree stays, so that a player can untick everything and then tick one.
	TEST_F(EquippedModelTest, UntickingTheLastBoxIsAutoWithTheTreeStillThere) {
		(void)refresh();
		model.select(Slot::Outerwear);
		model.choose(1);
		model.tick(std::nullopt, false);
		model.tick(outfits::TypePath{}, false);
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | Auto");
		EXPECT_EQ(sidebar().chosen, 0);
		EXPECT_FALSE(sidebar().types.empty());
		model.tick(kCoats, true);
		EXPECT_EQ(box(Slot::Outerwear), "Nothing | Coats");

		model.tick(kCoats, false);
		model.select(Slot::Tops);
		EXPECT_TRUE(sidebar().types.empty());
		model.select(Slot::Outerwear);
		EXPECT_TRUE(sidebar().types.empty());
	}

	TEST_F(EquippedModelTest, ASlotSaysWhyWhatWasAskedForIsNotWorn) {
		colony().assign(ada, winterOutfit());
		const outfits::AskedBy assigned{.from = outfits::AskedFrom::Assigned, .condition = {}};
		model.select(Slot::Outerwear);
		answer(Slot::Outerwear, {.askedBy = assigned, .why = outfits::WhyNot::NoneInColony});
		EXPECT_EQ(box(Slot::Outerwear), "! no coats | Winter");
		EXPECT_EQ(sidebar().text, "");
		EXPECT_EQ(sidebar().issue, "no coats in the colony");

		answer(Slot::Outerwear, {.askedBy = assigned, .why = outfits::WhyNot::SomebodyElses, .owner = bob});
		EXPECT_EQ(sidebar().issue, "no coats but Bob's");
		answer(Slot::Outerwear, {.askedBy = assigned, .why = outfits::WhyNot::Unseen});
		EXPECT_EQ(box(Slot::Outerwear), "! no coats | Winter");
		EXPECT_EQ(sidebar().issue, "no coats they have seen");
		answer(Slot::Outerwear, {.askedBy = assigned, .why = outfits::WhyNot::OutOfReach});
		EXPECT_EQ(box(Slot::Outerwear), "! no coats | Winter");
		EXPECT_EQ(sidebar().issue, "no coats they can get to");
		answer(Slot::Outerwear, {.askedBy = assigned, .why = outfits::WhyNot::RatherWithout});
		EXPECT_EQ(box(Slot::Outerwear), "! Nothing | Winter");
		EXPECT_EQ(sidebar().text, "Nothing");

		ecs::dressIn(world, ada, ecs::WornLooks{{{.defName = "PaddedJacket", .material = "MaterialTwo"}}});
		answer(Slot::Outerwear, {.askedBy = assigned, .why = outfits::WhyNot::TooFar});
		EXPECT_EQ(box(Slot::Outerwear), "! Padded Jacket, Material Two | Winter");
		EXPECT_EQ(sidebar().issue, "no coats close enough");

		model.choose(1);
		EXPECT_EQ(sidebar().issue, "") << "it was for a setting that is gone";
	}

	TEST_F(EquippedModelTest, ASlotToldToGoBareSaysWhyItIsNot) {
		(void)refresh();
		model.select(Slot::Outerwear);
		model.choose(1);
		model.tick(outfits::TypePath{}, false);
		ecs::dressIn(world, ada, ecs::WornLooks{{{.defName = "PaddedJacket", .material = "MaterialTwo"}}});
		const outfits::AskedBy byHand{.from = outfits::AskedFrom::Hand, .condition = {}};
		answer(Slot::Outerwear, {.askedBy = byHand, .why = outfits::WhyNot::RatherAnother});
		EXPECT_EQ(box(Slot::Outerwear), "! Padded Jacket, Material Two | Nothing");
		EXPECT_EQ(sidebar().issue, "would rather wear something else");

		answer(Slot::Outerwear, {.askedBy = byHand, .why = outfits::WhyNot::NoneInColony});
		EXPECT_EQ(sidebar().issue, "") << "it was for a type that was ticked before";
	}

	TEST_F(EquippedModelTest, ASetupIsCopiedToTheOthersPicked) {
		const ecs::EntityID cat = colonist("Cat");
		(void)refresh();
		EXPECT_EQ(model.equipped().others, (std::vector<CopyClothingMenu::Person>{{bob, "Bob"}, {cat, "Cat"}}));
		model.select(Slot::Outerwear);
		model.choose(1);
		model.copyTo({cat});
		const auto isSet = [&](ecs::EntityID who) {
			return colony().clothingOf(who).slots[static_cast<std::size_t>(Slot::Outerwear)].has_value();
		};
		EXPECT_TRUE(isSet(cat));
		EXPECT_FALSE(isSet(bob));
	}

} // namespace world_sim::test
