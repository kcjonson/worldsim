// What somebody would wear, with the shipped weights: the examples of clothing/conditions.md, dressing.md, and
// scenarios.md.

#include "ChooseClothes.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace outfits;
using assets::ClothingSlot;

namespace {

	constexpr ecs::EntityID kAna = 1;
	constexpr ecs::EntityID kBo = 2;

	using Names = std::set<std::string>;

	ClothingConditions definitionsOf() {
		ClothingConditions made;
		const auto		   add = [&](const char* id, bool sensed, ConditionAsks asks, std::optional<ConditionAmount> amount = {}) {
			made.all.push_back({.id = id, .label = id, .group = "", .when = sensed ? std::optional(conditions::Condition{}) : std::nullopt, .asks = asks, .amount = std::move(amount)});
		};
		add("always", false, ConditionAsks::Nothing);
		add("activity", false, ConditionAsks::Work);
		add("time", false, ConditionAsks::Hours);
		add("sleep", true, ConditionAsks::Nothing);
		add("combat", true, ConditionAsks::Nothing);
		add("cold", true, ConditionAsks::Nothing, ConditionAmount{.effect = "warmth", .amount = {}, .atMost = false});
		add("hot", true, ConditionAsks::Nothing, ConditionAmount{.effect = "warmth", .amount = {}, .atMost = true});
		return made;
	}

	class ChooseClothesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			OutfitWeightsLoad load = loadOutfitWeights(test_support::repoRoot() / "assets" / "config" / "outfits" / "weights.xml");
			ASSERT_EQ(load.errors, std::vector<std::string>{});
			weights = load.weights;
			calm();

