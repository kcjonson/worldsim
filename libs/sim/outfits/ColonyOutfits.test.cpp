// What the clothing screens can do (clothing/screens.md), and what happens to whatever referred to something deleted.

#include "ColonyOutfits.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace outfits;
using assets::ClothingSlot;

namespace {

	constexpr ecs::EntityID kAna = 1;
	constexpr ecs::EntityID kBo = 2;

	ClothingConditions definitionsOf() {
		ClothingConditions definitions;
		definitions.all.push_back({.id = "always", .label = "Always", .group = "", .when = {}, .asks = ConditionAsks::Nothing, .amount = {}});
		definitions.all.push_back({.id = "activity", .label = "Doing work", .group = "", .when = {}, .asks = ConditionAsks::Work, .amount = {}});
		definitions.all.push_back({.id = "time", .label = "Time", .group = "", .when = {}, .asks = ConditionAsks::Hours, .amount = {}});
		return definitions;
	}

	class ColonyOutfitsTest : public ::testing::Test {
	  protected:
		static TriggeringCondition condition(const std::string& definition, std::vector<OutfitId> outfits = {}) {
			TriggeringCondition made;
			made.definition = definition;
			made.outfits = std::move(outfits);
			return made;
		}

		std::vector<ConditionId> order() const {
			std::vector<ConditionId> ids;
			for (const TriggeringCondition& each : colony.conditions()) {
				ids.push_back(each.id);
			}
			return ids;
		}

		/// What `id` triggers for `colonist`.
		std::vector<OutfitId> triggeredFor(ecs::EntityID colonist, ConditionId id) const {
			for (const ColonistCondition& each : colony.conditionsOf(colonist)) {
				if (each.condition->id == id) {
					return {each.outfits.begin(), each.outfits.end()};
				}
			}
			ADD_FAILURE() << "no such condition";
			return {};
		}

		const ClothingConditions definitions = definitionsOf();
		ColonyOutfits			 colony{definitions};
		const TypePath			 shirts{.branches = {"Shirts"}, .garment = {}};
	};

	TEST_F(ColonyOutfitsTest, ANewColonyHasNoOutfitsAndEverybodyIsOnAuto) {
		EXPECT_TRUE(colony.outfits().empty());
		EXPECT_TRUE(colony.conditions().empty());
		for (const auto& slot : colony.clothingOf(kAna).slots) {
			EXPECT_FALSE(slot.has_value());
		}
	}

	TEST_F(ColonyOutfitsTest, OutfitsAreMadeNamedAndCopied) {
		const OutfitId logging = colony.createOutfit("Loging");
		colony.renameOutfit(logging, "Logging");
		colony.tick(logging, ClothingSlot::Tops, shirts, true);
		const std::optional<OutfitId> copy = colony.copyOutfit(logging, "Logging 2");
		ASSERT_TRUE(copy.has_value());
		colony.tick(logging, ClothingSlot::Tops, shirts, false);

		EXPECT_EQ(colony.outfit(logging)->name, "Logging");
		EXPECT_TRUE(colony.outfit(logging)->slots[static_cast<size_t>(ClothingSlot::Tops)].nothingTicked());
		EXPECT_EQ(colony.outfit(*copy)->name, "Logging 2");
		EXPECT_FALSE(colony.outfit(*copy)->slots[static_cast<size_t>(ClothingSlot::Tops)].nothingTicked()) << "a copy is its own";
	}

	TEST_F(ColonyOutfitsTest, AlwaysGoesToTheBottomAndTheRestAboveIt) {
		const ConditionId uniform = colony.addCondition(condition("always"));
		const ConditionId logging = colony.addCondition(condition("activity"));
		const ConditionId evening = colony.addCondition(condition("time"));
		EXPECT_EQ(order(), (std::vector{logging, evening, uniform}));

		colony.moveCondition(uniform, 0);
		EXPECT_EQ(order(), (std::vector{uniform, logging, evening})) << "the player can still put it anywhere";
		colony.moveCondition(uniform, 1);
		EXPECT_EQ(order(), (std::vector{logging, uniform, evening}));
		colony.moveCondition(logging, 9);
		EXPECT_EQ(order(), (std::vector{uniform, evening, logging}));
	}

