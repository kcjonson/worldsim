// What somebody would wear, with the shipped weights: the examples of clothing/conditions.md, dressing.md, and
// scenarios.md.

#include "ChooseClothes.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <map>
#include <random>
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
		add("cold", true, ConditionAsks::Nothing, ConditionAmount{.effect = "warmth", .amount = {}, .atMost = false, .staysOn = true});
		add("hot", true, ConditionAsks::Nothing, ConditionAmount{.effect = "warmth", .amount = {}, .atMost = true, .staysOn = true});
		add("radiation", true, ConditionAsks::Nothing, ConditionAmount{.effect = "radiation", .amount = {}});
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
			define("WoolShirt", {ClothingSlot::Tops}, "Shirts", 5.2F);
			define("RadiationSuit", {ClothingSlot::Outerwear}, "Suits", 2.0F);
			garments.at("RadiationSuit").effects.push_back({.name = "radiation", .value = 30.0F});
			define("Suit", {ClothingSlot::Tops, ClothingSlot::Bottoms, ClothingSlot::Outerwear, ClothingSlot::Hands}, "Suits", 2.0F);
			define("Shoes", {ClothingSlot::Footwear}, "", 1.0F);
			define("Boots", {ClothingSlot::Footwear}, "", 2.0F);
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
				.item = 100 + candidates.size(), .defName = found->first, .garment = &found->second, .owner = owner, .distance = distance, .worn = worn, .putOnFor = {}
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

		void calm() { moment = {.holds = {true, true, true, false, false, false, false, false}, .work = {}, .hour = 12.0, .amounts = {}}; }
		size_t indexOf(const char* id) const { return static_cast<size_t>(definitions.find(id) - definitions.all.data()); }
		void   holds(const char* id) { moment.holds[indexOf(id)] = true; }
		void   holdsBy(const char* id, float amount) {
			  holds(id);
			  std::erase_if(moment.amounts, [&](const AmountNow& each) { return each.definition == indexOf(id); });
			  moment.amounts.push_back({.definition = indexOf(id), .amount = amount});
		}
		/// Clothes should come to `degrees` of warmth together, or at most to that.
		void cold(float degrees) { holdsBy("cold", degrees); }
		void hot(float degrees) { holdsBy("hot", degrees); }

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

		/// What they'd have on. Whatever that is, once it is on they'd choose it again.
		Names wears(ecs::EntityID who = kAna) {
			choice = chooseClothes(colony, who, moment, candidates, weights);
			const std::vector<Candidate> changed = afterChanging(who);
			EXPECT_EQ(namesOf(chooseClothes(colony, who, moment, changed, weights)), namesOf(choice)) << "and again, with those on";
			return namesOf(choice);
		}
		/// They change into what wears() last said.
		void change() { candidates = afterChanging(kAna); }

		std::vector<Candidate> afterChanging(ecs::EntityID who) const {
			std::vector<Candidate> changed = candidates;
			for (Candidate& candidate : changed) {
				candidate.worn = candidate.worn && candidate.owner != who;
				candidate.putOnFor = {};
			}
			for (const Worn& each : choice.wear) {
				changed[each.candidate].owner = who;
				changed[each.candidate].distance = 0.0F;
				changed[each.candidate].worn = true;
				changed[each.candidate].putOnFor = each.putOnFor;
			}
			return changed;
		}
		Names namesOf(const ClothesChoice& chosen) const {
			Names names;
			for (const Worn& each : chosen.wear) {
				EXPECT_TRUE(names.emplace(candidates[each.candidate].defName).second) << candidates[each.candidate].defName;
			}
			return names;
		}
		const SlotAnswer& answer(ClothingSlot slot) const { return choice.slots[static_cast<size_t>(slot)]; }
		/// The reason what was asked for first in `slot` isn't worn there, after wears().
		std::string whyNot(ClothingSlot slot, const char* asked) const {
			const std::optional<NotWorn>& notWorn = answer(slot).notWorn;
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

	TEST_F(ChooseClothesTest, ANightshirtNeverBeatsAnAssignedOutfitThatNamesOnlyTops) {
		const ConditionId sleep = colony.addCondition(triggers("sleep", {outfit({"Nightshirt"})}));
		colony.assign(kAna, outfit({"Shirt"}));
		holds("sleep");
		wearing({"Trousers"});
		shared("Shirt", 99.0F);
		inPack("Nightshirt");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
		EXPECT_EQ(answer(ClothingSlot::Tops).wornFor->from, AskedFrom::Assigned);
		EXPECT_EQ(answer(ClothingSlot::Bottoms).notWorn->askedBy.condition, sleep);
		EXPECT_EQ(whyNot(ClothingSlot::Bottoms, "nightshirt"), "would rather wear something else");
		candidates.erase(candidates.begin() + 1);
		EXPECT_EQ(wears(), Names{"Nightshirt"}) << "no shirt in reach, so nothing ranks above it";
	}

	TEST_F(ChooseClothesTest, ASuitInFourSlotsNeverBeatsTicksInOneOfThem) {
		colony.addCondition(triggers("always", {outfit({"Suit"})}));
		colony.setSlot(kAna, ClothingSlot::Hands, ticksOf({"Mittens"}));
		wearing({"Shirt", "Trousers"});
		shared("Mittens", 99.0F);
		inPack("Suit");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Mittens"}));
		EXPECT_EQ(whyNot(ClothingSlot::Outerwear, "suit"), "would rather go without");
		colony.setSlot(kAna, ClothingSlot::Hands, std::nullopt);
		EXPECT_EQ(wears(), Names{"Suit"});
	}

	TEST_F(ChooseClothesTest, ASuitInFourSlotsNeverBeatsAHigherConditionInOneOfThem) {
		const ConditionId combat = colony.addCondition(triggers("combat", {outfit({"RainJacket"})}));
		colony.addCondition(triggers("sleep", {outfit({"Suit"})}));
		holds("combat");
		holds("sleep");
		wearing({"Shirt", "Trousers"});
		shared("RainJacket", 99.0F);
		inPack("Suit");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RainJacket"}));
		colony.moveCondition(combat, 1);
		EXPECT_EQ(wears(), Names{"Suit"});
	}

	TEST_F(ChooseClothesTest, OfTwoWornInOneSlotOnlyOneStays) {
		wearing({"Shirt", "Trousers", "DressShirt"});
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
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RainJacket"}));
		cold(60.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"})) << "freezing, they keep a coat the outfit doesn't name";
	}

	// The breastplate leaves them about 38 degrees short at 42, 45 at 48, and 58 at 60.
	TEST_F(ChooseClothesTest, TheOrderHoldsUntilTheColdIsExtreme) {
		const OutfitId plate = outfit({"Breastplate"});
		colony.addCondition(triggers("combat", {plate}));
		colony.addCondition(triggers("cold", {outfit({"Sweater"})}));
		holds("combat");
		wearing({"Shirt", "Trousers"});
		inPack("Sweater");
		inPack("Breastplate");
		const Names inPlate{"Shirt", "Trousers", "Breastplate"};
		const Names inSweater{"Shirt", "Trousers", "Sweater"};
		for (const float degrees : {5.0F, 26.0F, 42.0F}) {
			cold(degrees);
			EXPECT_EQ(wears(), inPlate) << degrees;
		}
		cold(48.0F);
		EXPECT_EQ(wears(), inSweater);

		colony.assign(kAna, plate);
		EXPECT_EQ(wears(), inPlate) << "what was asked of them holds longer";
		cold(60.0F);
		EXPECT_EQ(wears(), inSweater);

		colony.assign(kAna, std::nullopt);
		colony.setSlot(kAna, ClothingSlot::Midlayer, ticksOf({"Breastplate"}));
		EXPECT_EQ(wears(), inSweater);
		cold(48.0F);
		EXPECT_EQ(wears(), inPlate);
	}

	TEST_F(ChooseClothesTest, AnAskNobodyCanMeetTakesNoPlaceHoweverManyThereAre) {
		const ConditionId combat = colony.addCondition(triggers("combat", {outfit({"Helmet"})}));
		colony.addCondition(triggers("sleep", {outfit({"WoolHat"})}));
		colony.addCondition(triggers("activity", {outfit({"Helmet"})}, "fell_trees"));
		const ConditionId last = colony.addCondition(triggers("always", {outfit({"StrawHat"})}));
		holds("combat");
		holds("sleep");
		moment.work = {"fell_trees"};
		shared("StrawHat", 99.0F);
		EXPECT_EQ(wears(), Names{"StrawHat"});
		EXPECT_EQ(answer(ClothingSlot::Head).wornFor->condition, last);
		EXPECT_EQ(answer(ClothingSlot::Head).notWorn->askedBy.condition, combat);
		EXPECT_EQ(whyNot(ClothingSlot::Head, "helmet"), "no helmet in the colony");
		shared("WoolHat", 99.0F);
		EXPECT_EQ(wears(), Names{"WoolHat"});
	}

	TEST_F(ChooseClothesTest, WhatMeetsTwoAsksForASlotBeatsWhatMeetsOnlyTheHigher) {
		colony.addCondition(triggers("combat", {outfit({"Shirt", "WoolShirt"})}));
		colony.addCondition(triggers("sleep", {outfit({"WoolShirt"})}));
		holds("combat");
		holds("sleep");
		wearing({"Shirt", "Trousers"});
		shared("WoolShirt", 99.0F);
		EXPECT_EQ(wears(), (Names{"WoolShirt", "Trousers"}));
	}

	TEST_F(ChooseClothesTest, TheirOwnConditionCountsBeforeTheColonysUnlessItAlwaysHolds) {
		colony.addCondition(triggers("sleep", {outfit({"WoolHat"})}));
		colony.addCondition(kAna, triggers("always", {outfit({"StrawHat"})}));
		holds("sleep");
		inPack("WoolHat");
		inPack("StrawHat");
		EXPECT_EQ(wears(), Names{"WoolHat"});
		colony.addCondition(kAna, triggers("sleep", {outfit({"StrawHat"})}));
		EXPECT_EQ(wears(), Names{"StrawHat"});
	}

	TEST_F(ChooseClothesTest, EitherOfTwoOutfitsForOneCondition) {
		colony.addCondition(triggers("activity", {outfit({"WorkGloves"}), outfit({"Mittens"})}, "fell_trees"));
		moment.work = {"fell_trees"};
		shared("WorkGloves", 60.0F);
		shared("Mittens", 10.0F);
		EXPECT_EQ(wears(), Names{"Mittens"}) << "the nearer";
		candidates[0].owner = kAna;
		EXPECT_EQ(wears(), Names{"WorkGloves"}) << "their own";
	}

	TEST_F(ChooseClothesTest, PiecesOfTwoOutfitsForOneConditionMayMix) {
		define("RedShirt", {ClothingSlot::Tops}, "Shirts", 4.0F);
		define("RedTrousers", {ClothingSlot::Bottoms}, "", 4.0F);
		define("BlueShirt", {ClothingSlot::Tops}, "Shirts", 4.0F);
		define("BlueTrousers", {ClothingSlot::Bottoms}, "", 4.0F);
		colony.addCondition(triggers("activity", {outfit({"RedShirt", "RedTrousers"}), outfit({"BlueShirt", "BlueTrousers"})}, "fell_trees"));
		moment.work = {"fell_trees"};
		wearing({"Shirt", "Trousers"});
		shared("RedShirt", 10.0F);
		shared("RedTrousers", 60.0F);
		shared("BlueShirt", 60.0F);
		shared("BlueTrousers", 10.0F);
		EXPECT_EQ(wears(), (Names{"RedShirt", "BlueTrousers"}));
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

	TEST_F(ChooseClothesTest, WhatWentOnAgainstTheColdStaysOnThoughALoggingOutfitNamesIt) {
		colony.addCondition(triggers("activity", {outfit({"Coat"})}, "fell_trees"));
		wearing({"Shirt", "Trousers"});
		inPack("Coat");
		const Names inCoat{"Shirt", "Trousers", "Coat"};
		cold(20.0F);
		EXPECT_EQ(wears(), inCoat);
		change();
		calm();
		EXPECT_EQ(wears(), inCoat);
		hot(10.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"})) << "a reason to take it off";
	}

	TEST_F(ChooseClothesTest, WhatWentOnForAConditionWithNoOppositeComesOff) {
		wearing({"Shirt", "Trousers", "Coat"});
		shared("RadiationSuit");
		holdsBy("radiation", 20.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RadiationSuit"}));
		change();
		calm();
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
	}

	TEST_F(ChooseClothesTest, ANightshirtComesOffInTheMorningHoweverItWasTicked) {
		const TypePath nightshirt{.branches = {"Nightclothes"}, .garment = "Nightshirt"};
		for (const ClothingSlot slot : {ClothingSlot::Tops, ClothingSlot::Bottoms}) {
			const OutfitId night = colony.createOutfit("Night");
			colony.tick(night, slot, nightshirt, true);
			const ConditionId sleep = colony.addCondition(triggers("sleep", {night}));
			candidates.clear();
			wearing({"Nightshirt"});
			shared("Shirt", 99.0F);
			EXPECT_EQ(wears(), Names{"Nightshirt"}) << "nothing for the legs";
			shared("Trousers", 99.0F);
			EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
			colony.removeCondition(sleep);
		}
	}

	TEST_F(ChooseClothesTest, BootsForWorkStayOnWithNoOtherShoes) {
		colony.addCondition(triggers("activity", {outfit({"Boots"})}, "fell_trees"));
		wearing({"Boots"});
		EXPECT_EQ(wears(), Names{"Boots"});
		shared("Shoes", 99.0F);
		EXPECT_EQ(wears(), Names{"Shoes"});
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
		shared("WoolHat");
		EXPECT_EQ(wears(), Names{}) << "ruling one hat out asks for no other";
		EXPECT_EQ(whyNot(ClothingSlot::Head, "hats"), "");
		const ConditionId always = colony.addCondition(triggers("always", {outfit({"StrawHat"})}));
		EXPECT_EQ(wears(), Names{}) << "nor does an outfit get round it";
		colony.setOutfits(always, {outfit({"StrawHat"}), outfit({"WoolHat"})});
		EXPECT_EQ(wears(), Names{"WoolHat"});
	}

	TEST_F(ChooseClothesTest, NobodyGoesBarefootBecauseTheBootsTheyAreLimitedToDontExist) {
		colony.setSlot(kAna, ClothingSlot::Footwear, ticksOf({"Boots"}));
		shared("Shoes");
		EXPECT_EQ(wears(), Names{"Shoes"});
		EXPECT_EQ(whyNot(ClothingSlot::Footwear, "boots"), "no boots in the colony");
		colony.setSlot(kAna, ClothingSlot::Footwear, TypeTicks{});
		EXPECT_EQ(wears(), Names{}) << "with nothing ticked they are meant to";
		EXPECT_EQ(whyNot(ClothingSlot::Footwear, "boots"), "");
	}

	// ─── Any wardrobe ────────────────────────────────────────────────────────────────────────────────────

	// Random asks over random wardrobes, against the rule read straight off every combination of garments: going down the
	// asks, one that some combination meets along with all those before it is met. wears() checks that they'd choose the
	// same again.
	TEST_F(ChooseClothesTest, InAnyWardrobeTheOrderHoldsAndNothingIsBared) {
		using AskedBySlot = std::map<ClothingSlot, Names>;
		std::mt19937 random(1644);
		const auto	 below = [&](size_t count) { return static_cast<size_t>(random()) % count; };
		std::vector<std::string> names;
		for (const auto& [name, garment] : garments) {
			names.push_back(name);
		}
		const auto slotsOf = [&](const Names& worn) {
			std::set<ClothingSlot> slots;
			for (const std::string& name : worn) {
				slots.insert(garments.at(name).wornIn.begin(), garments.at(name).wornIn.end());
			}
			return slots;
		};

		for (int run = 0; run < 300; ++run) {
			SCOPED_TRACE(run);
			colony = ColonyOutfits(definitions);
			candidates.clear();
			calm();
			holds("combat");
			const size_t weather = below(3);
			const float	 degrees = static_cast<float>(below(30));
			if (weather == 1) {
				cold(degrees);
			} else if (weather == 2) {
				hot(degrees);
			}

			// What is asked for, the first first.
			std::vector<AskedBySlot> asks(1);
			const auto				 makeOutfit = [&]() {
				const OutfitId id = colony.createOutfit("Outfit");
				AskedBySlot&   asked = asks.emplace_back();
				for (size_t left = 1 + below(3); left > 0; --left) {
					const std::string& name = names[below(names.size())];
					for (const ClothingSlot slot : garments.at(name).wornIn) {
						colony.tick(id, slot, {.branches = garments.at(name).type, .garment = name}, true);
						asked[slot].insert(name);
					}
				}
				return id;
			};
			if (below(2) == 0) {
				colony.assign(kAna, makeOutfit());
			}
			for (size_t left = below(4); left > 0; --left) {
				colony.addCondition(triggers("combat", {makeOutfit()}));
			}
			for (size_t left = below(3); left > 0; --left) {
				const std::string& name = names[below(names.size())];
				const ClothingSlot slot = garments.at(name).wornIn.front();
				colony.setSlot(kAna, slot, ticksOf({name.c_str()}));
				asks[0][slot] = {name};
			}

			// A shirt and trousers are always to hand, so nothing asked for has to be left for the want of them.
			std::set<ClothingSlot> covered;
			for (size_t place = names.size() - 1; place > 0; --place) {
				std::swap(names[place], names[below(place + 1)]);
			}
			const size_t count = 4 + below(6);
			for (const std::string& name : names) {
				const bool isPlain = name == "Shirt" || name == "Trousers";
				if (!isPlain && candidates.size() >= count) {
					continue;
				}
				const auto&			wornIn = garments.at(name).wornIn;
				const bool			fits = std::ranges::none_of(wornIn, [&](ClothingSlot slot) { return covered.contains(slot); });
				const bool			worn = fits && below(3) == 0;
				const ecs::EntityID owner = worn || isPlain ? kAna : std::array{kAna, ecs::kInvalidEntity, kBo}[below(3)];
				const float			distance = worn || isPlain ? 0.0F : static_cast<float>(below(120));
				around(name, owner, distance, worn);
				if (worn) {
					covered.insert(wornIn.begin(), wornIn.end());
				}
			}

			const Names chosen = wears();
			for (const ClothingSlot slot : {ClothingSlot::Tops, ClothingSlot::Bottoms}) {
				EXPECT_TRUE(!covered.contains(slot) || slotsOf(chosen).contains(slot));
			}
			if (weather == 2) {
				continue; // Heat takes off what was asked for too, once it is far too warm.
			}

			std::vector<Names> combinations(1);
			for (const Candidate& candidate : candidates) {
				if (candidate.owner == kBo || candidate.distance > weights.farthest) {
					continue;
				}
				const std::string name(candidate.defName);
				for (size_t each = combinations.size(); each > 0; --each) {
					const std::set<ClothingSlot> taken = slotsOf(combinations[each - 1]);
					if (std::ranges::none_of(candidate.garment->wornIn, [&](ClothingSlot slot) { return taken.contains(slot); })) {
						Names with = combinations[each - 1];
						with.insert(name);
						combinations.push_back(std::move(with));
					}
				}
			}
			const auto keepIfAny = [&](const auto& isSo) {
				if (std::ranges::none_of(combinations, isSo)) {
					return false;
				}
				std::erase_if(combinations, [&](const Names& worn) { return !isSo(worn); });
				return true;
			};
			for (size_t ask = 0; ask < asks.size(); ++ask) {
				for (const auto& [slot, asked] : asks[ask]) {
					const auto meets = [&](const Names& worn) {
						return std::ranges::any_of(worn, [&](const std::string& name) {
							return asked.contains(name) && std::ranges::count(garments.at(name).wornIn, slot) > 0;
						});
					};
					if (keepIfAny(meets)) {
						EXPECT_TRUE(meets(chosen)) << "ask " << ask << ", " << assets::kClothingSlotNames[static_cast<size_t>(slot)];
					} else if (ask == 0 && weights.bare[static_cast<size_t>(slot)] == 0.0F) {
						keepIfAny([&](const Names& worn) { return !slotsOf(worn).contains(slot); }); // By hand is a limit too.
					}
				}
			}
		}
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

	TEST_F(ChooseClothesTest, WhatTheyOwnComesBeforeAParkaNobodyOwns) {
		wearing({"Shirt", "Trousers"});
		inPack("Coat");
		inPack("Sweater");
		shared("PolarParka", 20.0F);
		cold(27.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat", "Sweater"}));
		cold(45.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "PolarParka"})) << "what they own isn't enough";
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

	TEST_F(ChooseClothesTest, NoHeatAndNoLimitTakesOffAShirtOrTrousersWithNothingInTheirPlace) {
		colony.setSlot(kAna, ClothingSlot::Tops, ticksOf({"DressShirt"}));
		colony.setSlot(kAna, ClothingSlot::Bottoms, TypeTicks{});
		wearing({"WoolShirt", "Trousers"});
		hot(-60.0F);
		EXPECT_EQ(wears(), (Names{"WoolShirt", "Trousers"}));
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
		EXPECT_TRUE(std::ranges::find(choice.wear, size_t{3}, &Worn::candidate) != choice.wear.end());
	}

} // namespace
