// The Conditions screen's rules, over the shipped conditions and work table: what a row says, what a colonist's list shows
// as theirs, what there is to add, and what the menus write.

#include "ConditionsModel.h"

#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/components/Colonist.h>
#include <ecs/systems/TimeSystem.h>
#include <outfits/ClothingConditions.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace world_sim {

	class ConditionsModelTest : public ::testing::Test {
	  protected:
		using Model = ConditionsModel;
		using Difference = Model::Difference;
		using Names = std::vector<std::string>;

		void SetUp() override {
			world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
			ecs::setUpColonyOutfits(world, conditions);
			ana = colonist("Ana");
			bo = colonist("Bo");
			model.refresh(world);
		}

		ecs::EntityID colonist(const std::string& name) {
			const ecs::EntityID made = world.createEntity();
			world.addComponent<ecs::Colonist>(made, ecs::Colonist{name});
			ecs::joinColony(world, made);
			return made;
		}

		std::optional<Model::Offer> offered(const std::string& key, std::string_view search = "") const {
			const std::vector<Model::Offer> all = model.offers(search);
			const auto						found = std::ranges::find(all, key, &Model::Offer::key);
			return found == all.end() ? std::nullopt : std::optional(*found);
		}

		// Adds what the list offers under `key` to the list shown, and reads it.
		outfits::ConditionId add(const std::string& key, std::string_view search = "") {
			const std::optional<Model::Offer> offer = offered(key, search);
			EXPECT_TRUE(offer.has_value()) << key;
			const outfits::ConditionId added = model.add(offer.value_or(Model::Offer{})).value_or(outfits::ConditionId{});
			model.refresh(world);
			return added;
		}

		void show(std::optional<ecs::EntityID> whose) {
			model.show(whose);
			model.refresh(world);
		}

		Names statements() const {
			Names all;
			for (const Model::Row& row : model.rows()) {
				all.push_back(row.statement);
			}
			return all;
		}

		const outfits::ClothingConditions conditions =
			outfits::loadClothingConditions(ecs::testing::repoConfig() / "outfits" / "conditions", ecs::testing::shippedVocabulary(), {}).conditions;
		ecs::World	  world;
		Model		  model{ecs::testing::shippedEntries().workRows};
		ecs::EntityID ana = ecs::kInvalidEntity;
		ecs::EntityID bo = ecs::kInvalidEntity;
	};

	TEST_F(ConditionsModelTest, ARowSaysWhatSetsItOffAndAlwaysStaysUnderTheRest) {
		add("always");
		add("sleep");
		add("activity/fell_trees", "felling");
		add("time");
		EXPECT_EQ(
			statements(), (Names{"Colonist is asleep", "Colonist is felling trees", "Between 22:00 and 06:00", "Always"})
		);
		EXPECT_FALSE(model.refresh(world)) << "nothing has changed since";
	}

	TEST_F(ConditionsModelTest, HoursAreNeverTheSameTwice) {
		const outfits::ConditionId id = add("time");
		model.setHours(id, 6, 6); // From, moved down onto To, which gives way below it
		model.refresh(world);
		EXPECT_EQ(model.row(id)->fromHour, 6);
		EXPECT_EQ(model.row(id)->toHour, 5);
		model.setHours(id, 6, 6); // and To, moved up onto From
		model.refresh(world);
		EXPECT_EQ(model.row(id)->fromHour, 7);
		EXPECT_EQ(model.row(id)->toHour, 6);
	}

	// The default planet's day is 24 hours and a fraction of a second. On a short one 22:00 and 06:00 can be the same hour.
	TEST_F(ConditionsModelTest, NewHoursAreTwoOfTheDaysOwn) {
		struct Day {
			double		seconds;
			int			hoursInDay;
			std::string statement;
		};
		constexpr double kHour = ecs::kSimulationSecondsPerGameHour;
		for (const Day& day : {
				 Day{86400.02246721434, 24, "Between 22:00 and 06:00"},
				 Day{15.5 * kHour, 16, "Between 06:00 and 07:00"},
				 Day{8.0 * kHour, 8, "Between 06:00 and 07:00"},
				 Day{4.0 * kHour, 4, "Between 02:00 and 03:00"},
				 Day{2.0 * kHour, 2, "Between 01:00 and 00:00"},
			 }) {
			SCOPED_TRACE(day.seconds);
			ecs::World planet;
			planet.registerSystem<ecs::TimeSystem>(ecs::testPlanetClockOn(ecs::testPlanetOrbit(day.seconds)));
			ecs::setUpColonyOutfits(planet, conditions);
			Model there{ecs::testing::shippedEntries().workRows};
			there.refresh(planet);
			EXPECT_EQ(there.hoursInDay(), day.hoursInDay);
			there.add({.definition = "time"});
			there.refresh(planet);
			ASSERT_EQ(there.rows().size(), 1U);
			EXPECT_EQ(there.rows().front().statement, day.statement);
		}
	}

	TEST_F(ConditionsModelTest, WhatThereIsToAddFoldsAndASearchFindsItFoldedAway) {
		EXPECT_FALSE(offered("activity/fell_trees").has_value()) << "a row of work starts folded";
		ASSERT_TRUE(offered("activity/fell_trees", "FELLING").has_value());
		EXPECT_FALSE(offered("sleep", "felling").has_value());
		EXPECT_TRUE(model.offers("no such thing").empty());
		EXPECT_EQ(model.offers("  felling "), model.offers("felling"));
		EXPECT_EQ(model.offers("  "), model.offers(""));
		EXPECT_TRUE(offered("time", "TIME").has_value()) << "a group's name finds all that's in it";
		EXPECT_FALSE(offered("sleep", "time").has_value());
		EXPECT_TRUE(offered("activity/fell_trees", "work").has_value());

		model.toggleFold("group/Body");
		EXPECT_FALSE(offered("sleep").has_value());
		EXPECT_TRUE(offered("sleep", "asleep").has_value());
		model.toggleFold("group/Body");

		add("sleep");
		add("time");
		EXPECT_TRUE(offered("sleep")->isListed);
		EXPECT_FALSE(offered("time")->isListed) << "another has hours of its own";
	}

	TEST_F(ConditionsModelTest, AConditionsWorkIsChosenFromTheWorkAlone) {
		const outfits::ConditionId id = add("activity/fell_trees", "felling");
		Names					   offers;
		for (const Model::Offer& offer : model.workOffers(id, "")) {
			offers.push_back(offer.text);
		}
		Names work;
		for (const assets::WorkRow& row : ecs::testing::shippedEntries().workRows) {
			if (row.depth == 0) {
				work.push_back("Colonist is " + row.doing);
			}
		}
		EXPECT_EQ(offers, work) << "folded, in the work table's order";
		model.setWork(id, "mine");
		model.refresh(world);
		EXPECT_EQ(model.row(id)->work, "mine");
		EXPECT_EQ(statements(), Names{"Colonist is mining"});
	}

	TEST_F(ConditionsModelTest, ANewOutfitIsTickedForTheConditionItWasMadeFor) {
		const outfits::ConditionId id = add("sleep");
		model.addNewOutfit(id, "  Nightclothes ");
		model.refresh(world);
		EXPECT_EQ(model.row(id)->outfitNames, Names{"Nightclothes"});
		EXPECT_FALSE(model.canName("nightclothes"));
		EXPECT_FALSE(model.canName("  "));
		model.addNewOutfit(id, "Bathrobe");
		model.refresh(world);
		EXPECT_EQ(model.row(id)->outfitNames, (Names{"Bathrobe", "Nightclothes"}));
		model.tick(id, model.outfitsFor(id).back().id, false);
		model.refresh(world);
		EXPECT_EQ(model.row(id)->outfitNames, Names{"Bathrobe"});
	}

	TEST_F(ConditionsModelTest, AColonistsDifferencesAreTheirsToUndo) {
		const outfits::ConditionId sleep = add("sleep");
		add("always");
		model.addNewOutfit(sleep, "Nightclothes");

		show(ana);
		EXPECT_FALSE(model.differs());
		EXPECT_FALSE(model.row(sleep)->isOwn) << "the colony's, which only its own list moves";
		model.tick(sleep, model.outfitsFor(sleep).front().id, false);
		const outfits::ConditionId hours = add("time");
		EXPECT_EQ(model.row(sleep)->difference, Difference::Changed);
		EXPECT_TRUE(model.row(sleep)->outfitNames.empty());
		EXPECT_EQ(model.row(hours)->difference, Difference::Theirs);
		EXPECT_TRUE(model.row(hours)->isOwn);
		show(bo);
		EXPECT_FALSE(model.differs());

		show(ana);
		model.copyTo({bo});
		show(bo);
		EXPECT_TRUE(model.differs());

		show(ana);
		model.remove(sleep);
		model.refresh(world);
		EXPECT_EQ(model.row(sleep)->difference, Difference::None);
		EXPECT_EQ(model.row(sleep)->outfitNames, Names{"Nightclothes"});
		EXPECT_TRUE(model.differs());
		model.sameAsEveryone();
		model.refresh(world);
		EXPECT_FALSE(model.differs());
		EXPECT_EQ(model.row(hours), nullptr);
	}

	TEST_F(ConditionsModelTest, AColonistWhoIsGoneGivesWayToEveryone) {
		show(ana);
		world.destroyEntity(ana);
		EXPECT_TRUE(model.refresh(world));
		EXPECT_EQ(model.shown(), std::nullopt);
		EXPECT_EQ(model.colonists().size(), 1U);
	}

} // namespace world_sim