	TEST_F(ColonyOutfitsTest, OneColonistDiffersAndIsPutBack) {
		const OutfitId	  heavy = colony.createOutfit("Heavy");
		const OutfitId	  light = colony.createOutfit("Light");
		const ConditionId work = colony.addCondition(condition("activity", {light}));
		colony.setOutfits(kAna, work, {heavy});
		const ConditionId evening = colony.addCondition(kAna, condition("time", {light})).value();
		const ConditionId uniform = colony.addCondition(kAna, condition("always", {light})).value();

		const std::vector<ColonistCondition> hers = colony.conditionsOf(kAna);
		ASSERT_EQ(hers.size(), 3U);
		EXPECT_EQ(hers[0].from, ConditionFrom::Colonist);
		EXPECT_EQ(hers[0].condition->id, evening) << "what is hers alone counts before the colony's";
		EXPECT_EQ(hers[1].from, ConditionFrom::ColonyChanged);
		EXPECT_EQ(hers[2].condition->id, uniform) << "but what always holds, after";
		EXPECT_EQ(triggeredFor(kAna, work), std::vector{heavy});
		EXPECT_EQ(triggeredFor(kBo, work), std::vector{light});

		colony.setOutfits(kAna, work, {light});
		EXPECT_EQ(colony.conditionsOf(kAna)[1].from, ConditionFrom::Colony) << "the same as the colony's is no difference";

		colony.setOutfits(kAna, work, {});
		EXPECT_EQ(colony.conditionsOf(kAna)[1].from, ConditionFrom::ColonyChanged) << "opting out is one";
		colony.sameAsColony(kAna, work);
		EXPECT_EQ(triggeredFor(kAna, work), std::vector{light});

		colony.sameAsColony(kAna, evening);
		EXPECT_EQ(colony.conditionsOf(kAna).size(), 2U) << "one only she has goes";

		colony.setOutfits(kAna, work, {heavy});
		colony.sameAsColony(kAna);
		ASSERT_EQ(colony.conditionsOf(kAna).size(), 1U);
		EXPECT_EQ(triggeredFor(kAna, work), std::vector{light});
	}

	TEST_F(ColonyOutfitsTest, ASetupIsCopiedWhole) {
		const OutfitId guard = colony.createOutfit("Guard");
		TypeTicks	   ticks;
		ticks.set(shirts, true);
		colony.assign(kAna, guard);
		colony.setSlot(kAna, ClothingSlot::Tops, ticks);
		const ConditionId evening = colony.addCondition(kAna, condition("time", {guard})).value();
		colony.addCondition(kBo, condition("activity"));
		colony.copyClothing(kAna, kBo);
		EXPECT_EQ(colony.clothingOf(kBo).assigned, guard);
		EXPECT_TRUE(colony.clothingOf(kBo).slots[static_cast<size_t>(ClothingSlot::Tops)].has_value());
		ASSERT_EQ(colony.conditionsOf(kBo).size(), 1U);

		colony.setHours(kBo, evening, 18.0, 22.0);
		EXPECT_EQ(colony.conditionsOf(kBo)[0].condition->fromHour, 18.0);
		EXPECT_EQ(colony.conditionsOf(kAna)[0].condition->fromHour, 0.0) << "a copy is their own";
	}

	TEST_F(ColonyOutfitsTest, OneWhoIsGoneIsLeftAloneByEveryWrite) {
		const OutfitId	  guard = colony.createOutfit("Guard");
		const ConditionId work = colony.addCondition(condition("activity"));
		colony.assign(kAna, guard);
		colony.assign(kBo, guard);
		colony.forget(kAna);
		EXPECT_FALSE(colony.clothingOf(kAna).assigned.has_value());

		colony.copyClothing(kAna, kBo);
		EXPECT_EQ(colony.clothingOf(kBo).assigned, guard) << "nothing to copy, so nothing is wiped";
		colony.copyClothing(kBo, kAna);
		colony.assign(kAna, guard);
		colony.setSlot(kAna, ClothingSlot::Tops, TypeTicks{});
		colony.setOutfits(kAna, work, {guard});
		EXPECT_FALSE(colony.addCondition(kAna, condition("time")).has_value());
		EXPECT_FALSE(colony.clothingOf(kAna).assigned.has_value());
		EXPECT_FALSE(colony.clothingOf(kAna).slots[static_cast<size_t>(ClothingSlot::Tops)].has_value());
		EXPECT_TRUE(colony.clothingOf(kAna).changes.empty());
	}

	TEST_F(ColonyOutfitsTest, TheWorkOfAConditionIsSetForTheColonyOrForOneOfTheirOwn) {
		const ConditionId shared = colony.addCondition(condition("activity"));
		const ConditionId hers = colony.addCondition(kAna, condition("activity")).value();
		colony.setWork(shared, "gathering");
		colony.setWork(kAna, hers, "mine");
		colony.setWork(kAna, shared, "cook");
		EXPECT_EQ(colony.conditions()[0].work, "gathering") << "one colonist can't change it for all";
		EXPECT_EQ(colony.conditionsOf(kAna)[0].condition->work, "mine");
	}

