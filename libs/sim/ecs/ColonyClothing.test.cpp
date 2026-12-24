#include "ColonyClothing.h"

#include "ColonyMembership.h"
#include "Goods.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/UniqueItem.h"

#include <gtest/gtest.h>

#include <string>

namespace ecs::test {

	using assets::ClothingSlot;

	/// Ana and Bo of the colony, and Ana told to wear a hat.
	class ColonyClothingTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			followDestroyedHoldersAndOwners(world);
			setUpColonyOutfits(world, definitions);
			ana = colonist("Ana");
			bo = colonist("Bo");
			hat = world.createEntity();
			world.addComponent<UniqueItem>(hat).defName = "Hat";
			colony().tellToWear(ana, {.item = hat, .slots = {ClothingSlot::Head}});
		}

		EntityID colonist(const char* name) {
			const EntityID entity = world.createEntity();
			world.addComponent<Colonist>(entity, Colonist{name});
			world.addComponent<Inventory>(entity, Inventory::createForColonist());
			joinColony(world, entity);
			return entity;
		}

		outfits::ColonyOutfits& colony() { return *colonyOutfits(world); }

		/// Somebody's answers, with Hands met by the assigned outfit.
		void answer(EntityID who) {
			outfits::BySlot<outfits::SlotAnswer> answers;
			answers[static_cast<size_t>(ClothingSlot::Hands)].metFor = outfits::AskedBy{.from = outfits::AskedFrom::Assigned, .condition = {}};
			keepSlotAnswers(world, who, answers);
		}

		const outfits::ClothingConditions definitions;
		World								world;
		EntityID							ana = kInvalidEntity;
		EntityID							bo = kInvalidEntity;
		EntityID							hat = kInvalidEntity;
	};

	TEST_F(ColonyClothingTest, WhatTheyWereToldToWearIsDroppedOnceItIsGoneOrGivenToAnother) {
		setOwner(world, hat, ana);
		EXPECT_EQ(colony().toldToWear(hat), ana);
		setOwner(world, hat, bo);
		EXPECT_EQ(colony().toldToWear(hat), kInvalidEntity);
		colony().tellToWear(ana, {.item = hat, .slots = {ClothingSlot::Head}});
		world.destroyEntity(hat);
		EXPECT_TRUE(colony().clothingOf(ana).told.empty());
	}

	TEST_F(ColonyClothingTest, OneWhoLeavesOrDiesDropsOut) {
		const outfits::OutfitId guard = colony().createOutfit("Guard");
		colony().assign(bo, guard);
		answer(ana);
		answer(bo);
		leaveColony(world, ana);
		EXPECT_EQ(colony().toldToWear(hat), kInvalidEntity);
		EXPECT_EQ(slotAnswersOf(world, ana), nullptr);
		ASSERT_NE(slotAnswersOf(world, bo), nullptr);
		world.destroyEntity(bo);
		EXPECT_FALSE(colony().clothingOf(bo).assigned.has_value());
		EXPECT_EQ(slotAnswersOf(world, bo), nullptr);
	}

	TEST_F(ColonyClothingTest, AnAnswerLastsUntilWhatTheyAreAskedToWearChanges) {
		EXPECT_EQ(slotAnswersOf(world, ana), nullptr) << "she hasn't chosen yet";
		answer(ana);
		answer(bo);
		ASSERT_NE(slotAnswersOf(world, ana), nullptr);
		EXPECT_TRUE((*slotAnswersOf(world, ana))[static_cast<size_t>(ClothingSlot::Hands)].metFor.has_value());

		colony().setSlot(ana, ClothingSlot::Head, std::nullopt);
		EXPECT_EQ(slotAnswersOf(world, ana), nullptr);
		EXPECT_NE(slotAnswersOf(world, bo), nullptr) << "his setup is as it was";
		answer(ana);
		EXPECT_NE(slotAnswersOf(world, ana), nullptr);
	}

} // namespace ecs::test
