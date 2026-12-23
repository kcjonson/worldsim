// What someone should wear (docs/technical/outfits.md). Each worked example of docs/design/game-systems/colonists/
// clothing.md and the letting go of ownership.md is a test under a name that says it; the rest are the edges between.

#include "OutfitResolver.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace outfits {

	namespace {

		using assets::GarmentLayer;
		using assets::GarmentPlace;

		constexpr ecs::EntityID kAna = 101;
		constexpr ecs::EntityID kDex = 102;
		constexpr ecs::EntityID kNobody = ecs::kInvalidEntity;

		constexpr Spot kBodyUnderwear{.place = GarmentPlace::Body, .layer = GarmentLayer::Underwear};
		constexpr Spot kLegsUnderwear{.place = GarmentPlace::Legs, .layer = GarmentLayer::Underwear};
		constexpr Spot kBody{.place = GarmentPlace::Body, .layer = GarmentLayer::Clothes};
		constexpr Spot kLegs{.place = GarmentPlace::Legs, .layer = GarmentLayer::Clothes};
		constexpr Spot kFeet{.place = GarmentPlace::Feet, .layer = GarmentLayer::Clothes};
		constexpr Spot kHead{.place = GarmentPlace::Head, .layer = GarmentLayer::Clothes};
		constexpr Spot kBodyOver{.place = GarmentPlace::Body, .layer = GarmentLayer::Over};
		constexpr Spot kHandsOver{.place = GarmentPlace::Hands, .layer = GarmentLayer::Over};
		constexpr Spot kNeckOver{.place = GarmentPlace::Neck, .layer = GarmentLayer::Over};
		constexpr Spot kHeadOver{.place = GarmentPlace::Head, .layer = GarmentLayer::Over};
		constexpr Spot kBodyArmour{.place = GarmentPlace::Body, .layer = GarmentLayer::Armour};
		constexpr Spot kHeadArmour{.place = GarmentPlace::Head, .layer = GarmentLayer::Armour};
		constexpr Spot kBack{.place = GarmentPlace::Back, .layer = std::nullopt};

		// Air temperature isn't in the game, so the cold of the spec's examples is a row of its own here.
		const std::string kCold = "below_5";
		const std::string kFelling = "fell_trees";

		struct GarmentRow {
			std::string					name;
			std::string					kind;
			std::vector<GarmentPlace>	places;
			std::optional<GarmentLayer> layer;
		};

		const assets::GarmentDef& defOf(const std::string& name) {
			static const std::map<std::string, assets::GarmentDef> defs = [] {
				std::map<std::string, assets::GarmentDef> made;
				for (const GarmentRow& row : std::vector<GarmentRow>{
						 {"Underclothes", "underclothes", {GarmentPlace::Body, GarmentPlace::Legs}, GarmentLayer::Underwear},
						 {"Shirt", "shirt", {GarmentPlace::Body}, GarmentLayer::Clothes},
						 {"Dress", "dress", {GarmentPlace::Body, GarmentPlace::Legs}, GarmentLayer::Clothes},
						 {"Nightshirt", "nightshirt", {GarmentPlace::Body, GarmentPlace::Legs}, GarmentLayer::Clothes},
						 {"Trousers", "trousers", {GarmentPlace::Legs}, GarmentLayer::Clothes},
						 {"Shoes", "shoes", {GarmentPlace::Feet}, GarmentLayer::Clothes},
						 {"Boots", "boots", {GarmentPlace::Feet}, GarmentLayer::Clothes},
						 {"Cap", "cap", {GarmentPlace::Head}, GarmentLayer::Clothes},
						 {"LoggingHat", "logging hat", {GarmentPlace::Head}, GarmentLayer::Clothes},
						 {"LongCoat", "coat", {GarmentPlace::Body, GarmentPlace::Legs}, GarmentLayer::Over},
						 {"ModdedParka", "coat", {GarmentPlace::Body}, GarmentLayer::Over},
						 {"PaddedJacket", "jacket", {GarmentPlace::Body}, GarmentLayer::Over},
						 {"WorkGloves", "gloves", {GarmentPlace::Hands}, GarmentLayer::Over},
						 {"Mittens", "gloves", {GarmentPlace::Hands}, GarmentLayer::Over},
						 {"Scarf", "scarf", {GarmentPlace::Neck}, GarmentLayer::Over},
						 {"WoolHat", "hat", {GarmentPlace::Head}, GarmentLayer::Over},
						 {"Breastplate", "breastplate", {GarmentPlace::Body, GarmentPlace::Legs}, GarmentLayer::Armour},
						 {"Helmet", "helmet", {GarmentPlace::Head}, GarmentLayer::Armour},
						 {"Backpack", "pack", {GarmentPlace::Back}, std::nullopt},
					 }) {
					assets::GarmentDef& def = made[row.name];
					def.kind = row.kind;
					def.places = row.places;
					def.layer = row.layer;
				}
				return made;
			}();
			return defs.at(name);
		}

		WearAnyOf anything() { return {.choices = {Choice{}}}; }
		Choice	  kind(std::string name) { return {.kind = std::move(name), .garment = {}, .material = {}, .color = {}}; }
		Choice	  garment(std::string name) { return {.kind = {}, .garment = std::move(name), .material = {}, .color = {}}; }
		template <typename... Choices>
		WearAnyOf any(Choices... choices) {
			return {.choices = {choices...}};
		}

		OutfitSet setOf(Condition condition, std::vector<Entry> entries, bool only = false) {
			OutfitSet set{.id = kNoSet, .condition = std::move(condition), .only = only, .entries = {}};
			for (Entry& entry : entries) {
				set.put(std::move(entry));
			}
			return set;
		}

		std::vector<Entry> everydayEntries() {
			return {
				{.spot = kBodyUnderwear, .wear = anything(), .worn = WornWhen::IfToHand},
				{.spot = kLegsUnderwear, .wear = anything(), .worn = WornWhen::IfToHand},
				{.spot = kBody, .wear = any(kind("shirt"), kind("dress"))},
				{.spot = kLegs, .wear = any(kind("trousers"))},
				{.spot = kFeet, .wear = anything()},
				{.spot = kBodyOver, .wear = any(kind("coat"), kind("jacket")), .worn = WornWhen::AsNeeded},
				{.spot = kHandsOver, .wear = any(kind("gloves")), .worn = WornWhen::AsNeeded},
				{.spot = kNeckOver, .wear = any(kind("scarf")), .worn = WornWhen::AsNeeded},
				{.spot = kHeadOver, .wear = any(kind("hat")), .worn = WornWhen::AsNeeded},
			};
		}

		/// One colonist, Ana, and the clothes about her.
		class OutfitResolverTest : public ::testing::Test {
		  protected:
			void colony(std::vector<OutfitSet> sets) {
				outfits = std::make_unique<ColonyOutfits>(std::vector{Outfit{.id = 0, .name = "Everyday", .sets = std::move(sets)}});
			}
			/// The id of a set of the first outfit, 0 the top one.
			[[nodiscard]] SetId set(size_t position) const { return outfits->outfits().front().sets.at(position).id; }

			struct Lying {
				float		  at = 5.0F;
				ecs::EntityID owner = kNobody;
				std::string	  material = "CottonCloth";
				std::string	  color = "Natural";
			};
			ecs::EntityID lying(const std::string& name, const Lying& how) {
				garments.push_back({
					.id = nextGarment++,
					.def = &defOf(name),
					.defName = name,
					.material = how.material,
					.color = how.color,
					.owner = how.owner,
					.wornBy = kNobody,
					.distance = how.at,
				});
				++clothes;
				return garments.back().id;
			}
			ecs::EntityID lying(const std::string& name) { return lying(name, Lying{}); }
			ecs::EntityID wearing(const std::string& name) {
				const ecs::EntityID id = lying(name, {.at = 0.0F, .owner = kAna});
				garments.back().wornBy = kAna;
				return id;
			}
			Garment& garmentOf(ecs::EntityID id) { return *std::ranges::find(garments, id, &Garment::id); }

			[[nodiscard]] Answer ask() const {
				return resolve({
					.outfits = *outfits,
					.choosing = choosing,
					.colonist = kAna,
					.circumstances = circumstances,
					.dressing = dressing,
					.garments = garments,
					.clothes = clothes,
				});
			}

			/// Takes `step` as a colonist would: what is put on becomes hers, and what comes off waits a metre away.
			void take(const Step& step) {
				for (const ecs::EntityID off : step.takesOff) {
					garmentOf(off).wornBy = kNobody;
					garmentOf(off).distance = 1.0F;
				}
				for (const ecs::EntityID gone : step.letsGo) {
					garmentOf(gone).owner = kNobody;
				}
				if (step.putOn != kNobody) {
					garmentOf(step.putOn).wornBy = kAna;
					garmentOf(step.putOn).owner = kAna;
					garmentOf(step.putOn).distance = 0.0F;
				}
				taken(dressing, step);
				++clothes;
			}
			/// Asks, and does all it says.
			Answer dress() {
				Answer answer = ask();
				settle(dressing, answer);
				for (const Step& step : answer.steps) {
					take(step);
				}
				return answer;
			}

			[[nodiscard]] bool isOn(ecs::EntityID id) const { return std::ranges::find(garments, id, &Garment::id)->wornBy == kAna; }

			std::unique_ptr<ColonyOutfits> outfits;
			Choosing					   choosing{.farthest = 100.0F, .toHand = 10.0F, .ownWorth = 50.0F, .changeWorth = 25.0F};
			Circumstances				   circumstances;
			Dressing					   dressing;
			std::vector<Garment>		   garments;
			ecs::EntityID				   nextGarment = 1;
			uint64_t					   clothes = 0;
		};

		/// The ui's words for a reason, to show that a reason holds all they need.
		std::string words(const Reason& reason, const std::vector<Garment>& garments, const std::string& noun, const std::string& activity) {
			const std::map<std::string, std::string> labels = {{"WorkGloves", "Work Gloves"}, {"Nightshirt", "Nightshirt"}};
			const auto								 found = std::ranges::find(garments, reason.garment, &Garment::id);
			const std::string						 label = found != garments.end() ? labels.at(found->defName) : "";
			switch (reason.why) {
				case Why::OutOfReach:
					return "No " + noun + " within reach";
				case Why::SomeoneElses:
					return reason.howMany == 1 && reason.colonist == kDex ? "The only " + label + " are Dex's" : "";
				case Why::Covered:
					return "Covered by " + label;
				case Why::Fills:
					return "Wearing " + label + " for " + activity;
				default:
					return "";
			}
		}

		// ─── Sets (clothing.md, "Sets") ──────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, ALoggingSetPutsOnItsGlovesAndLeavesTheShirtTrousersAndBootsAlone) {
			colony({setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(garment("WorkGloves"))}})});
			const ecs::EntityID shirt = wearing("Shirt");
			const ecs::EntityID trousers = wearing("Trousers");
			const ecs::EntityID boots = wearing("Boots");
			const ecs::EntityID gloves = lying("WorkGloves");
			circumstances.activityRows = {"gathering", kFelling};

			const Answer answer = ask();
			ASSERT_EQ(answer.steps.size(), 1U);
			EXPECT_EQ(answer.steps[0].putOn, gloves);
			EXPECT_TRUE(answer.steps[0].takesOff.empty());
			EXPECT_EQ(answer.wearing, (std::vector{shirt, trousers, boots, gloves}));
			EXPECT_EQ(answer.at(kBody).reason.why, Why::LeftAsItIs);
			EXPECT_EQ(answer.at(kBody).garment, shirt);
		}

		TEST_F(OutfitResolverTest, OnAColdDayAtTheTreesWorkGlovesACoatAndAShirtEachComeFromTheirOwnSet) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(garment("WorkGloves"))}}),
				setOf(WhenDoing{kCold}, {{.spot = kHandsOver, .wear = any(kind("gloves"))}, {.spot = kBodyOver, .wear = any(kind("coat"))}}),
				setOf(WhenAlways{}, {{.spot = kBody, .wear = any(kind("shirt"))}, {.spot = kLegs, .wear = any(kind("trousers"))}}),
			});
			lying("Mittens", {.at = 1.0F, .owner = kAna});
			const ecs::EntityID gloves = lying("WorkGloves");
			const ecs::EntityID coat = lying("LongCoat");
			const ecs::EntityID shirt = lying("Shirt");
			circumstances.activityRows = {kFelling, kCold};

			const Answer answer = ask();
			EXPECT_EQ(answer.at(kHandsOver).garment, gloves);
			EXPECT_EQ(answer.at(kHandsOver).reason.set, set(0));
			EXPECT_EQ(answer.at(kBodyOver).garment, coat);
			EXPECT_EQ(answer.at(kBodyOver).reason.set, set(1));
			EXPECT_EQ(answer.at(kBody).garment, shirt);
			EXPECT_EQ(answer.at(kBody).reason.set, set(2));
			EXPECT_EQ(answer.entry(set(1), kHandsOver)->reason, (Reason{.why = Why::Outranked, .set = set(0), .garment = gloves}));
		}

		TEST_F(OutfitResolverTest, ADressPickedFirstLeavesNothingForAnyTrousersLowerDown) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kBody, .wear = any(kind("dress"))}}),
				setOf(WhenAlways{}, {{.spot = kLegs, .wear = any(kind("trousers"))}}),
			});
			const ecs::EntityID trousers = wearing("Trousers");
			const ecs::EntityID dressed = lying("Dress");
			circumstances.activityRows = {kFelling};

			const Answer answer = ask();
			EXPECT_EQ(answer.wearing, std::vector{dressed});
			ASSERT_EQ(answer.steps.size(), 1U);
			EXPECT_EQ(answer.steps[0].takesOff, std::vector{trousers});
			EXPECT_EQ(answer.at(kLegs).reason, (Reason{.why = Why::Covered, .set = set(0), .garment = dressed}));
			EXPECT_EQ(answer.entry(set(1), kLegs)->reason.why, Why::Covered);
		}

		TEST_F(OutfitResolverTest, WithTrousersPickedFirstALowerShirtOrDressCanOnlyBeAShirt) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kLegs, .wear = any(kind("trousers"))}}),
				setOf(WhenAlways{}, {{.spot = kBody, .wear = any(kind("shirt"), kind("dress"))}}),
			});
			const ecs::EntityID trousers = lying("Trousers");
			const ecs::EntityID dressed = lying("Dress", {.at = 1.0F, .owner = kAna});
			circumstances.activityRows = {kFelling};
			EXPECT_EQ(ask().at(kBody).reason, (Reason{.why = Why::InTheWay, .set = set(1), .garment = dressed}));

			const ecs::EntityID shirt = lying("Shirt", {.at = 90.0F});
			EXPECT_EQ(ask().wearing, (std::vector{shirt, trousers}));
		}

		TEST_F(OutfitResolverTest, InOneSetADressHasTheLegsAndTrousersDoWithAShirt) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID dressed = wearing("Dress");
			lying("Trousers");
			lying("Shirt");
			EXPECT_TRUE(ask().steps.empty());
			EXPECT_EQ(ask().at(kLegs).reason.why, Why::Covered);
			EXPECT_EQ(ask().at(kLegs).garment, dressed);
		}

		TEST_F(OutfitResolverTest, AnOnlySetBaresWhatNeitherItNorASetAboveItNames) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(kind("gloves"))}}),
				setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true),
				setOf(WhenAlways{}, everydayEntries()),
			});
			const ecs::EntityID shirt = wearing("Shirt");
			const ecs::EntityID trousers = wearing("Trousers");
			const ecs::EntityID boots = wearing("Boots");
			const ecs::EntityID cap = wearing("Cap");
			const ecs::EntityID gloves = lying("WorkGloves");
			const ecs::EntityID nightshirt = lying("Nightshirt");
			circumstances = {.activityRows = {kFelling}, .sleeping = true};

			const Answer answer = dress();
			EXPECT_EQ(answer.wearing, (std::vector{nightshirt, gloves}));
			EXPECT_EQ(answer.at(kFeet).reason, (Reason{.why = Why::LeftOut, .set = set(1)}));
			EXPECT_EQ(answer.entry(set(2), kFeet), nullptr) << "the sets under it don't count";

			circumstances = {};
			dress();
			for (const ecs::EntityID back : {shirt, trousers, boots, cap}) {
				EXPECT_TRUE(isOn(back)) << back;
			}
			EXPECT_FALSE(isOn(nightshirt));
		}

		TEST_F(OutfitResolverTest, AMissingGarmentLeavesNobodyUndressedUnderAnOnlySet) {
			colony({
				setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true),
				setOf(WhenAlways{}, everydayEntries()),
			});
			const ecs::EntityID shirt = wearing("Shirt");
			const ecs::EntityID trousers = wearing("Trousers");
			circumstances.sleeping = true;

			const Answer answer = ask();
			EXPECT_EQ(answer.wearing, std::vector{shirt});
			EXPECT_EQ(answer.at(kBody).reason, (Reason{.why = Why::Fills, .set = set(1), .garment = shirt}));
			EXPECT_EQ(answer.entry(set(0), kBody)->reason.why, Why::NoneInColony);
			EXPECT_EQ(answer.steps.at(0).takesOff, std::vector{trousers}) << "the only set doesn't name the legs";
		}

		TEST_F(OutfitResolverTest, NothingIsBareAndAGarmentReachingIntoItIsNotChosen) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kLegs, .wear = WearNothing{}}}),
				setOf(WhenAlways{}, everydayEntries()),
			});
			const ecs::EntityID trousers = wearing("Trousers");
			lying("Dress", {.at = 1.0F, .owner = kAna});
			const ecs::EntityID shirt = lying("Shirt", {.at = 60.0F});
			circumstances.activityRows = {kFelling};

			const Answer answer = dress();
			EXPECT_EQ(answer.wearing, std::vector{shirt});
			EXPECT_EQ(answer.at(kLegs).reason, (Reason{.why = Why::AskedBare, .set = set(0)}));

			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(trousers));
		}

		TEST_F(OutfitResolverTest, WithinASetNothingAndThisOneTakeTheirSpotsBeforeALooserEntry) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			lying("Dress", {.at = 1.0F, .owner = kAna});
			const ecs::EntityID shirt = lying("Shirt", {.at = 60.0F});
			const ecs::EntityID trousers = lying("Trousers", {.at = 60.0F});
			ASSERT_TRUE(outfits->setOwn(kAna, {.set = set(0), .spot = kLegs, .entry = Entry{.spot = kLegs, .wear = WearThisOne{trousers}}}));
			EXPECT_EQ(ask().wearing, (std::vector{shirt, trousers}));

			ASSERT_TRUE(outfits->setOwn(kAna, {.set = set(0), .spot = kLegs, .entry = Entry{.spot = kLegs, .wear = WearNothing{}}}));
			EXPECT_EQ(ask().wearing, std::vector{shirt});
		}

		// ─── When a set stops applying ───────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, ACapSwappedForALoggingHatIsOnAgainAfterTheLogging) {
			colony({setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = any(garment("LoggingHat"))}}), setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID cap = wearing("Cap");
			const ecs::EntityID hat = lying("LoggingHat");
			circumstances.activityRows = {kFelling};
			const Answer logging = dress();
			EXPECT_TRUE(isOn(hat));
			ASSERT_EQ(logging.steps.size(), 1U);
			EXPECT_EQ(logging.steps[0].goesBackLater, std::vector{cap});
			EXPECT_TRUE(logging.steps[0].letsGo.empty());

			circumstances = {};
			const Answer after = dress();
			EXPECT_TRUE(isOn(cap));
			EXPECT_FALSE(isOn(hat));
			EXPECT_EQ(after.at(kHead).reason.why, Why::BackOn);
			EXPECT_TRUE(ask().steps.empty());
			EXPECT_EQ(garmentOf(hat).owner, kAna) << "only off while its set doesn't apply";
		}

		TEST_F(OutfitResolverTest, SomeoneWhoLandedInACapKeepsWearingItWhenNoSetNamesTheHead) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID cap = wearing("Cap");
			EXPECT_TRUE(ask().steps.empty());
			EXPECT_EQ(ask().at(kHead).garment, cap);
			EXPECT_EQ(ask().at(kHead).reason.why, Why::LeftAsItIs);
		}

		TEST_F(OutfitResolverTest, WhatASetPutOnStaysWhenASetThatStillAppliesAcceptsIt) {
			colony({setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(garment("WorkGloves"))}}), setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID gloves = lying("WorkGloves");
			circumstances.activityRows = {kFelling};
			dress();
			circumstances = {};
			EXPECT_TRUE(ask().steps.empty());
			EXPECT_EQ(ask().at(kHandsOver).garment, gloves);
			EXPECT_EQ(ask().at(kHandsOver).reason.set, set(1));

			ASSERT_TRUE(outfits->clearEntry(set(1), kHandsOver));
			const Answer unnamed = ask();
			ASSERT_EQ(unnamed.steps.size(), 1U);
			EXPECT_EQ(unnamed.steps[0].takesOff, std::vector{gloves});
			EXPECT_TRUE(unnamed.steps[0].goesBackLater.empty());
		}

		TEST_F(OutfitResolverTest, WorkGlovesKeptOnAfterTheWorkDontBecomeTheEverydayPair) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(garment("WorkGloves"))}}),
				setOf(WhenSleeping{}, {{.spot = kHandsOver, .wear = WearNothing{}}}),
				setOf(WhenAlways{}, {{.spot = kHandsOver, .wear = any(kind("gloves"))}}),
			});
			const ecs::EntityID gloves = lying("WorkGloves");
			const ecs::EntityID mittens = wearing("Mittens");
			dress();
			circumstances.activityRows = {kFelling};
			dress();
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(gloves));
			circumstances.sleeping = true;
			dress();
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(mittens));
		}

		TEST_F(OutfitResolverTest, AGarmentOnBeforeItsSetAppliedStaysOnAfterIt) {
			colony({setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = anything()}})});
			const ecs::EntityID cap = wearing("Cap");
			circumstances.activityRows = {kFelling};
			EXPECT_EQ(dress().at(kHead).reason.why, Why::Fills);
			circumstances = {};
			EXPECT_TRUE(ask().steps.empty());
			EXPECT_TRUE(isOn(cap));
		}

		TEST_F(OutfitResolverTest, SetsThatEndOutOfOrderStillGiveBackWhatWasOnFirst) {
			colony({
				setOf(WhenDoing{kCold}, {{.spot = kHead, .wear = any(garment("LoggingHat"), garment("Cap")), .worn = WornWhen::Always}}),
				setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = any(garment("LoggingHat"))}}),
			});
			outfits->setEntry(set(0), {.spot = kHead, .wear = WearAnyOf{.choices = {{.kind = {}, .garment = "Cap", .material = "Wool", .color = {}}}}});
			const ecs::EntityID first = wearing("Cap");
			const ecs::EntityID hat = lying("LoggingHat");
			const ecs::EntityID warm = lying("Cap", {.material = "Wool"});
			circumstances.activityRows = {kFelling};
			dress();
			EXPECT_TRUE(isOn(hat));
			circumstances.activityRows = {kFelling, kCold};
			dress();
			EXPECT_TRUE(isOn(warm));
			circumstances.activityRows = {kCold};
			EXPECT_TRUE(dress().steps.empty());
			circumstances.activityRows = {};
			dress();
			EXPECT_TRUE(isOn(first)) << "not the logging hat, whose set is over too";
		}

		// ─── The Everyday set, and what it does about the weather ────────────────────────────────────────────

		TEST_F(OutfitResolverTest, EverydayDressesSomeoneInEachOfItsSpots) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID under = lying("Underclothes");
			const ecs::EntityID shirt = lying("Shirt");
			const ecs::EntityID trousers = lying("Trousers");
			const ecs::EntityID boots = lying("Boots");
			lying("Breastplate");
			lying("Cap");
			const Answer answer = dress();
			EXPECT_EQ(answer.wearing, (std::vector{under, shirt, trousers, boots}));
			EXPECT_EQ(answer.at(kLegsUnderwear).reason.why, Why::Covered);
			EXPECT_EQ(answer.at(kBodyArmour).reason.why, Why::LeftAsItIs);
			EXPECT_TRUE(ask().steps.empty());
		}

		TEST_F(OutfitResolverTest, NobodyMakesATripForUnderwear) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID under = lying("Underclothes", {.at = 14.0F, .owner = kAna});
			const Answer		answer = ask();
			EXPECT_TRUE(answer.steps.empty());
			EXPECT_EQ(answer.at(kBodyUnderwear).reason.why, Why::OutOfReach);
			garmentOf(under).distance = 3.0F;
			EXPECT_EQ(ask().wearing, std::vector{under});
		}

		TEST_F(OutfitResolverTest, WithNoAirTemperatureAsNeededClothesStayOnAndNobodyFetchesAny) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID coat = wearing("LongCoat");
			const ecs::EntityID gloves = lying("WorkGloves", {.at = 1.0F, .owner = kAna});
			const Answer		answer = ask();
			EXPECT_TRUE(answer.steps.empty());
			EXPECT_EQ(answer.at(kBodyOver).garment, coat);
			EXPECT_EQ(answer.at(kHandsOver).reason, (Reason{.why = Why::NotNeeded, .set = set(0), .garment = gloves}));

			Entry always = *outfits->outfits().front().sets.front().entryFor(kHandsOver);
			always.worn = WornWhen::Always;
			ASSERT_TRUE(outfits->setEntry(set(0), always));
			EXPECT_EQ(ask().at(kHandsOver).garment, gloves);
		}

		TEST_F(OutfitResolverTest, SomeoneWhoLandsInABreastplateKeepsItOnAndTakesItOffToSleep) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID jacket = wearing("PaddedJacket");
			const ecs::EntityID plate = wearing("Breastplate");
			const ecs::EntityID pack = wearing("Backpack");
			EXPECT_TRUE(dress().steps.empty());

			circumstances.sleeping = true;
			const Answer asleep = dress();
			EXPECT_EQ(asleep.wearing, std::vector{jacket});
			EXPECT_EQ(asleep.at(kBodyArmour).reason.why, Why::Asleep);
			EXPECT_EQ(asleep.at(kBack).reason.why, Why::Asleep);

			circumstances.sleeping = false;
			dress();
			EXPECT_TRUE(isOn(plate));
			EXPECT_TRUE(isOn(pack));
		}

		TEST_F(OutfitResolverTest, ArmourComesOffToSleepEvenWhereASetAsksForIt) {
			colony({setOf(WhenAlways{}, {{.spot = kBodyArmour, .wear = any(kind("breastplate"))}})});
			wearing("Breastplate");
			circumstances.sleeping = true;
			EXPECT_TRUE(ask().wearing.empty());
			EXPECT_EQ(ask().entry(set(0), kBodyArmour)->reason.why, Why::Asleep);
		}

		TEST_F(OutfitResolverTest, AnAsNeededCoatTakenOffForTheNightIsOnAgainInTheMorning) {
			colony({setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true), setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID coat = wearing("LongCoat");
			circumstances.sleeping = true;
			dress();
			EXPECT_FALSE(isOn(coat));
			circumstances.sleeping = false;
			dress();
			EXPECT_TRUE(isOn(coat)) << "going back on is no fetching for the weather";
		}

		TEST_F(OutfitResolverTest, SomeoneCalledAwayHalfwayGoesOnFromThere) {
			colony({setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = any(garment("LoggingHat"))}}), setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID cap = wearing("Cap");
			const ecs::EntityID shirt = lying("Shirt");
			const ecs::EntityID hat = lying("LoggingHat");
			circumstances.activityRows = {kFelling};
			ASSERT_EQ(ask().steps.size(), 2U);
			take(ask().steps.front());
			EXPECT_TRUE(isOn(shirt));
			EXPECT_TRUE(isOn(cap));
			ASSERT_EQ(ask().steps.size(), 1U);
			EXPECT_EQ(ask().steps.front().putOn, hat);
			circumstances = {};
			EXPECT_TRUE(ask().steps.empty()) << "the hat never went on, so nothing is owed back";
		}

		TEST_F(OutfitResolverTest, AnOnlySetLeavesThePackOn) {
			colony({setOf(WhenDoing{kFelling}, {{.spot = kBody, .wear = any(kind("shirt"))}}, true)});
			const ecs::EntityID shirt = wearing("Shirt");
			const ecs::EntityID pack = wearing("Backpack");
			circumstances.activityRows = {kFelling};
			EXPECT_EQ(ask().wearing, (std::vector{shirt, pack}));
		}

		// ─── What can be worn together ───────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, AJacketGoesUnderABreastplateACapUnderAHelmetAndNobodyWearsTwoCoats) {
			colony({setOf(
				WhenAlways{},
				{
					{.spot = kBodyArmour, .wear = anything()},
					{.spot = kHeadArmour, .wear = anything()},
					{.spot = kHead, .wear = anything()},
					{.spot = kBodyOver, .wear = any(kind("jacket"))},
				}
			)});
			const ecs::EntityID coat = wearing("LongCoat");
			const ecs::EntityID jacket = lying("PaddedJacket");
			const ecs::EntityID cap = lying("Cap");
			const ecs::EntityID plate = lying("Breastplate");
			const ecs::EntityID helmet = lying("Helmet");
			const Answer		answer = ask();
			EXPECT_EQ(answer.wearing, (std::vector{cap, jacket, plate, helmet}));
			const auto off = std::ranges::find(answer.steps, jacket, &Step::putOn);
			ASSERT_NE(off, answer.steps.end());
			EXPECT_EQ(off->takesOff, std::vector{coat}) << "and nothing else comes off";
		}

		// ─── Entries, from loose to exact ────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, EachEntryFromAnyToThisOneTakesWhatItSays) {
			colony({setOf(WhenAlways{}, {{.spot = kBodyOver, .wear = anything()}})});
			const ecs::EntityID jacket = lying("PaddedJacket", {.at = 1.0F});
			const ecs::EntityID parka = lying("ModdedParka", {.at = 2.0F});
			const ecs::EntityID cotton = lying("LongCoat", {.at = 3.0F});
			const ecs::EntityID wool = lying("LongCoat", {.at = 4.0F, .material = "WoolCloth", .color = "Brown"});
			const ecs::EntityID olive = lying("LongCoat", {.at = 5.0F, .material = "WoolCloth", .color = "Olive"});
			const ecs::EntityID last = lying("LongCoat", {.at = 6.0F, .material = "WoolCloth", .color = "Olive"});
			const auto			picked = [&](Wear wear) {
				 EXPECT_TRUE(outfits->setOwn(kAna, {.set = set(0), .spot = kBodyOver, .entry = Entry{.spot = kBodyOver, .wear = std::move(wear)}}));
				 return ask().at(kBodyOver).garment;
			};
			EXPECT_EQ(picked(WearNothing{}), kNobody);
			EXPECT_EQ(picked(anything()), jacket);
			EXPECT_EQ(picked(any(kind("coat"))), parka) << "a modded coat is a coat";
			EXPECT_EQ(picked(any(garment("LongCoat"))), cotton);
			EXPECT_EQ(picked(any(Choice{.kind = {}, .garment = "LongCoat", .material = "WoolCloth", .color = {}})), wool);
			EXPECT_EQ(picked(any(Choice{.kind = "coat", .garment = {}, .material = "WoolCloth", .color = {}})), wool) << "any coat, in wool";
			EXPECT_EQ(picked(any(Choice{.kind = "coat", .garment = {}, .material = {}, .color = "Olive"})), olive);
			EXPECT_EQ(picked(WearThisOne{last}), last);
		}

		TEST_F(OutfitResolverTest, AnEntryNothingCanFillFallsToTheNextSetThatNamesTheSpot) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kFeet, .wear = any(kind("boots"))}}),
				setOf(WhenAlways{}, {{.spot = kFeet, .wear = anything()}}),
			});
			const ecs::EntityID shoes = lying("Shoes");
			circumstances.activityRows = {kFelling};
			EXPECT_EQ(ask().at(kFeet).garment, shoes);
			EXPECT_EQ(ask().at(kFeet).reason.set, set(1));
			EXPECT_EQ(ask().entry(set(0), kFeet)->reason.why, Why::NoneInColony);
		}

		TEST_F(OutfitResolverTest, WhatTheyHaveOnStaysWhereNothingCanFillTheEntry) {
			colony({setOf(WhenAlways{}, {{.spot = kFeet, .wear = any(kind("boots"))}})});
			const ecs::EntityID shoes = wearing("Shoes");
			EXPECT_TRUE(ask().steps.empty());
			EXPECT_EQ(ask().at(kFeet).garment, shoes);
			EXPECT_EQ(ask().at(kFeet).reason.why, Why::NoneInColony);
		}

		// ─── Choosing ────────────────────────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, TheirOwnAndTheNearerWeighAgainstEachOther) {
			colony({setOf(WhenAlways{}, {{.spot = kBody, .wear = any(kind("shirt"))}})});
			const ecs::EntityID shared = lying("Shirt", {.at = 10.0F});
			const ecs::EntityID own = lying("Shirt", {.at = 55.0F, .owner = kAna});
			EXPECT_EQ(ask().at(kBody).garment, own);
			garmentOf(own).distance = 65.0F;
			EXPECT_EQ(ask().at(kBody).garment, shared);
			garmentOf(shared).distance = 20.0F;
			EXPECT_EQ(ask().at(kBody).garment, own);
		}

		TEST_F(OutfitResolverTest, NobodyCrossesTheMapForAHat) {
			colony({setOf(WhenAlways{}, {{.spot = kHeadOver, .wear = any(kind("hat"))}})});
			const ecs::EntityID hat = lying("WoolHat", {.at = 101.0F, .owner = kAna});
			const Answer		answer = ask();
			EXPECT_TRUE(answer.steps.empty());
			EXPECT_EQ(answer.at(kHeadOver).reason, (Reason{.why = Why::OutOfReach, .set = set(0), .garment = hat, .distance = 101.0F, .howMany = 1}));
			garmentOf(hat).distance = 100.0F;
			EXPECT_EQ(ask().at(kHeadOver).garment, hat);
		}

		TEST_F(OutfitResolverTest, NobodySwapsBetweenTwoEqualShirts) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			lying("Shirt", {.at = 0.0F, .owner = kAna});
			const ecs::EntityID on = wearing("Shirt");
			EXPECT_TRUE(ask().steps.empty());

			colony({setOf(WhenSleeping{}, {{.spot = kBody, .wear = WearNothing{}}}), setOf(WhenAlways{}, everydayEntries())});
			dress();
			circumstances.sleeping = true;
			dress();
			EXPECT_FALSE(isOn(on));
			circumstances.sleeping = false;
			dress();
			EXPECT_TRUE(isOn(on)) << "yesterday's shirt again, though the other is a metre nearer";
		}

		TEST_F(OutfitResolverTest, AGarmentThatBelongsToSomeoneElseIsNeverPicked) {
			colony({setOf(WhenAlways{}, {{.spot = kBody, .wear = any(kind("shirt"))}})});
			lying("Shirt", {.at = 1.0F, .owner = kDex});
			lying("Shirt", {.at = 2.0F});
			garments.back().wornBy = kDex;
			EXPECT_TRUE(ask().steps.empty());
			EXPECT_EQ(ask().at(kBody).reason.howMany, 2U);

			const ecs::EntityID given = wearing("Shirt");
			garmentOf(given).owner = kDex;
			ASSERT_EQ(ask().steps.size(), 1U);
			EXPECT_EQ(ask().steps[0].takesOff, std::vector{given}) << "nor kept on once it is given away";
			EXPECT_TRUE(ask().steps[0].goesBackLater.empty());
		}

		TEST_F(OutfitResolverTest, AGarmentAnotherColonistsVersionAsksForByNameIsLeftForThem) {
			colony({setOf(WhenAlways{}, {{.spot = kBodyOver, .wear = any(kind("coat"))}})});
			const ecs::EntityID coat = lying("LongCoat");
			ASSERT_TRUE(outfits->setOwn(kDex, {.set = set(0), .spot = kBodyOver, .entry = Entry{.spot = kBodyOver, .wear = WearThisOne{coat}}}));
			EXPECT_EQ(ask().at(kBodyOver).reason, (Reason{.why = Why::SomeoneElses, .set = set(0), .garment = coat, .colonist = kDex, .howMany = 1}));
		}

		TEST_F(OutfitResolverTest, TheOrderGarmentsAreListedInDecidesNothing) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			for (const char* name : {"Shirt", "Shirt", "Dress", "Trousers", "Trousers", "Boots", "Shoes", "Underclothes"}) {
				lying(name);
			}
			wearing("Cap");
			wearing("Breastplate");
			circumstances.sleeping = true;
			const Answer listed = ask();
			EXPECT_EQ(listed.at(kBody).garment, 1U) << "the first made, all else equal";
			std::ranges::reverse(garments);
			EXPECT_EQ(ask(), listed);
		}

		// ─── Letting go (ownership.md) ───────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, AReplacedGarmentIsLetGoUnlessAnotherEntryAsksForItByName) {
			colony({setOf(WhenSleeping{}, {}), setOf(WhenAlways{}, {{.spot = kBody, .wear = any(kind("shirt"))}})});
			const ecs::EntityID cotton = wearing("Shirt");
			const ecs::EntityID wool = lying("Shirt", {.material = "WoolCloth"});
			dress();
			ASSERT_TRUE(outfits->setEntry(set(1), {.spot = kBody, .wear = any(Choice{.kind = "shirt", .garment = {}, .material = "WoolCloth", .color = {}})}));

			ASSERT_EQ(ask().steps.size(), 1U);
			EXPECT_EQ(ask().steps[0].putOn, wool);
			EXPECT_EQ(ask().steps[0].takesOff, std::vector{cotton});
			EXPECT_EQ(ask().steps[0].letsGo, std::vector{cotton});
			EXPECT_TRUE(ask().steps[0].goesBackLater.empty());

			ASSERT_TRUE(outfits->setOwn(kAna, {.set = set(0), .spot = kBody, .entry = Entry{.spot = kBody, .wear = WearThisOne{cotton}}}));
			EXPECT_TRUE(ask().steps[0].letsGo.empty());
			EXPECT_EQ(ask().steps[0].goesBackLater, std::vector{cotton});
		}

		TEST_F(OutfitResolverTest, AGarmentOffOnlyWhileAnotherSetAppliesIsNotLetGo) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kLegs, .wear = any(kind("trousers"))}}),
				setOf(WhenAlways{}, {{.spot = kBody, .wear = any(kind("shirt"), kind("dress"))}}),
			});
			const ecs::EntityID dressed = wearing("Dress");
			lying("Shirt");
			lying("Trousers");
			dress();
			circumstances.activityRows = {kFelling};
			const Answer felling = dress();
			EXPECT_FALSE(isOn(dressed));
			for (const Step& step : felling.steps) {
				EXPECT_TRUE(step.letsGo.empty());
			}
			EXPECT_EQ(garmentOf(dressed).owner, kAna);
		}

		// ─── Reasons ─────────────────────────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, AReasonHoldsWhatTheUiPutsInWords) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(garment("WorkGloves"))}}),
				setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true),
			});
			circumstances.activityRows = {kFelling};
			const ecs::EntityID gloves = lying("WorkGloves", {.at = 340.0F});
			const auto			said = [&](const Spot& spot) { return words(ask().at(spot).reason, garments, "gloves", "Fell trees"); };
			EXPECT_EQ(said(kHandsOver), "No gloves within reach");
			garmentOf(gloves).owner = kDex;
			EXPECT_EQ(said(kHandsOver), "The only Work Gloves are Dex's");
			garmentOf(gloves).owner = kAna;
			garmentOf(gloves).distance = 0.0F;
			EXPECT_EQ(said(kHandsOver), "Wearing Work Gloves for Fell trees");
			lying("Nightshirt");
			circumstances = {.activityRows = {}, .sleeping = true};
			EXPECT_EQ(said(kLegs), "Covered by Nightshirt");
		}

		// ─── Asking no more than needed ──────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, AnAnswerIsGoodUntilWhatItCameFromChangesOrSomethingMissingComesWithinReach) {
			colony({setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(kind("gloves"))}}), setOf(WhenAlways{}, everydayEntries())});
			const ecs::EntityID shirt = wearing("Shirt");
			const auto			now = [&] {
				 return stampOf({.outfits = *outfits, .clothes = clothes, .colonist = kAna, .circumstances = circumstances, .wearing = std::vector{shirt}});
			};
			const Answer answer = ask();
			EXPECT_TRUE(stillGood(answer, now(), 1.0e6F)) << "nothing they lack is anywhere, so walking brings nothing nearer";

			circumstances.activityRows = {"crafting"};
			EXPECT_TRUE(stillGood(answer, now(), 0.0F)) << "an activity no set asks about";
			circumstances.activityRows = {kFelling};
			EXPECT_FALSE(stillGood(answer, now(), 0.0F));
			circumstances.activityRows = {};

			lying("Boots", {.at = 340.0F});
			EXPECT_FALSE(stillGood(answer, now(), 0.0F));
			const Answer far = ask();
			EXPECT_TRUE(stillGood(far, now(), 239.0F));
			EXPECT_FALSE(stillGood(far, now(), 240.0F));

			outfits->setOnly(set(0), true);
			EXPECT_FALSE(stillGood(far, now(), 0.0F));
		}

		// Whatever the outfit and the clothes: nobody wears two that clash or another's, doing what the answer says leaves
		// nothing more to do, and garments don't trade places when nothing has changed.
		TEST_F(OutfitResolverTest, DoingWhatTheAnswerSaysLeavesNothingToDo) {
			const std::vector<std::string> names = {"Underclothes", "Shirt",	"Dress",	  "Nightshirt", "Trousers", "Shoes",	   "Boots",	 "Cap",
													"LoggingHat",	"LongCoat", "ModdedParka", "PaddedJacket", "WorkGloves", "Mittens", "Scarf", "WoolHat",
													"Breastplate",	"Helmet",	"Backpack"};
			std::mt19937				   rng(1602);
			const auto below = [&](size_t count) { return static_cast<size_t>(rng() % count); };
			for (int round = 0; round < 400; ++round) {
				garments.clear();
				dressing = {};
				nextGarment = 1;
				std::vector<OutfitSet> sets;
				for (const Condition& condition : std::vector<Condition>{WhenDoing{kFelling}, WhenDoing{kCold}, WhenSleeping{}, WhenAlways{}}) {
					OutfitSet made{.id = kNoSet, .condition = condition, .only = below(3) == 0, .entries = {}};
					for (size_t count = below(6); count > 0; --count) {
						const Spot spot = allSpots()[below(allSpots().size())];
						const auto worn = static_cast<WornWhen>(below(3));
						const auto& def = defOf(names[below(names.size())]);
						const Spot	itsSpot{.place = def.places.front(), .layer = def.layer};
						switch (below(4)) {
							case 0: made.put({.spot = spot, .wear = WearNothing{}, .worn = WornWhen::Always}); break;
							case 1: made.put({.spot = spot, .wear = anything(), .worn = worn}); break;
							default: made.put({.spot = itsSpot, .wear = any(kind(def.kind)), .worn = worn}); break;
						}
					}
					sets.push_back(std::move(made));
				}
				colony(std::move(sets));
				std::vector<const assets::GarmentDef*> on;
				for (int count = 0; count < 16; ++count) {
					const std::string&	name = names[below(names.size())];
					const float			at = static_cast<float>(below(130));
					const ecs::EntityID owner = std::vector{kNobody, kAna, kDex}[below(3)];
					const ecs::EntityID id = lying(name, {.at = at, .owner = owner});
					const bool			fits = std::ranges::none_of(on, [&](const assets::GarmentDef* other) {
						 for (const Spot& spot : allSpots()) {
							 if (covers(*other, spot) && covers(defOf(name), spot)) {
								 return true;
							 }
						 }
						 return false;
					 });
					if (owner == kAna && fits) {
						on.push_back(&defOf(name));
						garmentOf(id).wornBy = kAna;
						garmentOf(id).distance = 0.0F;
					}
				}
				for (int change = 0; change < 8; ++change) {
					circumstances = {.activityRows = {}, .sleeping = below(3) == 0};
					for (const std::string& row : {kFelling, kCold}) {
						if (below(2) == 0) {
							circumstances.activityRows.push_back(row);
						}
					}
					const Answer answer = dress();
					for (const Spot& spot : allSpots()) {
						const auto there = std::ranges::count_if(garments, [&](const Garment& garment) { return garment.wornBy == kAna && covers(*garment.def, spot); });
						ASSERT_LE(there, 1) << "round " << round;
						ASSERT_EQ(there == 1, answer.at(spot).garment != kNobody) << "round " << round;
					}
					for (const Garment& garment : garments) {
						ASSERT_EQ(garment.wornBy == kAna, std::ranges::find(answer.wearing, garment.id) != answer.wearing.end()) << "round " << round;
						ASSERT_FALSE(garment.wornBy == kAna && garment.owner != kAna) << "round " << round;
					}
					ASSERT_TRUE(ask().steps.empty()) << "round " << round << " change " << change;
				}
			}
		}

	} // namespace

} // namespace outfits