	TEST_F(ColonyOutfitsTest, AssigningAnOutfitPutsTheSlotsItNamesBackOnAuto) {
		const OutfitId guard = colony.createOutfit("Guard");
		colony.tick(guard, ClothingSlot::Tops, shirts, true);
		colony.setSlot(kBo, ClothingSlot::Tops, TypeTicks{});
		colony.setSlot(kBo, ClothingSlot::Hands, TypeTicks{});
		colony.assign(kBo, guard);
		EXPECT_FALSE(colony.clothingOf(kBo).slots[static_cast<size_t>(ClothingSlot::Tops)].has_value());
		EXPECT_TRUE(colony.clothingOf(kBo).slots[static_cast<size_t>(ClothingSlot::Hands)].has_value());
	}

	TEST_F(ColonyOutfitsTest, DeletingAnOutfitLeavesNothingPointingAtIt) {
		const OutfitId	  heavy = colony.createOutfit("Heavy");
		const OutfitId	  light = colony.createOutfit("Light");
		const ConditionId work = colony.addCondition(condition("activity", {light}));
		const ConditionId evening = colony.addCondition(condition("time", {heavy, light}));
		const ConditionId hers = colony.addCondition(kAna, condition("time", {heavy})).value();
		colony.setOutfits(kAna, evening, {light});
		colony.setOutfits(kAna, work, {heavy});
		colony.setOutfits(kBo, work, {});
		colony.assign(kBo, heavy);

		colony.deleteOutfit(heavy);
		EXPECT_EQ(colony.outfit(heavy), nullptr);
		EXPECT_EQ(colony.conditions().size(), 2U) << "a condition stays, whatever it triggered";
		EXPECT_EQ(triggeredFor(kBo, evening), std::vector{light});
		EXPECT_TRUE(colony.clothingOf(kAna).changes.empty()) << "what is left is the same as the colony's";
		colony.setOutfits(kBo, evening, {heavy});
		EXPECT_EQ(triggeredFor(kBo, evening), std::vector{light}) << "a deleted outfit is no opting out";
		EXPECT_EQ(triggeredFor(kAna, hers), std::vector<OutfitId>{});
		EXPECT_EQ(triggeredFor(kAna, work), std::vector{light}) << "her difference was that outfit alone, so she does as the colony does";
		EXPECT_EQ(triggeredFor(kBo, work), std::vector<OutfitId>{}) << "he opted out, and still does";
		EXPECT_FALSE(colony.clothingOf(kBo).assigned.has_value());

		colony.setOutfits(kAna, work, {});
		colony.removeCondition(work);
		EXPECT_TRUE(colony.clothingOf(kAna).changes.empty());
	}

	TEST_F(ColonyOutfitsTest, AnOptOutOutlivesTheConditionsLastOutfit) {
		const OutfitId	  heavy = colony.createOutfit("Heavy");
		const ConditionId work = colony.addCondition(condition("activity", {heavy}));
		colony.setOutfits(kBo, work, {});
		colony.deleteOutfit(heavy);
		const OutfitId light = colony.createOutfit("Light");
		colony.setOutfits(work, {light});
		EXPECT_EQ(triggeredFor(kBo, work), std::vector<OutfitId>{});
		EXPECT_EQ(triggeredFor(kAna, work), std::vector{light});
	}

	TEST_F(ColonyOutfitsTest, HoursRunPastMidnightAndWorkIsAnyRowAboveTheOneTheyAreAt) {
		TriggeringCondition night = condition("time");
		night.fromHour = 22.0;
		night.toHour = 6.0;
		TriggeringCondition gathering = condition("activity");
		gathering.work = "gathering";
		TriggeringCondition mining = condition("activity");
		mining.work = "mine";

		Moment moment{.holds = {true, true, true}, .work = {"fell_trees", "gathering"}, .hour = 23.5, .amounts = {}};
		EXPECT_TRUE(holdsIn(night, definitions, moment));
		EXPECT_TRUE(holdsIn(gathering, definitions, moment));
		EXPECT_FALSE(holdsIn(mining, definitions, moment));
		moment.hour = 6.0;
		EXPECT_FALSE(holdsIn(night, definitions, moment));
		night.fromHour = 4.0;
		night.toHour = 7.0;
		EXPECT_TRUE(holdsIn(night, definitions, moment));
		EXPECT_FALSE(holdsIn(condition("gone_with_its_mod"), definitions, moment));
	}

} // namespace