			define("Underclothes", {ClothingSlot::Underwear}, "", 3.0F);
			define("Shirt", {ClothingSlot::Tops}, "Shirts", 4.0F);
			define("DressShirt", {ClothingSlot::Tops}, "Shirts", 4.0F);
			define("TShirt", {ClothingSlot::Tops}, "Shirts", 1.0F);
			define("Trousers", {ClothingSlot::Bottoms}, "", 4.0F);
			define("Dress", {ClothingSlot::Tops, ClothingSlot::Bottoms}, "Dresses", 6.0F);
			define("Nightshirt", {ClothingSlot::Tops, ClothingSlot::Bottoms}, "Nightclothes", 4.0F);
			define("Sweater", {ClothingSlot::Midlayer}, "Sweaters", 8.0F);
			define("Breastplate", {ClothingSlot::Midlayer}, "Armour", 0.0F);
			define("RainJacket", {ClothingSlot::Outerwear}, "Jackets", 3.0F);
			define("HeavyJacket", {ClothingSlot::Outerwear}, "Jackets", 20.0F);
			define("Coat", {ClothingSlot::Outerwear}, "Coats", 14.0F);
			define("PolarParka", {ClothingSlot::Outerwear}, "Coats", 45.0F);
			define("WorkGloves", {ClothingSlot::Hands}, "Gloves", 1.0F);
			define("Mittens", {ClothingSlot::Hands}, "Mittens", 3.0F);
			define("StrawHat", {ClothingSlot::Head}, "Hats", 0.0F);
			define("WoolHat", {ClothingSlot::Head}, "Hats", 3.0F);
			define("Helmet", {ClothingSlot::Head}, "Helmets", 0.0F);
		}

		void define(const std::string& name, std::vector<ClothingSlot> wornIn, const std::string& type, float warmth) {
			assets::GarmentDef& garment = garments[name];
			garment.wornIn = std::move(wornIn);
			if (!type.empty()) {
				garment.type = {type};
			}
			garment.effects = {{.name = "warmth", .value = warmth}};
		}

		void around(const std::string& name, ecs::EntityID owner, float distance, bool worn = false) {
			const auto found = garments.find(name);
			ASSERT_NE(found, garments.end()) << name;
			candidates.push_back({
				.item = 100 + candidates.size(), .defName = found->first, .garment = &found->second, .owner = owner, .distance = distance, .worn = worn
			});
		}
		/// On Ana, unless `whose` says otherwise.
		void wearing(std::initializer_list<const char*> names, ecs::EntityID whose = kAna) {
			for (const char* name : names) {
				around(name, whose, 0.0F, true);
			}
		}
		void shared(const std::string& name, float distance = 10.0F) { around(name, ecs::kInvalidEntity, distance); }
		void inPack(const std::string& name) { around(name, kAna, 0.0F); }

		// --- What is so ---

		void calm() { moment = {.holds = {true, true, true, false, false, false, false}, .work = {}, .hour = 12.0, .amounts = {}}; }
		void holds(const char* id) { moment.holds[static_cast<size_t>(definitions.find(id) - definitions.all.data())] = true; }
		/// Clothes should come to `degrees` of warmth together.
		void cold(float degrees) {
			holds("cold");
			moment.amounts = {{.effect = "warmth", .amount = degrees, .atMost = false}};
		}
		void hot(float degrees) {
			holds("hot");
			moment.amounts = {{.effect = "warmth", .amount = degrees, .atMost = true}};
		}

		// --- What the player set up ---

		TypeTicks ticksOf(std::initializer_list<const char*> names) const {
			TypeTicks ticks;
			for (const char* name : names) {
				ticks.set({.branches = garments.at(name).type, .garment = name}, true);
			}
			return ticks;
		}
		/// An outfit with each garment ticked in every slot it goes in.
		OutfitId outfit(std::initializer_list<const char*> names) {
			const OutfitId id = colony.createOutfit(*names.begin());
			for (const char* name : names) {
				for (const ClothingSlot slot : garments.at(name).wornIn) {
					colony.tick(id, slot, {.branches = garments.at(name).type, .garment = name}, true);
				}
			}
			return id;
		}
		static TriggeringCondition triggers(const char* definition, std::vector<OutfitId> outfits, const char* work = "") {
			TriggeringCondition made;
			made.definition = definition;
			made.work = work;
			made.outfits = std::move(outfits);
			return made;
		}

		// --- What comes of it ---

		Names wears(ecs::EntityID who = kAna) {
			choice = chooseClothes(colony, who, moment, candidates, weights);
			Names names;
			for (const size_t index : choice.wear) {
				EXPECT_TRUE(names.emplace(candidates[index].defName).second) << candidates[index].defName;
			}
			return names;
		}
		/// The reason nothing asked for in `slot` is worn there, after wears().
		std::string whyNot(ClothingSlot slot, const char* asked) const {
			const std::optional<NotWorn>& notWorn = choice.notWorn[static_cast<size_t>(slot)];
			return notWorn.has_value() ? describe(*notWorn, asked, notWorn->owner == kBo ? "Bo" : "") : "";
		}

		std::map<std::string, assets::GarmentDef> garments;
		const ClothingConditions				  definitions = definitionsOf();
		ColonyOutfits							  colony{definitions};
		OutfitWeights							  weights;
		Moment									  moment;
		std::vector<Candidate>					  candidates;
		ClothesChoice							  choice;
	};

	// ─── On Auto ─────────────────────────────────────────────────────────────────────────────────────────

	TEST_F(ChooseClothesTest, OnAutoTheyCoverThemselvesAndLeaveTheRest) {
		for (const char* name : {"Underclothes", "Shirt", "Trousers", "StrawHat", "Breastplate", "Coat"}) {
			shared(name);
		}
		EXPECT_EQ(wears(), (Names{"Underclothes", "Shirt", "Trousers"}));
	}

	TEST_F(ChooseClothesTest, NothingOfSomebodyElsesIsEverWorn) {
		around("Shirt", kBo, 1.0F);
		around("PolarParka", kBo, 1.0F);
		colony.assign(kAna, outfit({"Shirt", "PolarParka"}));
		cold(40.0F);
		EXPECT_EQ(wears(), Names{});
		EXPECT_EQ(whyNot(ClothingSlot::Outerwear, "coats"), "no coats but Bo's");
	}

	TEST_F(ChooseClothesTest, TheirOwnComesFirstAndNobodyGoesPastTheLimit) {
		shared("Shirt", 5.0F);
		around("DressShirt", kAna, 90.0F);
		shared("Trousers", 101.0F);
		EXPECT_EQ(wears(), Names{"DressShirt"});
	}

	TEST_F(ChooseClothesTest, NobodySwapsBetweenTwoEqualShirts) {
		wearing({"Shirt", "Trousers"});
		inPack("DressShirt");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
	}

	// ─── Garments in several slots ───────────────────────────────────────────────────────────────────────

	TEST_F(ChooseClothesTest, ADressMakesWayForAShirtOnlyWithTrousersToGoWithIt) {
		wearing({"Dress"});
		inPack("Shirt");
		colony.assign(kAna, outfit({"Shirt"}));
		EXPECT_EQ(wears(), Names{"Dress"});
		EXPECT_EQ(whyNot(ClothingSlot::Tops, "shirts"), "would rather wear something else");
		inPack("Trousers");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
	}

	// ─── Outfits and conditions ──────────────────────────────────────────────────────────────────────────

	TEST_F(ChooseClothesTest, FellingTreesInTheColdBringsGlovesFromOneAndACoatFromTheOther) {
		colony.addCondition(triggers("activity", {outfit({"WorkGloves"})}, "gathering"));
		colony.addCondition(triggers("cold", {outfit({"Coat"})}));
		wearing({"Shirt", "Trousers"});
		shared("WorkGloves");
		shared("Coat");
		moment.work = {"fell_trees", "gathering"};
		cold(15.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "WorkGloves", "Coat"}));
	}

	TEST_F(ChooseClothesTest, WhereTwoAskForTheSameSlotTheHigherCountsMore) {
		const ConditionId isCold = colony.addCondition(triggers("cold", {outfit({"Sweater", "Coat"})}));
		colony.addCondition(triggers("combat", {outfit({"Breastplate"})}));
		wearing({"Shirt", "Trousers", "Coat"});
		inPack("Sweater");
		inPack("Breastplate");
		holds("combat");
		cold(25.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Sweater", "Coat"}));
		colony.moveCondition(isCold, 1);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Breastplate", "Coat"}));
	}

	TEST_F(ChooseClothesTest, AColonistsOwnSlotComesBeforeAnyCondition) {
		colony.addCondition(triggers("activity", {outfit({"WorkGloves"})}, "fell_trees"));
		colony.setSlot(kAna, ClothingSlot::Hands, ticksOf({"Mittens"}));
		moment.work = {"fell_trees"};
		inPack("WorkGloves");
		EXPECT_EQ(wears(), Names{}) << "limited to mittens, and there are none";
		EXPECT_EQ(whyNot(ClothingSlot::Hands, "mittens"), "no mittens in the colony");
		shared("Mittens", 60.0F);
		EXPECT_EQ(wears(), Names{"Mittens"});
		EXPECT_EQ(whyNot(ClothingSlot::Hands, "mittens"), "");
	}

	TEST_F(ChooseClothesTest, AnAssignedOutfitIsWornWhateverHoldsAndLeavesTheOtherSlotsOpen) {
		colony.addCondition(triggers("always", {outfit({"StrawHat", "WorkGloves"})}));
		colony.assign(kAna, outfit({"Helmet"}));
		shared("Helmet", 90.0F);
		inPack("StrawHat");
		inPack("WorkGloves");
		EXPECT_EQ(wears(), (Names{"Helmet", "WorkGloves"}));
		colony.setSlot(kAna, ClothingSlot::Head, ticksOf({"StrawHat"}));
		EXPECT_EQ(wears(), (Names{"StrawHat", "WorkGloves"})) << "set by hand after that, so it comes first";
	}

	TEST_F(ChooseClothesTest, AnOutfitOrdersNobody) {
		colony.addCondition(triggers("activity", {outfit({"WorkGloves", "RainJacket"})}, "fell_trees"));
		moment.work = {"fell_trees"};
		wearing({"Shirt", "Trousers", "Coat"});
		inPack("RainJacket");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RainJacket"}));
		EXPECT_EQ(whyNot(ClothingSlot::Hands, "gloves"), "no gloves in the colony");
		cold(40.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"})) << "freezing, they keep a coat the outfit doesn't name";
	}

	TEST_F(ChooseClothesTest, EitherOfTwoOutfitsForOneCondition) {
		colony.addCondition(triggers("sleep", {outfit({"Nightshirt"}), outfit({"TShirt"})}));
		holds("sleep");
		wearing({"Shirt", "Trousers"});
		shared("TShirt");
		EXPECT_EQ(wears(), (Names{"TShirt", "Trousers"}));
	}

	TEST_F(ChooseClothesTest, WhenAConditionEndsWhatWasOnlyForItComesOff) {
		colony.addCondition(triggers("sleep", {outfit({"Nightshirt"})}));
		colony.addCondition(triggers("activity", {outfit({"WorkGloves"})}, "fell_trees"));
		inPack("Shirt");
		inPack("Trousers");
		wearing({"Nightshirt", "WorkGloves"});
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
		candidates.erase(candidates.begin(), candidates.begin() + 2);
		EXPECT_EQ(wears(), Names{"Nightshirt"}) << "with nothing else to put on, they stay in it";
	}

	TEST_F(ChooseClothesTest, WhatWentOnAgainstTheColdStaysOnOnceTheyreWarm) {
		colony.addCondition(triggers("cold", {outfit({"Coat"})}));
		wearing({"Shirt", "Trousers", "Coat"});
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"}));
	}

	TEST_F(ChooseClothesTest, OneDiffersAndOneOptsOut) {
		const ConditionId combat = colony.addCondition(triggers("combat", {outfit({"StrawHat"})}));
		colony.setOutfits(kAna, combat, {outfit({"Helmet"})});
		colony.setOutfits(kBo, combat, {});
		holds("combat");
		shared("Helmet");
		shared("StrawHat");
		EXPECT_EQ(wears(), Names{"Helmet"});
		EXPECT_EQ(wears(kBo), Names{});
		EXPECT_EQ(wears(3), Names{"StrawHat"});
		colony.sameAsColony(kAna);
		EXPECT_EQ(wears(), Names{"StrawHat"});
	}

	// ─── A slot's own ticks ──────────────────────────────────────────────────────────────────────────────

	TEST_F(ChooseClothesTest, OnlyDressShirts) {
		wearing({"Shirt", "Trousers"});
		colony.setSlot(kAna, ClothingSlot::Tops, ticksOf({"DressShirt"}));
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"})) << "with none to be had, a shirt never just comes off";
		EXPECT_EQ(whyNot(ClothingSlot::Tops, "dress shirts"), "no dress shirts in the colony");
		shared("DressShirt", 120.0F);
		wears();
		EXPECT_EQ(whyNot(ClothingSlot::Tops, "dress shirts"), "no dress shirts close enough");
		shared("DressShirt", 80.0F);
		EXPECT_EQ(wears(), (Names{"DressShirt", "Trousers"}));
		colony.setSlot(kAna, ClothingSlot::Tops, std::nullopt);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"})) << "back on Auto";
	}

	TEST_F(ChooseClothesTest, AnythingButTheStrawHat) {
		TypeTicks ticks;
		ticks.set({}, true);
		ticks.set({.branches = {"Hats"}, .garment = "StrawHat"}, false);
		colony.setSlot(kAna, ClothingSlot::Head, ticks);
		wearing({"StrawHat"});
		EXPECT_EQ(wears(), Names{});
		shared("WoolHat");
		EXPECT_EQ(wears(), Names{"WoolHat"});
	}

	// ─── Enough, and not much more ───────────────────────────────────────────────────────────────────────

	TEST_F(ChooseClothesTest, TheHeavyJacketIsEnoughSoTheyLeaveThePolarParka) {
		wearing({"Shirt", "Trousers"});
		shared("HeavyJacket", 20.0F);
		shared("PolarParka", 20.0F);
		cold(25.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "HeavyJacket"}));
		candidates.back().owner = kAna;
		candidates.back().distance = 0.0F;
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "PolarParka"})) << "theirs and at hand, where the jacket is a walk";
	}

	TEST_F(ChooseClothesTest, ASweaterUnderTheCoatTheyOwnIsEnough) {
		wearing({"Shirt", "Trousers", "Coat"});
		shared("Sweater");
		shared("PolarParka");
		cold(27.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat", "Sweater"}));
	}

	TEST_F(ChooseClothesTest, WithNothingEnoughTheyTakeWhatComesClosest) {
		wearing({"Shirt", "Trousers"});
		shared("RainJacket");
		shared("Coat");
		cold(60.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"}));
	}

	TEST_F(ChooseClothesTest, FromAmongTheTypesTickedTheyPickTheOneThatIsEnough) {
		wearing({"Shirt", "Trousers"});
		for (const char* name : {"RainJacket", "PolarParka", "HeavyJacket", "Coat"}) {
			shared(name);
		}
		colony.setSlot(kAna, ClothingSlot::Outerwear, ticksOf({"RainJacket", "PolarParka", "HeavyJacket"}));
		cold(25.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "HeavyJacket"}));
	}

	TEST_F(ChooseClothesTest, TooHotTheyTakeOffWhatIsOverTheShirtAndSwapForLighter) {
		wearing({"Shirt", "Trousers", "Sweater", "Coat"});
		hot(3.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
		inPack("TShirt");
		EXPECT_EQ(wears(), (Names{"TShirt", "Trousers"}));
	}

	TEST_F(ChooseClothesTest, AWoolCoatIsWarmerThanALinenOne) {
		assets::ItemProperties wool;
		wool.effectFactors = {{.name = "warmth", .factor = 1.3F}};
		assets::ItemProperties linen;
		linen.effectFactors = {{.name = "warmth", .factor = 0.8F}};
		const assets::GarmentDef& coat = garments.at("Coat");
		EXPECT_FLOAT_EQ(effectOf(coat, &wool, "warmth"), 18.2F);
		EXPECT_FLOAT_EQ(effectOf(coat, &linen, "warmth"), 11.2F);
		EXPECT_FLOAT_EQ(effectOf(coat, &wool, "radiation"), 0.0F);

		wearing({"Shirt", "Trousers"});
		shared("Coat");
		candidates.back().material = &linen;
		shared("Coat");
		candidates.back().material = &wool;
		cold(23.0F);
		wears();
		EXPECT_TRUE(std::ranges::find(choice.wear, size_t{3}) != choice.wear.end());
	}

} // namespace
