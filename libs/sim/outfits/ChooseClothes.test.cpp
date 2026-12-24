// What somebody would wear, with the shipped weights: the examples of clothing/conditions.md, dressing.md, and
// scenarios.md.

#include "ChooseClothes.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <iterator>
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
		add("fallout", true, ConditionAsks::Nothing, ConditionAmount{.effect = "radiation", .amount = {}});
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

		void calm() { moment = {.holds = {true, true, true, false, false, false, false, false, false}, .work = {}, .hour = 12.0, .amounts = {}}; }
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

		void tick(TypeTicks& ticks, const std::string& name, bool ticked = true) const {
			ticks.set({.branches = garments.at(name).type, .garment = name}, ticked, {});
		}
		TypeTicks ticksOf(std::initializer_list<const char*> names) const {
			TypeTicks ticks;
			for (const char* name : names) {
				tick(ticks, name);
			}
			return ticks;
		}
		/// An outfit with each garment ticked in every slot it goes in.
		OutfitId outfit(std::initializer_list<const char*> names) {
			const OutfitId	  id = colony.createOutfit(*names.begin());
			BySlot<TypeTicks> slots;
			for (const char* name : names) {
				for (const ClothingSlot slot : garments.at(name).wornIn) {
					tick(slots[static_cast<size_t>(slot)], name);
				}
			}
			for (size_t slot = 0; slot < slots.size(); ++slot) {
				colony.setSlot(id, static_cast<ClothingSlot>(slot), slots[slot]);
			}
			return id;
		}
		/// An outfit that names one slot.
		OutfitId outfitOf(ClothingSlot slot, const TypeTicks& ticks) {
			const OutfitId id = colony.createOutfit("Outfit");
			colony.setSlot(id, slot, ticks);
			return id;
		}
		/// `ticks` with Nothing ticked too.
		static TypeTicks orNothing(TypeTicks ticks) {
			ticks.setNothing(true);
			return ticks;
		}
		/// Tells `who` to wear the garment last put in `candidates`.
		void tellToWearLast(ecs::EntityID who = kAna) {
			colony.tellToWear(who, {.item = candidates.back().item, .slots = candidates.back().garment->wornIn});
		}
		static TriggeringCondition triggers(const char* definition, std::vector<OutfitId> outfits, const char* work = "") {
			TriggeringCondition made;
			made.definition = definition;
			made.work = work;
			made.outfits = std::move(outfits);
			return made;
		}

		// --- What comes of it ---

		ClothesChoice chosenFrom(const std::vector<Candidate>& from, ecs::EntityID who) const {
			return chooseClothes({.colony = colony, .colonist = who, .moment = moment, .candidates = from, .weights = weights});
		}
		/// What they'd have on. Whatever that is, once it is on they'd choose it again.
		Names wears(ecs::EntityID who = kAna) {
			choice = chosenFrom(candidates, who);
			const std::vector<Candidate> changed = afterChanging(who);
			EXPECT_EQ(namesOf(chosenFrom(changed, who)), namesOf(choice)) << "and again, with those on";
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
		EXPECT_EQ(answer(ClothingSlot::Tops).metFor->from, AskedFrom::Assigned);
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
		EXPECT_EQ(whyNot(ClothingSlot::Outerwear, "suit"), "ruled out by their own slots");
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

	// The breastplate leaves them about 38 degrees short at 42, 45 at 48, and 58 at 60. It gives way to the sweater at 42 when
	// a condition asks for it, and at 47 when it was asked of them.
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
		EXPECT_EQ(answer(ClothingSlot::Head).metFor->condition, last);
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
		wearing({"Shirt", "Trousers"});
		inPack("Nightshirt");
		inPack("WorkGloves");
		holds("sleep");
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), (Names{"Nightshirt", "WorkGloves"}));
		change();
		calm();
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
		candidates.erase(candidates.begin(), candidates.begin() + 2);
		EXPECT_EQ(wears(), Names{"Nightshirt"}) << "with nothing else to put on, they stay in it";
	}

	TEST_F(ChooseClothesTest, WhatTheyHadOnAlreadyStaysThoughAConditionThatIsntSoNamesIt) {
		wearing({"Shirt", "Trousers", "Coat"});
		shared("DressShirt");
		const ConditionId logging = colony.addCondition(triggers("activity", {outfit({"Shirt", "Coat"})}, "fell_trees"));
		const Names		  asLanded{"Shirt", "Trousers", "Coat"};
		EXPECT_EQ(wears(), asLanded);
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), asLanded);
		change();
		calm();
		EXPECT_EQ(wears(), asLanded) << "it was on before the work, so it isn't only for that";
		colony.removeCondition(logging);
		EXPECT_EQ(wears(), asLanded);
	}

	TEST_F(ChooseClothesTest, OnlyWhatTheyWouldntHavePickedWithoutTheWorkComesOffAfterIt) {
		const ConditionId logging = colony.addCondition(triggers("activity", {outfit({"Shirt"})}, "fell_trees"));
		shared("Shirt", 10.0F);
		shared("DressShirt", 12.0F);
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), Names{"Shirt"});
		change();
		calm();
		EXPECT_EQ(wears(), Names{"Shirt"}) << "the nearer one, so they'd have picked it anyway";

		colony.setOutfits(logging, {outfit({"DressShirt"})});
		candidates.clear();
		shared("Shirt", 10.0F);
		shared("DressShirt", 60.0F);
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), Names{"DressShirt"});
		change();
		calm();
		EXPECT_EQ(wears(), Names{"Shirt"}) << "it was only for the work";
	}

	TEST_F(ChooseClothesTest, WhatTwoConditionsAskForComesOffWhenBothAreOver) {
		colony.addCondition(triggers("activity", {outfit({"WorkGloves"})}, "fell_trees"));
		colony.addCondition(triggers("combat", {outfit({"WorkGloves"})}));
		inPack("WorkGloves");
		moment.work = {"fell_trees"};
		holds("combat");
		EXPECT_EQ(wears(), Names{"WorkGloves"});
		change();
		moment.work = {};
		EXPECT_EQ(wears(), Names{"WorkGloves"});
		change();
		calm();
		EXPECT_EQ(wears(), Names{});
	}

	TEST_F(ChooseClothesTest, WhatWentOnForWorkComesOffWhenThatWorkEndsOrItsConditionGoes) {
		colony.addCondition(triggers("activity", {outfit({"Helmet"})}, "mine"));
		const ConditionId logging = colony.addCondition(triggers("activity", {outfit({"WorkGloves"})}, "fell_trees"));
		inPack("WorkGloves");
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), Names{"WorkGloves"});
		change();
		EXPECT_EQ(candidates[0].putOnFor.condition, logging);
		moment.work = {"mine"};
		EXPECT_EQ(wears(), Names{}) << "other work is over too, for these";
		moment.work = {"fell_trees"};
		colony.removeCondition(logging);
		EXPECT_EQ(wears(), Names{});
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
		for (const ClothingSlot slot : {ClothingSlot::Tops, ClothingSlot::Bottoms}) {
			const ConditionId sleep = colony.addCondition(triggers("sleep", {outfitOf(slot, ticksOf({"Nightshirt"}))}));
			candidates.clear();
			wearing({"Shirt", "Trousers"});
			inPack("Nightshirt");
			holds("sleep");
			EXPECT_EQ(wears(), Names{"Nightshirt"});
			change();
			calm();
			candidates.erase(candidates.begin(), candidates.begin() + 2);
			shared("Shirt", 99.0F);
			EXPECT_EQ(wears(), Names{"Nightshirt"}) << "nothing for the legs";
			shared("Trousers", 99.0F);
			EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
			colony.removeCondition(sleep);
		}
	}

	// On a cold or hot morning they may wait with it, in nightclothes that are just as warm.
	TEST_F(ChooseClothesTest, NightclothesComeOffInTheMorningThoughTheirOrdinaryClothesAreNamedForWork) {
		define("Slippers", {ClothingSlot::Footwear}, "Slippers", 2.0F);
		const ConditionId logging = colony.addCondition(triggers("activity", {outfit({"Shirt", "Trousers", "Boots"})}, "fell_trees"));
		colony.addCondition(triggers("sleep", {outfit({"Nightshirt", "Slippers"})}));
		const Names byDay{"Shirt", "Trousers", "Boots"};
		wearing({"Shirt", "Trousers", "Boots"});
		inPack("Nightshirt");
		inPack("Slippers");
		shared("DressShirt", 90.0F);
		EXPECT_EQ(wears(), byDay);
		holds("sleep");
		EXPECT_EQ(wears(), (Names{"Nightshirt", "Slippers"}));
		change();
		calm();
		EXPECT_EQ(wears(), byDay) << "their own from the pack, not the shared shirt";
		moment.work = {"cook"};
		EXPECT_EQ(wears(), byDay);
		garments.at("Nightshirt").effects[0].value = 8.0F;
		const auto expectOnAColdOrHotMorning = [&](const Names& expected) {
			for (const float degrees : {6.0F, 9.0F, 20.0F}) {
				calm();
				cold(degrees);
				EXPECT_EQ(wears(), expected) << "needing " << degrees << ", in a nightshirt as warm as the shirt and trousers";
			}
			calm();
			hot(0.0F);
			EXPECT_EQ(wears(), expected) << "too hot";
		};
		expectOnAColdOrHotMorning({"Nightshirt", "Slippers"});
		calm();
		EXPECT_EQ(wears(), byDay) << "comfortable, so they change";
		colony.removeCondition(logging);
		expectOnAColdOrHotMorning(byDay);
	}

	TEST_F(ChooseClothesTest, WithNothingOnTheyDontPutOnNightclothesByDay) {
		colony.addCondition(triggers("sleep", {outfit({"Nightshirt"})}));
		inPack("Nightshirt");
		inPack("Shirt");
		inPack("Trousers");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
		candidates.clear();
		for (const char* name : {"Nightshirt", "Shirt", "Trousers"}) {
			shared(name);
		}
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"})) << "nor to save fetching one of the two";
	}

	TEST_F(ChooseClothesTest, NightclothesArentForBeingALittleTooHotByDay) {
		colony.addCondition(triggers("sleep", {outfit({"Nightshirt"})}));
		wearing({"Shirt", "Trousers"});
		inPack("Nightshirt");
		for (const float degrees : {6.0F, 4.0F, -20.0F}) {
			hot(degrees);
			EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"})) << degrees;
		}
		candidates.erase(candidates.begin(), candidates.begin() + 2);
		calm();
		cold(20.0F);
		EXPECT_EQ(wears(), Names{"Nightshirt"}) << "cold, with nothing else";
	}

	// 0.15 degrees short of the margin: worth putting the boots on for, by a little.
	TEST_F(ChooseClothesTest, WhatComesOffAfterWorkInTheColdDoesntGoStraightBackOn) {
		colony.addCondition(triggers("activity", {outfit({"Boots"})}, "fell_trees"));
		wearing({"Shirt", "Trousers", "Shoes"});
		inPack("Boots");
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Boots"}));
		change();
		candidates.erase(candidates.begin() + 2);
		calm();
		colony.setSlot(kAna, ClothingSlot::Footwear, orNothing(ticksOf({"Boots"})));
		cold(7.4F);
		wears();
	}

	TEST_F(ChooseClothesTest, WarmthTheyNeedCountsWhateverItIsNamedFor) {
		colony.addCondition(triggers("activity", {outfit({"Mittens", "Coat"})}, "fell_trees"));
		wearing({"Shirt", "Trousers"});
		inPack("Mittens");
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Mittens"}));
		change();
		calm();
		for (const float degrees : {7.9F, 9.0F, 11.0F}) {
			cold(degrees);
			EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Mittens"})) << "the work is over and they'd be cold without: " << degrees;
		}
		cold(7.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"})) << "warm enough without";
		inPack("Coat");
		cold(16.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"}));
	}

	// What it went on for: a uniform that always holds.
	TEST_F(ChooseClothesTest, WhatTheirConditionNoLongerAsksForComesOff) {
		const auto stopsAsking = [&](const auto& stop) {
			colony = ColonyOutfits(definitions);
			candidates.clear();
			inPack("StrawHat");
			const OutfitId	  uniform = outfit({"StrawHat", "Mittens"});
			const ConditionId always = colony.addCondition(triggers("always", {uniform}));
			EXPECT_EQ(wears(), Names{"StrawHat"});
			change();
			EXPECT_EQ(candidates[0].putOnFor.condition, always);
			stop(uniform, always);
			return wears().empty();
		};
		EXPECT_TRUE(stopsAsking([&](OutfitId, ConditionId always) { colony.removeCondition(always); }));
		EXPECT_TRUE(stopsAsking([&](OutfitId uniform, ConditionId) { colony.deleteOutfit(uniform); }));
		EXPECT_TRUE(stopsAsking([&](OutfitId uniform, ConditionId) { colony.setSlot(uniform, ClothingSlot::Head, {}); }));
		EXPECT_TRUE(stopsAsking([&](OutfitId, ConditionId always) { colony.setOutfits(kAna, always, {}); }));
		EXPECT_FALSE(stopsAsking([&](OutfitId, ConditionId always) { colony.setOutfits(kBo, always, {}); }));
	}

	TEST_F(ChooseClothesTest, WhatWentOnForAnAmountComesOffWhenItsDefinitionIsGone) {
		wearing({"Shirt", "Trousers", "RadiationSuit"});
		candidates.back().putOnFor.definition = "gone_with_its_mod";
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
	}

	TEST_F(ChooseClothesTest, NobodyGoesBarefootBecauseWaderSuitsAreForWork) {
		define("WaderSuit", {ClothingSlot::Footwear, ClothingSlot::Hands, ClothingSlot::Head, ClothingSlot::Neck, ClothingSlot::Belt}, "Suits", 1.0F);
		colony.addCondition(triggers("activity", {outfit({"WaderSuit"})}, "fell_trees"));
		wearing({"Shoes"});
		inPack("WaderSuit");
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), Names{"WaderSuit"});
		change();
		calm();
		candidates.erase(candidates.begin());
		EXPECT_EQ(wears(), Names{"WaderSuit"});
		shared("Shoes", 99.0F);
		EXPECT_EQ(wears(), Names{"Shoes"});
	}

	TEST_F(ChooseClothesTest, ItRecordsTheConditionItWentOnForWhenTheColdAsksForItToo) {
		colony.addCondition(triggers("cold", {outfit({"Coat", "HeavyJacket"})}));
		const ConditionId combat = colony.addCondition(triggers("combat", {outfit({"Coat"})}));
		wearing({"Shirt", "Trousers"});
		shared("HeavyJacket", 10.0F);
		shared("Coat", 60.0F);
		cold(15.0F);
		holds("combat");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"}));
		change();
		EXPECT_EQ(candidates.back().putOnFor.condition, combat) << "for the cold alone it would be the nearer jacket";
	}

	TEST_F(ChooseClothesTest, WhatWentOnForRadiationInTheColdIsRecordedAsThat) {
		wearing({"Shirt", "Trousers"});
		shared("RadiationSuit");
		cold(5.0F);
		holdsBy("radiation", 20.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RadiationSuit"}));
		change();
		EXPECT_EQ(candidates.back().putOnFor.definition, "radiation");
	}

	TEST_F(ChooseClothesTest, BootsForWorkStayOnWithNoOtherShoes) {
		colony.addCondition(triggers("activity", {outfit({"Boots"})}, "fell_trees"));
		wearing({"Shoes"});
		inPack("Boots");
		moment.work = {"fell_trees"};
		EXPECT_EQ(wears(), Names{"Boots"});
		change();
		calm();
		candidates.erase(candidates.begin());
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

	// The onesie takes the dress off, only the waders are left for the legs, and they clash with the boots.
	TEST_F(ChooseClothesTest, WhatWasAskedForIsReachedThoughItTakesSeveralChanges) {
		define("Onesie", {ClothingSlot::Underwear, ClothingSlot::Tops}, "Onesies", 5.0F);
		define("Waders", {ClothingSlot::Bottoms, ClothingSlot::Footwear}, "Waders", 5.0F);
		wearing({"Underclothes", "Dress", "Boots"});
		inPack("Onesie");
		inPack("Waders");
		EXPECT_EQ(wears(), (Names{"Underclothes", "Dress", "Boots"}));
		colony.assign(kAna, outfit({"Onesie"}));
		EXPECT_EQ(wears(), (Names{"Onesie", "Waders"}));
	}

	// Too cold for the order to hold. With their legs bare, boots and no coat can both be had; not once their legs are covered.
	TEST_F(ChooseClothesTest, WhatCoversTheirLegsForTheFirstTimeIsChosenAgainOnceItIsOn) {
		define("Waders", {ClothingSlot::Bottoms, ClothingSlot::Footwear}, "Waders", 5.0F);
		TypeTicks nothing;
		nothing.setNothing(true);
		const OutfitId bootsAndNoCoat = outfit({"Boots"});
		colony.setSlot(bootsAndNoCoat, ClothingSlot::Outerwear, nothing);
		colony.addCondition(triggers("always", {bootsAndNoCoat}));
		wearing({"Boots"});
		shared("Waders", 0.0F);
		shared("Suit", 34.0F);
		cold(71.0F);
		EXPECT_EQ(wears(), (Names{"Boots", "Suit"}));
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
		TypeTicks ticks = TypeTicks::startOf(ClothingSlot::Head);
		tick(ticks, "StrawHat", false);
		colony.setSlot(kAna, ClothingSlot::Head, ticks);
		wearing({"StrawHat"});
		shared("WoolHat");
		EXPECT_EQ(wears(), Names{}) << "any other hat will do, and so will none";
		EXPECT_EQ(whyNot(ClothingSlot::Head, "hats"), "");
		const ConditionId always = colony.addCondition(triggers("always", {outfit({"StrawHat"})}));
		EXPECT_EQ(wears(), Names{}) << "nor does an outfit get round it";
		EXPECT_EQ(whyNot(ClothingSlot::Head, "straw hat"), "ruled out by their own slots");
		colony.setOutfits(always, {outfit({"StrawHat"}), outfit({"WoolHat"})});
		EXPECT_EQ(wears(), Names{"WoolHat"});
		colony.setOutfits(always, {});
		ticks.setNothing(false);
		colony.setSlot(kAna, ClothingSlot::Head, ticks);
		EXPECT_EQ(wears(), Names{"WoolHat"}) << "without Nothing they go and get one";
	}

	TEST_F(ChooseClothesTest, NobodyGoesBarefootBecauseTheBootsTheyAreLimitedToDontExist) {
		colony.setSlot(kAna, ClothingSlot::Footwear, ticksOf({"Boots"}));
		shared("Shoes");
		EXPECT_EQ(wears(), Names{"Shoes"});
		EXPECT_EQ(whyNot(ClothingSlot::Footwear, "boots"), "no boots in the colony");
		colony.setSlot(kAna, ClothingSlot::Footwear, orNothing(ticksOf({"Boots"})));
		EXPECT_EQ(wears(), Names{}) << "with Nothing ticked they may";
	}

	TEST_F(ChooseClothesTest, TicksForTheLegsThatCantBeMetDontBareThem) {
		colony.setSlot(kAna, ClothingSlot::Tops, ticksOf({"Shirt"}));
		colony.setSlot(kAna, ClothingSlot::Bottoms, ticksOf({"Dress"}));
		inPack("Shirt");
		inPack("Trousers");
		inPack("Dress");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"})) << "a dress is there, but not with the shirt";
	}

	// ─── Nothing ─────────────────────────────────────────────────────────────────────────────────────────

	// The rows of the table in slots.md, for a slot set by hand and for an outfit a condition triggers.
	class NothingTest : public ChooseClothesTest, public ::testing::WithParamInterface<bool> {
	  protected:
		void ask(ClothingSlot slot, const TypeTicks& ticks) {
			if (GetParam()) {
				colony.setSlot(kAna, slot, ticks);
			} else {
				colony.addCondition(triggers("always", {outfitOf(slot, ticks)}));
			}
		}
		const Names kClothes{"Shirt", "Trousers"};
		const Names kInHeavy{"Shirt", "Trousers", "HeavyJacket"};
	};
	INSTANTIATE_TEST_SUITE_P(ByHandAndByOutfit, NothingTest, ::testing::Bool());

	TEST_P(NothingTest, TheHeavyOneAloneStaysOnHoweverHotItGets) {
		ask(ClothingSlot::Outerwear, ticksOf({"HeavyJacket"}));
		wearing({"Shirt", "Trousers", "HeavyJacket"});
		for (const float degrees : {20.0F, 0.0F, -60.0F}) {
			hot(degrees);
			EXPECT_EQ(wears(), kInHeavy) << degrees;
		}
		candidates.back().worn = false;
		EXPECT_EQ(wears(), kInHeavy) << "and goes on";
	}

	TEST_P(NothingTest, WithALighterOneTickedTooTheyChangeIntoThatAndDontGoWithout) {
		ask(ClothingSlot::Outerwear, ticksOf({"HeavyJacket", "RainJacket"}));
		wearing({"Shirt", "Trousers", "HeavyJacket"});
		shared("RainJacket", 20.0F);
		hot(-60.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RainJacket"}));
	}

	TEST_P(NothingTest, TheHeavyOneOrNothing) {
		ask(ClothingSlot::Outerwear, orNothing(ticksOf({"HeavyJacket"})));
		wearing({"Shirt", "Trousers"});
		shared("HeavyJacket");
		EXPECT_EQ(wears(), kClothes) << "they don't go looking for one";
		cold(25.0F);
		EXPECT_EQ(wears(), kInHeavy);
		change();
		calm();
		EXPECT_EQ(wears(), kInHeavy) << "nor take it off for nothing";
		hot(9.0F);
		EXPECT_EQ(wears(), kClothes);
	}

	TEST_P(NothingTest, OnlyNothingBaresTheSlotTopsIncluded) {
		TypeTicks nothing;
		nothing.setNothing(true);
		ask(ClothingSlot::Tops, nothing);
		ask(ClothingSlot::Footwear, nothing);
		wearing({"Shirt", "Trousers", "Boots"});
		EXPECT_EQ(wears(), Names{"Trousers"});
		change();
		EXPECT_EQ(wears(), Names{"Trousers"});
	}

	TEST_P(NothingTest, NoBoxAtAllSaysNothingAboutTheSlot) {
		ask(ClothingSlot::Footwear, TypeTicks{});
		ask(ClothingSlot::Outerwear, TypeTicks{});
		shared("Shoes");
		wearing({"Coat"});
		EXPECT_EQ(wears(), (Names{"Shoes", "Coat"}));
	}

	TEST_P(NothingTest, ASlotJustTakenOffAutoChangesNothing) {
		for (const ClothingSlot slot : {ClothingSlot::Tops, ClothingSlot::Midlayer, ClothingSlot::Outerwear, ClothingSlot::Head}) {
			ask(slot, TypeTicks::startOf(slot));
		}
		wearing({"Shirt", "Trousers", "Coat"});
		inPack("WoolHat");
		shared("Sweater");
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"}));
		hot(0.0F);
		EXPECT_EQ(wears(), kClothes);
	}

	TEST_F(ChooseClothesTest, NothingInOneOfTwoOutfitsCountsForBoth) {
		TypeTicks nothing;
		nothing.setNothing(true);
		const OutfitId	  gloves = outfit({"WorkGloves"});
		const ConditionId always = colony.addCondition(triggers("always", {gloves}));
		inPack("WorkGloves");
		EXPECT_EQ(wears(), Names{"WorkGloves"});
		colony.setOutfits(always, {gloves, outfitOf(ClothingSlot::Hands, nothing)});
		EXPECT_EQ(wears(), Names{});
	}

	TEST_F(ChooseClothesTest, BareFeetAreAskedForInTheOrderLikeAnythingElse) {
		TypeTicks nothing;
		nothing.setNothing(true);
		const ConditionId bare = colony.addCondition(triggers("sleep", {outfitOf(ClothingSlot::Footwear, nothing)}));
		colony.addCondition(triggers("combat", {outfit({"Boots"})}));
		holds("sleep");
		holds("combat");
		wearing({"Shoes"});
		inPack("Boots");
		EXPECT_EQ(wears(), Names{});
		EXPECT_EQ(answer(ClothingSlot::Footwear).metFor->condition, bare);
		colony.moveCondition(bare, 1);
		EXPECT_EQ(wears(), Names{"Boots"});
	}

	// The gloves are asked for first, and only taking the suit off makes room for them.
	TEST_F(ChooseClothesTest, ALowerAskForABareSlotMakesRoomForAHigherAsk) {
		TypeTicks nothing;
		nothing.setNothing(true);
		const OutfitId bare = outfitOf(ClothingSlot::Tops, nothing);
		colony.setSlot(bare, ClothingSlot::Bottoms, nothing);
		colony.assign(kAna, outfit({"WorkGloves"}));
		colony.addCondition(triggers("always", {bare}));
		wearing({"Suit"});
		inPack("WorkGloves");
		EXPECT_EQ(wears(), Names{"WorkGloves"});
	}

	// ─── Told to wear one garment ────────────────────────────────────────────────────────────────────────

	TEST_F(ChooseClothesTest, ToldToWearOneCoatTheyWearThatOneWhereverAndWhoseverItIs) {
		wearing({"Shirt", "Trousers", "PolarParka"});
		inPack("Coat");
		around("Coat", kBo, 20000.0F, true);
		tellToWearLast();
		colony.assign(kAna, outfit({"Shirt"}));
		colony.addCondition(triggers("always", {outfit({"PolarParka"})}));
		wearing({"TShirt"}, kBo);
		const auto isOn = [&](size_t candidate) { return std::ranges::find(choice.wear, candidate, &Worn::candidate) != choice.wear.end(); };
		for (const float degrees : {60.0F, 0.0F, -60.0F}) {
			hot(degrees);
			EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"})) << degrees;
			EXPECT_TRUE(isOn(4)) << "only that very coat will do";
			EXPECT_EQ(answer(ClothingSlot::Outerwear).metFor->from, AskedFrom::Hand);
		}
		for (const float degrees : {60.0F, 500.0F}) {
			calm();
			cold(degrees);
			EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Coat"})) << "however cold it is: " << degrees;
		}
		EXPECT_EQ(wears(kBo), Names{"TShirt"}) << "it is no longer Bo's to wear";

		colony.garmentIsGone(candidates[4].item);
		calm();
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "PolarParka"}));
	}

	TEST_F(ChooseClothesTest, ToldToWearADressTheyDoWhateverIsTickedElsewhere) {
		wearing({"Shirt", "Trousers"});
		shared("Dress", 5000.0F);
		colony.setSlot(kAna, ClothingSlot::Tops, ticksOf({"Shirt"}));
		colony.setSlot(kAna, ClothingSlot::Hands, ticksOf({"Suit"}));
		tellToWearLast();
		inPack("Suit");
		EXPECT_EQ(wears(), Names{"Dress"}) << "a suit in four slots doesn't get in its way";
		colony.setSlot(kAna, ClothingSlot::Bottoms, std::nullopt);
		EXPECT_EQ(wears(), Names{"Suit"});
	}

	TEST_F(ChooseClothesTest, ToldToWearAShirtInADressTheyGoWithoutTrousersUntilThereAreSome) {
		wearing({"Dress"});
		inPack("Shirt");
		tellToWearLast();
		around("Trousers", ecs::kInvalidEntity, 101.0F);
		EXPECT_EQ(wears(), Names{"Shirt"});
		change();
		EXPECT_EQ(wears(), Names{"Shirt"});
		candidates.back().distance = 90.0F;
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"}));
	}

	TEST_F(ChooseClothesTest, WhatTheyWereToldToWearRulesOutWhatClashesWithIt) {
		wearing({"Shirt", "Trousers"});
		inPack("Dress");
		tellToWearLast();
		inPack("Suit");
		colony.addCondition(triggers("always", {outfit({"Suit"})}));
		EXPECT_EQ(wears(), Names{"Dress"});
		EXPECT_EQ(whyNot(ClothingSlot::Outerwear, "suit"), "ruled out by their own slots");
	}

	// ─── Any wardrobe ────────────────────────────────────────────────────────────────────────────────────

	// Random asks over random wardrobes, through several moments: conditions start and stop, it gets cold and hot, and what
	// went on keeps what it went on for. Each choice is checked against every combination of garments.
	class AnyWardrobeTest : public ChooseClothesTest {
	  protected:
		static constexpr const char* kNothing = "";
		enum class Weather : uint8_t { Mild, Cold, Hot };
		enum class From : uint8_t { Hand, Assigned, Condition };

		/// What one slot is asked to have.
		struct Rule {
			ClothingSlot slot{};
			Names		 any; ///< kNothing for a bare slot
			From		 from = From::Hand;
			std::string	 condition; ///< its definition, for Condition
		};

		size_t below(size_t count) { return static_cast<size_t>(random()) % count; }
		const std::vector<ClothingSlot>& wornIn(const std::string& name) const { return garments.at(name).wornIn; }
		bool isIn(const std::string& name, ClothingSlot slot) const { return std::ranges::count(wornIn(name), slot) > 0; }
		std::set<ClothingSlot> slotsOf(const Names& worn) const {
			std::set<ClothingSlot> slots;
			for (const std::string& name : worn) {
				slots.insert(wornIn(name).begin(), wornIn(name).end());
			}
			return slots;
		}
		bool keeps(const Rule& rule, const Names& worn) const {
			const auto there = std::ranges::find_if(worn, [&](const std::string& name) { return isIn(name, rule.slot); });
			return rule.any.contains(there == worn.end() ? kNothing : *there);
		}
		float warmthOf(const Names& worn) const {
			float warmth = 0.0F;
			for (const std::string& name : worn) {
				warmth += garments.at(name).effects[0].value;
			}
			return warmth;
		}
		bool isInReach(const Candidate& candidate) const {
			return told.contains(std::string(candidate.defName)) || (candidate.owner != kBo && candidate.distance <= weights.farthest);
		}
		static bool isOneOfFour(ClothingSlot slot) {
			using enum ClothingSlot;
			return slot == Underwear || slot == Tops || slot == Bottoms || slot == Footwear;
		}

		// --- What the player set up ---

		void addRules(const BySlot<Names>& bySlot, From from, const std::string& condition = "") {
			for (size_t slot = 0; slot < bySlot.size(); ++slot) {
				if (!bySlot[slot].empty()) {
					rules.push_back({.slot = static_cast<ClothingSlot>(slot), .any = bySlot[slot], .from = from, .condition = condition});
				}
			}
		}
		void dropByHand(const std::set<ClothingSlot>& slots) {
			std::erase_if(rules, [&](const Rule& rule) { return rule.from == From::Hand && slots.contains(rule.slot); });
		}
		OutfitId makeOutfit(From from, const std::string& condition = "") {
			BySlot<Names>	  asked;
			BySlot<TypeTicks> slots;
			for (size_t left = 1 + below(3); left > 0; --left) {
				const std::string& name = names[below(names.size())];
				for (const ClothingSlot slot : wornIn(name)) {
					asked[static_cast<size_t>(slot)].insert(name);
					tick(slots[static_cast<size_t>(slot)], name);
				}
			}
			if (below(4) == 0) {
				const size_t slot = below(asked.size());
				asked[slot].insert(kNothing);
				slots[slot].setNothing(true);
			}
			const OutfitId id = colony.createOutfit("Outfit");
			for (size_t slot = 0; slot < slots.size(); ++slot) {
				colony.setSlot(id, static_cast<ClothingSlot>(slot), slots[slot]);
			}
			addRules(asked, from, condition);
			return id;
		}
		void setUpAsks() {
			colony = ColonyOutfits(definitions);
			rules.clear();
			BySlot<Names> byHand;
			for (size_t left = below(3); left > 0; --left) {
				const std::string& name = names[below(names.size())];
				byHand[static_cast<size_t>(wornIn(name).front())] = below(4) == 0 ? Names{name, kNothing} : Names{name};
			}
			for (size_t slot = 0; slot < byHand.size(); ++slot) {
				TypeTicks ticks;
				for (const std::string& name : byHand[slot]) {
					name == kNothing ? ticks.setNothing(true) : tick(ticks, name);
				}
				colony.setSlot(kAna, static_cast<ClothingSlot>(slot), ticks);
			}
			addRules(byHand, From::Hand);
			if (below(3) == 0) {
				colony.assign(kAna, makeOutfit(From::Assigned));
				// Assigning it puts the slots it names back on Auto.
				std::set<ClothingSlot> named;
				for (const Rule& rule : rules) {
					if (rule.from == From::Assigned) {
						named.insert(rule.slot);
					}
				}
				dropByHand(named);
			}
			for (size_t left = below(4); left > 0; --left) {
				const char* definition = std::array{"combat", "sleep"}[below(2)];
				colony.addCondition(triggers(definition, {makeOutfit(From::Condition, definition)}));
			}
		}
		void setUpWardrobe() {
			candidates.clear();
			told.clear();
			for (size_t place = names.size() - 1; place > 0; --place) {
				std::swap(names[place], names[below(place + 1)]);
			}
			std::set<ClothingSlot> covered;
			const size_t		   count = 3 + below(7);
			for (size_t each = 0; each < count; ++each) {
				const std::string&	name = names[each];
				const bool			fits = std::ranges::none_of(wornIn(name), [&](ClothingSlot slot) { return covered.contains(slot); });
				const bool			worn = fits && below(2) == 0;
				const ecs::EntityID owner = worn ? kAna : std::array{kAna, ecs::kInvalidEntity, kBo}[below(3)];
				around(name, owner, worn ? 0.0F : static_cast<float>(below(120)), worn);
				if (worn) {
					covered.insert(wornIn(name).begin(), wornIn(name).end());
				}
			}
			if (below(3) == 0) {
				const Candidate& candidate = candidates[below(count)];
				const auto&		 slots = candidate.garment->wornIn;
				told.emplace(candidate.defName);
				colony.tellToWear(kAna, {.item = candidate.item, .slots = slots});
				dropByHand({slots.begin(), slots.end()});
			}
		}
		void nextMoment() {
			calm();
			holding.clear();
			for (const char* definition : {"combat", "sleep"}) {
				if (below(2) == 0) {
					holds(definition);
					holding.emplace(definition);
				}
			}
			weather = std::array{Weather::Mild, Weather::Cold, Weather::Hot}[below(3)];
			degrees = static_cast<float>(below(900)) / 10.0F - (weather == Weather::Hot ? 60.0F : 0.0F);
			if (weather == Weather::Cold) {
				cold(degrees);
			} else if (weather == Weather::Hot) {
				hot(degrees);
			}
		}

		// --- What it is checked against ---

		std::vector<Rule> asksNow() const {
			std::vector<Rule> asks = rules;
			std::erase_if(asks, [&](const Rule& rule) { return rule.from == From::Condition && !holding.contains(rule.condition); });
			return asks;
		}
		/// Every set of garments in reach that go on together, with what they were told to wear.
		std::vector<Names> combinations() const {
			std::vector<Names> all{told};
			for (const Candidate& candidate : candidates) {
				if (told.contains(std::string(candidate.defName)) || !isInReach(candidate)) {
					continue;
				}
				for (size_t each = all.size(); each > 0; --each) {
					const std::set<ClothingSlot> taken = slotsOf(all[each - 1]);
					if (std::ranges::none_of(candidate.garment->wornIn, [&](ClothingSlot slot) { return taken.contains(slot); })) {
						Names with = all[each - 1];
						with.emplace(candidate.defName);
						all.push_back(std::move(with));
					}
				}
			}
			return all;
		}
		/// Tops and Bottoms, where they have something on that needn't come off and nothing asks for them bare.
		std::set<ClothingSlot> notToBeBared(const std::vector<Rule>& asks) const {
			const std::set<ClothingSlot> toldSlots = slotsOf(told);
			std::set<ClothingSlot>		 covered = toldSlots;
			for (const Candidate& each : candidates) {
				if (each.worn && each.owner == kAna && std::ranges::none_of(each.garment->wornIn, [&](ClothingSlot slot) { return toldSlots.contains(slot); })) {
					covered.insert(each.garment->wornIn.begin(), each.garment->wornIn.end());
				}
			}
			std::erase_if(covered, [&](ClothingSlot slot) {
				return (slot != ClothingSlot::Tops && slot != ClothingSlot::Bottoms) ||
					   std::ranges::any_of(asks, [&](const Rule& rule) { return rule.slot == slot && rule.any.contains(kNothing); });
			});
			return covered;
		}

		/// They change into what they choose, and that is right.
		void chooseAndCheck() {
			const std::vector<Rule>		 asks = asksNow();
			const std::set<ClothingSlot> covered = notToBeBared(asks);
			std::vector<Names>			 allowed = combinations();
			std::erase_if(allowed, [&](const Names& worn) { return !std::ranges::includes(slotsOf(worn), covered); });
			const Names					 chosen = wears();
			SCOPED_TRACE("they chose " + ::testing::PrintToString(chosen));

			EXPECT_TRUE(std::ranges::includes(chosen, told)) << "told to wear " << ::testing::PrintToString(told);
			EXPECT_TRUE(std::ranges::includes(slotsOf(chosen), covered)) << "bared";
			for (const Worn& each : choice.wear) {
				EXPECT_TRUE(isInReach(candidates[each.candidate])) << candidates[each.candidate].defName << " isn't theirs to take";
			}
			checkOrder(asks, allowed, chosen);
			checkAuto(asks, chosen);
			change();
		}

		/// Going down the asks, one that some combination meets along with all those granted before it is met. Heat never breaks
		/// that. Cold may once nothing that keeps an ask and those above it is within 39 degrees of enough, or 44 for one by hand
		/// or assigned: `extreme`, and where the cost of going further short passes what the ask is worth.
		void checkOrder(const std::vector<Rule>& asks, std::vector<Names> allowed, const Names& chosen) const {
			const float enough = degrees * (1.0F + weights.margin);
			struct Granted {
				Rule  rule;
				Names warmest; ///< of those that keep it and those above it
			};
			std::vector<Granted> granted;
			const auto			 grant = [&](const Rule& rule) {
				std::vector<Names> kept;
				std::ranges::copy_if(allowed, std::back_inserter(kept), [&](const Names& worn) { return keeps(rule, worn); });
				if (kept.empty()) {
					return false;
				}
				allowed = std::move(kept);
				granted.push_back({.rule = rule, .warmest = *std::ranges::max_element(allowed, {}, [&](const Names& worn) { return warmthOf(worn); })});
				return true;
			};
			for (Rule rule : asks) {
				if (!grant(rule) && rule.from == From::Hand && !isOneOfFour(rule.slot)) {
					rule.any.insert(kNothing); // What isn't ticked still isn't worn.
					grant(rule);
				}
			}
			for (auto each = granted.begin(); each != granted.end(); ++each) {
				if (keeps(each->rule, chosen)) {
					continue;
				}
				const bool isTooCold = weather == Weather::Cold && enough - warmthOf(each->warmest) > (each->rule.from == From::Condition ? 39.0F : 44.0F);
				// What each ask given up costs is added to the cold that is left. With Nothing asked for in Midlayer first, and below
				// that in Tops and in Bottoms, a sweater goes against one ask and a dress against two, so it may be the sweater.
				const bool isForALowerOne = weather == Weather::Cold && enough - warmthOf(granted.back().warmest) > 39.0F &&
											std::any_of(std::next(each), granted.end(), [&](const Granted& lower) {
												return keeps(lower.rule, chosen) && !keeps(lower.rule, each->warmest);
											});
				EXPECT_TRUE(isTooCold || isForALowerOne)
					<< "not kept: " << assets::kClothingSlotNames[static_cast<size_t>(each->rule.slot)] << " " << ::testing::PrintToString(each->rule.any);
			}
		}

		/// Where nothing is asked for in the slots a garment goes in.
		void checkAuto(const std::vector<Rule>& asks, const Names& chosen) const {
			std::set<ClothingSlot> taken = slotsOf(told);
			for (const Rule& rule : asks) {
				taken.insert(rule.slot);
			}
			const std::set<ClothingSlot> covered = slotsOf(chosen);
			const float					 warmth = warmthOf(chosen);
			// One that could fill `slot` by itself.
			const auto isThereOneFor = [&](ClothingSlot slot, const Candidate& butNot) {
				return std::ranges::any_of(candidates, [&](const Candidate& candidate) {
					return candidate.item != butNot.item && candidate.garment->wornIn == std::vector{slot} && isInReach(candidate);
				});
			};
			for (const Candidate& candidate : candidates) {
				const auto& slots = candidate.garment->wornIn;
				const bool	isOn = chosen.contains(std::string(candidate.defName));
				if (!isInReach(candidate) || std::ranges::any_of(slots, [&](ClothingSlot slot) { return taken.contains(slot); })) {
					continue;
				}
				const bool isFree = std::ranges::none_of(slots, [&](ClothingSlot slot) { return covered.contains(slot); });
				const bool canGo = std::ranges::none_of(slots, isOneOfFour);
				if (std::ranges::all_of(slots, isOneOfFour)) {
					EXPECT_FALSE(isFree) << "bare, with " << candidate.defName << " in reach";
				}
				if (weather == Weather::Cold && warmth <= degrees - 1.0F) {
					EXPECT_FALSE(isFree && warmth + warmthOf({std::string(candidate.defName)}) >= degrees) << "cold, with " << candidate.defName << " in reach";
				}
				if (weather == Weather::Hot && warmth >= degrees + 1.0F) {
					EXPECT_FALSE(isOn && canGo && warmthOf({std::string(candidate.defName)}) >= 1.0F) << "hot, in " << candidate.defName;
				}
				if (weather == Weather::Mild && isOn && candidate.worn && candidate.putOnFor.condition != ConditionId{}) {
					EXPECT_FALSE(std::ranges::all_of(slots, [&](ClothingSlot slot) { return !isOneOfFour(slot) || isThereOneFor(slot, candidate); }))
						<< "still in " << candidate.defName << ", which was for something that is over";
				}
			}
		}

		void SetUp() override {
			ChooseClothesTest::SetUp();
			for (const auto& [name, garment] : garments) {
				names.push_back(name);
			}
		}

		std::mt19937			 random{1644};
		std::vector<std::string> names;
		std::vector<Rule>		 rules; ///< the one that comes first, first, and in the order of the slots
		Names					 told;
		std::set<std::string>	 holding;
		Weather					 weather = Weather::Mild;
		float					 degrees = 0.0F;
	};

	TEST_F(AnyWardrobeTest, TheOrderHoldsNothingIsBaredAndWhatIsOverComesOff) {
		constexpr int kWardrobes = 400;
		constexpr int kMoments = 5;
		for (int run = 0; run < kWardrobes; ++run) {
			setUpAsks();
			setUpWardrobe();
			for (int each = 0; each < kMoments; ++each) {
				SCOPED_TRACE(std::to_string(run) + ", moment " + std::to_string(each));
				nextMoment();
				chooseAndCheck();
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

	TEST_F(ChooseClothesTest, SomebodyADegreeTooColdTakesACoatNobodyOwns) {
		for (const char* coat : {"Coat", "HeavyJacket", "PolarParka"}) {
			for (const float degrees : {5.0F, 9.0F, 15.0F}) {
				garments.at("Shirt").effects[0].value = degrees - 5.0F;
				candidates.clear();
				wearing({"Shirt", "Trousers"});
				shared(coat, 99.0F);
				cold(degrees - 1.0F);
				EXPECT_EQ(wears(), (Names{"Shirt", "Trousers"})) << coat << " at " << degrees << ": warm enough";
				cold(degrees);
				EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", coat})) << degrees;
			}
		}
	}

	TEST_F(ChooseClothesTest, TwoConditionsThatCarryTheSameEffectCountOnceAsTheStricter) {
		colony.addCondition(triggers("combat", {outfit({"RainJacket"})}));
		wearing({"Shirt", "Trousers", "RainJacket"});
		inPack("RadiationSuit");
		holds("combat");
		holdsBy("radiation", 37.0F);
		holdsBy("fallout", 37.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RainJacket"})) << "once, or it would be worth taking the jacket off";
		calm();
		define("LeadVest", {ClothingSlot::Midlayer}, "Vests", 0.0F);
		garments.at("LeadVest").effects.push_back({.name = "radiation", .value = 6.0F});
		inPack("LeadVest");
		holdsBy("radiation", 5.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RainJacket", "LeadVest"}));
		holdsBy("fallout", 27.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "RadiationSuit"})) << "the vest is enough for only one of them";
	}

	TEST_F(ChooseClothesTest, NothingThatCoolsThemBeatsWhatWasAskedForEither) {
		define("IceVest", {ClothingSlot::Midlayer}, "Vests", -200.0F);
		colony.addCondition(triggers("combat", {outfit({"Breastplate"})}));
		wearing({"Shirt", "Trousers", "Breastplate"});
		inPack("IceVest");
		holds("combat");
		hot(-300.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "Breastplate"}));
	}

	TEST_F(ChooseClothesTest, TheReasonNamesTheNearestOfSomebodyElses) {
		constexpr ecs::EntityID kCy = 3;
		colony.assign(kAna, outfit({"Coat"}));
		around("Coat", kCy, 50.0F);
		around("Coat", kBo, 20.0F);
		around("Coat", kCy, 30.0F);
		wears();
		EXPECT_EQ(answer(ClothingSlot::Outerwear).notWorn->owner, kBo);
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

	TEST_F(ChooseClothesTest, NoHeatAndNoLimitTakesOffWhatCoversThemWithNothingInItsPlace) {
		colony.setSlot(kAna, ClothingSlot::Tops, ticksOf({"DressShirt"}));
		wearing({"Underclothes", "WoolShirt", "Trousers", "Boots"});
		hot(-60.0F);
		const Names dressed{"Underclothes", "WoolShirt", "Trousers", "Boots"};
		EXPECT_EQ(wears(), dressed);
		inPack("Shoes");
		EXPECT_EQ(wears(), (Names{"Underclothes", "WoolShirt", "Trousers", "Shoes"})) << "but they change into lighter ones";
		garments.at("Boots").effects[0].value = 30.0F;
		candidates.pop_back();
		EXPECT_EQ(wears(), dressed) << "however warm they are";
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

	// Combat asks for either jacket and sleep for the light one, and the parka is warmer than both.
	TEST_F(ChooseClothesTest, ALowerAskNeverCostsAHigherOne) {
		colony.addCondition(triggers("combat", {outfit({"RainJacket", "HeavyJacket"})}));
		holds("combat");
		holds("sleep");
		wearing({"Shirt", "Trousers"});
		inPack("RainJacket");
		inPack("HeavyJacket");
		inPack("PolarParka");
		for (const bool withTheLower : {false, true}) {
			if (withTheLower) {
				colony.addCondition(triggers("sleep", {outfit({"RainJacket"})}));
			}
			for (const float degrees : {50.0F, 55.0F, 60.0F}) {
				cold(degrees);
				EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "HeavyJacket"})) << degrees << (withTheLower ? " with the lower ask" : "");
			}
		}
	}
	TEST_F(ChooseClothesTest, MeetingOnlyTheLowerAskBeatsMeetingNeither) {
		colony.addCondition(triggers("combat", {outfit({"RainJacket"})}));
		colony.addCondition(triggers("sleep", {outfit({"RainJacket", "HeavyJacket"})}));
		holds("combat");
		holds("sleep");
		wearing({"Shirt", "Trousers"});
		inPack("RainJacket");
		inPack("HeavyJacket");
		inPack("PolarParka");
		cold(60.0F);
		EXPECT_EQ(wears(), (Names{"Shirt", "Trousers", "HeavyJacket"}));
	}

	TEST_F(ChooseClothesTest, WhatIsGivenToSomebodyElseComesOffWithNothingInItsPlace) {
		wearing({"Shirt", "Trousers"});
		candidates[0].owner = kBo;
		EXPECT_EQ(wears(), Names{"Trousers"});
	}

	// Only taking the suit off would let the parka on.
	TEST_F(ChooseClothesTest, NobodyBaresTheirLegsForAParka) {
		wearing({"Suit"});
		inPack("PolarParka");
		cold(50.0F);
		EXPECT_EQ(wears(), Names{"Suit"});
	}

} // namespace
