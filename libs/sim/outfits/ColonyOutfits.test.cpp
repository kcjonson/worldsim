// What the clothing screens can do (clothing/screens.md), and what happens to whatever referred to something deleted.

#include "ColonyOutfits.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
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

		static TypeTicks ticksOf(const TypePath& at) {
			TypeTicks ticks;
			ticks.set(at, true, {});
			return ticks;
		}

		std::vector<ConditionId> order() const {
			std::vector<ConditionId> ids;
			for (const TriggeringCondition& each : colony.conditions()) {
				ids.push_back(each.id);
			}
			return ids;
		}

		std::vector<ConditionId> orderFor(ecs::EntityID colonist) const {
			std::vector<ConditionId> ids;
			for (const ColonistCondition& each : colony.conditionsOf(colonist)) {
				ids.push_back(each.condition->id);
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
		colony.setSlot(logging, ClothingSlot::Tops, ticksOf(shirts));
		const std::optional<OutfitId> copy = colony.copyOutfit(logging, "Logging 2");
		ASSERT_TRUE(copy.has_value());
		colony.setSlot(logging, ClothingSlot::Tops, {});

		EXPECT_EQ(colony.outfit(logging)->name, "Logging");
		EXPECT_TRUE(colony.outfit(logging)->slots[static_cast<size_t>(ClothingSlot::Tops)].noneTicked());
		EXPECT_EQ(colony.outfit(*copy)->name, "Logging 2");
		EXPECT_FALSE(colony.outfit(*copy)->slots[static_cast<size_t>(ClothingSlot::Tops)].noneTicked()) << "a copy is its own";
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

	TEST_F(ColonyOutfitsTest, AConditionOfTheirOwnKeepsItsPlaceByTheColonysConditionBelowIt) {
		const ConditionId logging = colony.addCondition(condition("activity"));
		const ConditionId evening = colony.addCondition(condition("time"));
		const ConditionId mining = colony.addCondition(kAna, condition("activity")).value();
		const ConditionId uniform = colony.addCondition(kAna, condition("always")).value();
		EXPECT_EQ(orderFor(kAna), (std::vector{mining, logging, evening, uniform}));

		colony.moveCondition(kAna, mining, 1);
		EXPECT_EQ(orderFor(kAna), (std::vector{logging, mining, evening, uniform}));
		colony.moveCondition(kAna, uniform, 1);
		EXPECT_EQ(orderFor(kAna), (std::vector{logging, uniform, mining, evening}));
		colony.moveCondition(kAna, logging, 3);
		EXPECT_EQ(orderFor(kAna), (std::vector{logging, uniform, mining, evening})) << "the colony's order is not hers to change";
		colony.copyClothing(kAna, kBo);

		colony.moveCondition(evening, 0);
		EXPECT_EQ(orderFor(kAna), (std::vector{uniform, mining, evening, logging})) << "they go where the one below them goes";
		colony.moveCondition(kAna, mining, 9);
		EXPECT_EQ(orderFor(kAna), (std::vector{uniform, evening, logging, mining}));
		colony.moveCondition(kAna, mining, 2);
		colony.removeCondition(evening);
		EXPECT_EQ(orderFor(kAna), (std::vector{uniform, mining, logging}));
		EXPECT_EQ(orderFor(kBo), (std::vector{uniform, mining, logging}));
		colony.removeCondition(logging);
		EXPECT_EQ(orderFor(kBo), (std::vector{uniform, mining}));
	}

	TEST_F(ColonyOutfitsTest, TheColonysFirstConditionGoesBelowTheirOwnButForWhatAlwaysHolds) {
		const ConditionId mining = colony.addCondition(kAna, condition("activity")).value();
		const ConditionId uniform = colony.addCondition(kAna, condition("always")).value();
		const ConditionId evening = colony.addCondition(condition("time"));
		EXPECT_EQ(orderFor(kAna), (std::vector{mining, evening, uniform}));
	}

	TEST_F(ColonyOutfitsTest, ASetupIsCopiedWhole) {
		const OutfitId guard = colony.createOutfit("Guard");
		colony.assign(kAna, guard);
		colony.setSlot(kAna, ClothingSlot::Tops, ticksOf(shirts));
		colony.tellToWear(kAna, {.item = 7, .slots = {ClothingSlot::Head}});
		colony.tellToWear(kBo, {.item = 8, .slots = {ClothingSlot::Hands}});
		const ConditionId evening = colony.addCondition(kAna, condition("time", {guard})).value();
		colony.addCondition(kBo, condition("activity"));
		colony.copyClothing(kAna, kBo);
		EXPECT_EQ(colony.clothingOf(kBo).assigned, guard);
		EXPECT_TRUE(colony.clothingOf(kBo).slots[static_cast<size_t>(ClothingSlot::Tops)].has_value());
		ASSERT_EQ(colony.conditionsOf(kBo).size(), 1U);
		EXPECT_TRUE(colony.clothingOf(kBo).told.empty()) << "one hat can't be worn by two, and what he was told is replaced";
		colony.copyClothing(kAna, kAna);
		EXPECT_EQ(colony.toldToWear(7), kAna);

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
		colony.setSlot(kAna, ClothingSlot::Tops, ticksOf(shirts));
		colony.tellToWear(kBo, {.item = 7, .slots = {ClothingSlot::Head}});
		colony.tellToWear(kAna, {.item = 7, .slots = {ClothingSlot::Head}});
		EXPECT_EQ(colony.toldToWear(7), kBo);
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
		colony.setSlot(guard, ClothingSlot::Tops, ticksOf(shirts));
		colony.setSlot(kBo, ClothingSlot::Tops, ticksOf(shirts));
		colony.setSlot(kBo, ClothingSlot::Hands, ticksOf({.branches = {"Gloves"}, .garment = {}}));
		colony.assign(kBo, guard);
		EXPECT_FALSE(colony.clothingOf(kBo).slots[static_cast<size_t>(ClothingSlot::Tops)].has_value());
		EXPECT_TRUE(colony.clothingOf(kBo).slots[static_cast<size_t>(ClothingSlot::Hands)].has_value());
		colony.setSlot(kBo, ClothingSlot::Hands, TypeTicks{});
		EXPECT_FALSE(colony.clothingOf(kBo).slots[static_cast<size_t>(ClothingSlot::Hands)].has_value()) << "no box ticked is Auto";
	}

	TEST_F(ColonyOutfitsTest, UntickingEveryTypeOneByOnePutsTheSlotOnAuto) {
		const auto garment = [](const char* name) { return assets::GarmentType{.name = name, .garment = name, .children = {}}; };
		const assets::GarmentType types{
			.name = "All tops",
			.garment = {},
			.children = {{.name = "Shirts", .garment = {}, .children = {garment("DressShirt"), garment("TShirt")}}, garment("Smock")}
		};
		TypeTicks ticks = TypeTicks::startOf(ClothingSlot::Tops);
		for (const TypePath& each : {
				 TypePath{.branches = {"Shirts"}, .garment = "DressShirt"},
				 TypePath{.branches = {}, .garment = "Smock"},
				 TypePath{.branches = {"Shirts"}, .garment = "TShirt"},
			 }) {
			colony.setSlot(kAna, ClothingSlot::Tops, ticks);
			EXPECT_TRUE(colony.clothingOf(kAna).slots[static_cast<size_t>(ClothingSlot::Tops)].has_value());
			ticks.set(each, false, types);
		}
		colony.setSlot(kAna, ClothingSlot::Tops, ticks);
		EXPECT_FALSE(colony.clothingOf(kAna).slots[static_cast<size_t>(ClothingSlot::Tops)].has_value());
	}

	TEST_F(ColonyOutfitsTest, AGarmentTheyWereToldToWearEndsWhenItsSlotsAreSetOrItIsNoLongerTheirs) {
		constexpr ecs::EntityID kDress = 7;
		constexpr ecs::EntityID kHat = 8;
		const ToldToWear		dress{.item = kDress, .slots = {ClothingSlot::Tops, ClothingSlot::Bottoms}};
		const ToldToWear		hat{.item = kHat, .slots = {ClothingSlot::Head}};
		const auto				tell = [&] {
			colony.tellToWear(kAna, dress);
			colony.tellToWear(kAna, hat);
			EXPECT_EQ(colony.toldToWear(kDress), kAna);
		};

		colony.setSlot(kAna, ClothingSlot::Bottoms, ticksOf(shirts));
		tell();
		EXPECT_FALSE(colony.clothingOf(kAna).slots[static_cast<size_t>(ClothingSlot::Bottoms)].has_value()) << "it takes the place of the ticks";
		colony.setSlot(kAna, ClothingSlot::Bottoms, std::nullopt);
		EXPECT_EQ(colony.toldToWear(kDress), ecs::kInvalidEntity) << "from both its slots";
		tell();
		colony.setSlot(kAna, ClothingSlot::Tops, ticksOf(shirts));
		EXPECT_EQ(colony.toldToWear(kDress), ecs::kInvalidEntity);

		tell();
		const OutfitId guard = colony.createOutfit("Guard");
		colony.setSlot(guard, ClothingSlot::Tops, ticksOf(shirts));
		colony.assign(kAna, guard);
		EXPECT_EQ(colony.toldToWear(kDress), ecs::kInvalidEntity) << "the outfit names one of its slots";

		tell();
		colony.tellToWear(kAna, {.item = 9, .slots = {ClothingSlot::Bottoms}});
		EXPECT_EQ(colony.toldToWear(kDress), ecs::kInvalidEntity) << "something else for a slot of it";
		tell();
		colony.tellToWear(kBo, dress);
		EXPECT_EQ(colony.toldToWear(kDress), kBo);
		EXPECT_EQ(colony.clothingOf(kAna).told.size(), 1U);

		tell();
		colony.garmentIsGone(kDress);
		EXPECT_EQ(colony.toldToWear(kDress), ecs::kInvalidEntity);
		tell();
		colony.ownerChanged(kDress, kAna);
		EXPECT_EQ(colony.toldToWear(kDress), kAna) << "putting it on makes it hers";
		colony.ownerChanged(kDress, kBo);
		EXPECT_EQ(colony.toldToWear(kDress), ecs::kInvalidEntity);
		EXPECT_EQ(colony.toldToWear(kHat), kAna) << "none of that is about the hat";
		colony.forget(kAna);
		EXPECT_EQ(colony.toldToWear(kHat), ecs::kInvalidEntity);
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
		EXPECT_EQ(colony.clothingOf(kAna).changes.size(), 1U) << "a difference it wasn't in is left alone";
		colony.setOutfits(kBo, evening, {heavy});
		EXPECT_EQ(triggeredFor(kBo, evening), std::vector{light}) << "a deleted outfit is no opting out";
		EXPECT_EQ(triggeredFor(kAna, hers), std::vector<OutfitId>{});
		EXPECT_EQ(triggeredFor(kAna, work), std::vector{light}) << "her difference was that outfit alone, so she does as the colony does";
		EXPECT_EQ(triggeredFor(kBo, work), std::vector<OutfitId>{}) << "he opted out, and still does";
		EXPECT_FALSE(colony.clothingOf(kBo).assigned.has_value());

		colony.setOutfits(kAna, work, {});
		colony.removeCondition(work);
		EXPECT_FALSE(colony.clothingOf(kAna).changes.contains(work));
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

	TEST_F(ColonyOutfitsTest, AnOptOutMadeBeforeTheConditionHasAnyOutfitIsKept) {
		const ConditionId work = colony.addCondition(condition("activity"));
		colony.setOutfits(kBo, work, {});
		const OutfitId light = colony.createOutfit("Light");
		colony.setOutfits(work, {light});
		EXPECT_EQ(triggeredFor(kBo, work), std::vector<OutfitId>{});
		EXPECT_EQ(triggeredFor(kAna, work), std::vector{light});
	}

	TEST_F(ColonyOutfitsTest, DeletingAnOutfitDropsOnlyTheDifferencesItWasIn) {
		const OutfitId	  heavy = colony.createOutfit("Heavy");
		const OutfitId	  light = colony.createOutfit("Light");
		const OutfitId	  sunday = colony.createOutfit("Sunday best");
		const ConditionId work = colony.addCondition(condition("activity", {light}));
		colony.setOutfits(kAna, work, {heavy});
		colony.setOutfits(kBo, work, {heavy, sunday});
		colony.setOutfits(work, {heavy});
		colony.deleteOutfit(sunday);
		EXPECT_EQ(colony.conditionsOf(kAna)[0].from, ConditionFrom::Colony) << "the colony has come to do as she does";
		EXPECT_EQ(colony.conditionsOf(kBo)[0].from, ConditionFrom::Colony) << "what is left is what the colony has";
		colony.setOutfits(work, {light});
		EXPECT_EQ(colony.conditionsOf(kAna)[0].from, ConditionFrom::ColonyChanged) << "it had nothing to do with this one";
		EXPECT_EQ(triggeredFor(kAna, work), std::vector{heavy});
		EXPECT_EQ(colony.conditionsOf(kBo)[0].from, ConditionFrom::Colony);
	}

	TEST_F(ColonyOutfitsTest, AColonistsRevisionMovesOnlyWithWhatTheyAreAskedToWear) {
		const OutfitId logging = colony.createOutfit("Logging");
		const OutfitId heavy = colony.createOutfit("Heavy");
		const OutfitId guard = colony.createOutfit("Guard");
		uint64_t	   anas = colony.revisionOf(kAna);
		uint64_t	   bos = colony.revisionOf(kBo);
		// Who `written` is about, by whose revision moved with it.
		const auto		 movedFor = [&](const auto& write) {
			  const uint64_t before = colony.revision();
			  write();
			  EXPECT_GT(colony.revision(), before) << "a screen shows it";
			  std::string who;
			  who += std::exchange(anas, colony.revisionOf(kAna)) != anas ? "Ana" : "";
			  who += std::exchange(bos, colony.revisionOf(kBo)) != bos ? "Bo" : "";
			  return who;
		};
		ConditionId work{};
		EXPECT_EQ(movedFor([&] { work = colony.addCondition(condition("activity", {logging})); }), "AnaBo");
		EXPECT_EQ(movedFor([&] { colony.setOutfits(kAna, work, {heavy}); }), "Ana");
		EXPECT_EQ(movedFor([&] { colony.assign(kBo, guard); }), "Bo");
		EXPECT_EQ(movedFor([&] { colony.setSlot(logging, ClothingSlot::Tops, ticksOf(shirts)); }), "Bo") << "Ana has another there";
		EXPECT_EQ(movedFor([&] { colony.setSlot(heavy, ClothingSlot::Tops, ticksOf(shirts)); }), "Ana");
		EXPECT_EQ(movedFor([&] { colony.setSlot(guard, ClothingSlot::Tops, ticksOf(shirts)); }), "Bo") << "assigned it";
		EXPECT_EQ(movedFor([&] { colony.renameOutfit(guard, "Sentry"); }), "");
		EXPECT_EQ(movedFor([&] { colony.tellToWear(kAna, {.item = 7, .slots = {ClothingSlot::Head}}); }), "Ana");
		EXPECT_EQ(movedFor([&] { colony.garmentIsGone(7); }), "Ana");
		EXPECT_EQ(movedFor([&] { colony.deleteOutfit(guard); }), "Bo");
		EXPECT_EQ(movedFor([&] { colony.deleteOutfit(logging); }), "AnaBo") << "the condition is the colony's";
		EXPECT_EQ(movedFor([&] { colony.setWork(work, "gathering"); }), "AnaBo");
		const ConditionId hers = colony.addCondition(kAna, condition("time")).value();
		anas = colony.revisionOf(kAna);
		EXPECT_EQ(movedFor([&] { colony.moveCondition(kAna, hers, 1); }), "Ana") << "her order counts as much as what is in it";

		const uint64_t before = colony.revision();
		colony.garmentIsGone(7);
		colony.deleteOutfit(guard);
		EXPECT_EQ(colony.revision(), before) << "neither was there";
	}

	TEST_F(ColonyOutfitsTest, AColonistsRevisionMovesOnlyWithWhatTheyAreAskedToWear) {
		const OutfitId logging = colony.createOutfit("Logging");
		const OutfitId heavy = colony.createOutfit("Heavy");
		const OutfitId guard = colony.createOutfit("Guard");
		uint64_t	   anas = colony.revisionOf(kAna);
		uint64_t	   bos = colony.revisionOf(kBo);
		// Who `written` is about, by whose revision moved with it.
		const auto		 movedFor = [&](const auto& write) {
			  const uint64_t before = colony.revision();
			  write();
			  EXPECT_GT(colony.revision(), before) << "a screen shows it";
			  std::string who;
			  who += std::exchange(anas, colony.revisionOf(kAna)) != anas ? "Ana" : "";
			  who += std::exchange(bos, colony.revisionOf(kBo)) != bos ? "Bo" : "";
			  return who;
		};
		ConditionId work{};
		EXPECT_EQ(movedFor([&] { work = colony.addCondition(condition("activity", {logging})); }), "AnaBo");
		EXPECT_EQ(movedFor([&] { colony.setOutfits(kAna, work, {heavy}); }), "Ana");
		EXPECT_EQ(movedFor([&] { colony.assign(kBo, guard); }), "Bo");
		EXPECT_EQ(movedFor([&] { colony.setSlot(logging, ClothingSlot::Tops, ticksOf(shirts)); }), "Bo") << "Ana has another there";
		EXPECT_EQ(movedFor([&] { colony.setSlot(heavy, ClothingSlot::Tops, ticksOf(shirts)); }), "Ana");
		EXPECT_EQ(movedFor([&] { colony.setSlot(guard, ClothingSlot::Tops, ticksOf(shirts)); }), "Bo") << "assigned it";
		EXPECT_EQ(movedFor([&] { colony.renameOutfit(guard, "Sentry"); }), "");
		EXPECT_EQ(movedFor([&] { colony.tellToWear(kAna, {.item = 7, .slots = {ClothingSlot::Head}}); }), "Ana");
		EXPECT_EQ(movedFor([&] { colony.garmentIsGone(7); }), "Ana");
		EXPECT_EQ(movedFor([&] { colony.deleteOutfit(guard); }), "Bo");
		EXPECT_EQ(movedFor([&] { colony.deleteOutfit(logging); }), "AnaBo") << "the condition is the colony's";
		EXPECT_EQ(movedFor([&] { colony.setWork(work, "gathering"); }), "AnaBo");

		const uint64_t before = colony.revision();
		colony.garmentIsGone(7);
		colony.deleteOutfit(guard);
		EXPECT_EQ(colony.revision(), before) << "neither was there";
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
