// What someone should wear (docs/technical/outfits.md). Each worked example of docs/design/game-systems/colonists/
// clothing.md and the letting go of ownership.md is a test under a name that says it; the rest are the edges between.

#include "OutfitResolver.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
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

		WearAnyOf anything() {
			return {.choices = {Choice{}}};
		}
		Choice kind(std::string name) {
			return {.kind = std::move(name), .garment = {}, .material = {}, .color = {}};
		}
		Choice garment(std::string name) {
			return {.kind = {}, .garment = std::move(name), .material = {}, .color = {}};
		}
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

		bool contains(const std::vector<ecs::EntityID>& ids, ecs::EntityID id) {
			return std::ranges::find(ids, id) != ids.end();
		}

		/// One colonist, Ana, and the clothes about her.
		class OutfitResolverTest : public ::testing::Test {
		  protected:
			void colony(std::vector<OutfitSet> sets) {
				outfits = std::make_unique<ColonyOutfits>(std::vector{Outfit{.id = 0, .name = "Everyday", .sets = std::move(sets)}});
			}
			/// The id of a set of the first outfit, 0 the top one.
			[[nodiscard]] SetId set(size_t position) const { return outfits->outfits().front().sets.at(position).id; }

			/// Gives a colonist an entry of their own in place of the outfit's.
			bool own(ecs::EntityID colonist, SetId changed, Entry entry) {
				const auto*			exact = std::get_if<WearThisOne>(&entry.wear);
				const ecs::EntityID owner = exact != nullptr ? garmentOf(exact->garment).owner : kNobody;
				return outfits->setOwn(colonist, {.set = changed, .says = std::move(entry)}, owner);
			}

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
					outfits->garmentOwned(step.putOn, kAna);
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

		TEST_F(OutfitResolverTest, ASetForARowOfTheWorkTableAppliesToAllTheWorkUnderIt) {
			colony({setOf(WhenDoing{"gathering"}, {{.spot = kHandsOver, .wear = any(kind("gloves"))}})});
			const ecs::EntityID gloves = lying("WorkGloves");
			circumstances.activityRows = {kFelling, "gathering"};
			EXPECT_EQ(ask().at(kHandsOver).garment, gloves);
			circumstances.activityRows = {"sewing", "crafting"};
			EXPECT_TRUE(ask().steps.empty());
		}

		TEST_F(OutfitResolverTest, OnAColdDayAtTheTreesWorkGlovesACoatAndAShirtEachComeFromTheirOwnSet) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(garment("WorkGloves"))}}),
				setOf(
					WhenDoing{kCold}, {{.spot = kHandsOver, .wear = any(kind("gloves"))}, {.spot = kBodyOver, .wear = any(kind("coat"))}}
				),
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
			ASSERT_TRUE(own(kAna, set(0), {.spot = kLegs, .wear = WearThisOne{trousers}}));
			EXPECT_EQ(ask().wearing, (std::vector{shirt, trousers}));

			ASSERT_TRUE(own(kAna, set(0), {.spot = kLegs, .wear = WearNothing{}}));
			EXPECT_EQ(ask().wearing, std::vector{shirt});
		}

		// ─── When a set stops applying ───────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, ACapSwappedForALoggingHatIsOnAgainAfterTheLogging) {
			colony(
				{setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = any(garment("LoggingHat"))}}), setOf(WhenAlways{}, everydayEntries())}
			);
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
			colony(
				{setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(garment("WorkGloves"))}}),
				 setOf(WhenAlways{}, everydayEntries())}
			);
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
			outfits->setEntry(
				set(0), {.spot = kHead, .wear = WearAnyOf{.choices = {{.kind = {}, .garment = "Cap", .material = "Wool", .color = {}}}}}
			);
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

		TEST_F(OutfitResolverTest, BootsPutOnForTheWorkStayOnAfterItWhileTheShoesAreOutOfReach) {
			colony({
				setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true),
				setOf(
					WhenDoing{kFelling},
					{{.spot = kFeet, .wear = any(kind("boots"))}, {.spot = kHandsOver, .wear = any(garment("WorkGloves"))}}
				),
				setOf(
					WhenAlways{},
					{{.spot = kFeet, .wear = any(kind("shoes"))},
					 {.spot = kHandsOver, .wear = any(garment("Mittens")), .worn = WornWhen::AsNeeded}}
				),
			});
			const ecs::EntityID shoes = wearing("Shoes");
			const ecs::EntityID boots = lying("Boots");
			const ecs::EntityID gloves = lying("WorkGloves");
			circumstances.activityRows = {kFelling};
			dress();
			garmentOf(shoes).distance = 340.0F;
			circumstances = {};
			const Answer after = dress();
			EXPECT_TRUE(isOn(boots)) << "nobody walks home barefoot";
			EXPECT_FALSE(isOn(gloves)) << "gloves worn as needed are no reason to keep the work's";
			EXPECT_EQ(after.at(kFeet).garment, boots);
			EXPECT_EQ(after.at(kFeet).reason.why, Why::OutOfReach);
			EXPECT_TRUE(ask().steps.empty());

			circumstances.sleeping = true;
			dress();
			EXPECT_FALSE(isOn(boots));
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(boots)) << "nor in the morning";

			EXPECT_EQ(dressing.records.size(), 2U) << "the shoes are hers and off, the boots still the work's";
			garmentOf(shoes).distance = 5.0F;
			ASSERT_EQ(ask().steps.size(), 1U);
			EXPECT_EQ(ask().steps[0].putOn, shoes);
			EXPECT_EQ(ask().steps[0].takesOff, std::vector{boots});
			EXPECT_TRUE(ask().steps[0].goesBackLater.empty());
		}

		TEST_F(OutfitResolverTest, WhatWasOnFirstGoesBackOnRatherThanTheWorksStayingOn) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kFeet, .wear = any(kind("boots"))}}),
				setOf(WhenAlways{}, {{.spot = kFeet, .wear = any(kind("sandals"))}}),
			});
			const ecs::EntityID shoes = wearing("Shoes");
			const ecs::EntityID boots = lying("Boots");
			circumstances.activityRows = {kFelling};
			dress();
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(shoes));
			EXPECT_FALSE(isOn(boots));
		}

		TEST_F(OutfitResolverTest, ANightshirtComesOffAsTheShirtGoesOn) {
			colony({setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true), setOf(WhenAlways{}, everydayEntries())}
			);
			const ecs::EntityID shirt = wearing("Shirt");
			const ecs::EntityID trousers = wearing("Trousers");
			const ecs::EntityID nightshirt = lying("Nightshirt");
			circumstances.sleeping = true;
			dress();
			circumstances = {};
			const Answer morning = ask();
			ASSERT_EQ(morning.steps.size(), 2U);
			EXPECT_EQ(morning.steps[0].putOn, shirt);
			EXPECT_EQ(morning.steps[0].takesOff, std::vector{nightshirt});
			EXPECT_TRUE(morning.steps[0].goesBackLater.empty());
			EXPECT_EQ(morning.steps[1].putOn, trousers);
		}

		TEST_F(OutfitResolverTest, ACoatTheWorkPutOnAndEverydayKeptIsOnAgainInTheMorning) {
			colony({
				setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true),
				setOf(WhenDoing{kFelling}, {{.spot = kBodyOver, .wear = any(kind("coat"))}}),
				setOf(WhenAlways{}, everydayEntries()),
			});
			const ecs::EntityID coat = lying("LongCoat");
			circumstances.activityRows = {kFelling};
			dress();
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(coat));
			circumstances.sleeping = true;
			dress();
			EXPECT_FALSE(isOn(coat));
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(coat));
		}

		TEST_F(OutfitResolverTest, WhatIsOnForASetIsSimplyTheirsOnceTheSetIsGone) {
			enum class Gone { AnotherOutfitFollowed, OutfitDeleted, SetDeleted };
			const auto check = [&](Gone how) {
				garments.clear();
				dressing = {};
				colony({setOf(WhenDoing{kFelling}, {{.spot = kBody, .wear = any(kind("shirt"))}}), setOf(WhenAlways{}, {})});
				const OutfitId first = outfits->outfits().front().id;
				const OutfitId second = outfits->add("Plain", first).value();
				ASSERT_TRUE(outfits->clearEntry(outfits->find(second)->sets.front().id, kBody));
				const ecs::EntityID cotton = lying("Shirt");
				const ecs::EntityID wool = lying("Shirt", {.at = 6.0F, .material = "WoolCloth"});
				circumstances.activityRows = {kFelling};
				dress();
				ASSERT_TRUE(isOn(cotton));

				if (how == Gone::SetDeleted) {
					ASSERT_TRUE(outfits->removeSet(set(0)));
				} else {
					ASSERT_TRUE(outfits->follow(kAna, second));
					if (how == Gone::OutfitDeleted) {
						ASSERT_TRUE(outfits->remove(first));
					}
				}
				EXPECT_TRUE(ask().steps.empty()) << "nothing names the body now, so it is left as it is";

				const SetId always = outfits->setsFor(kAna).back().id;
				ASSERT_TRUE(outfits->setEntry(always, {.spot = kBody, .wear = any(kind("shirt"))}));
				dress();
				ASSERT_TRUE(outfits->setEntry(
					always, {.spot = kBody, .wear = any(Choice{.kind = {}, .garment = {}, .material = "WoolCloth", .color = {}})}
				));
				const Answer answer = ask();
				ASSERT_EQ(answer.steps.size(), 1U);
				EXPECT_EQ(answer.steps[0].putOn, wool);
				EXPECT_EQ(answer.steps[0].takesOff, std::vector{cotton});
				EXPECT_EQ(answer.steps[0].letsGo, std::vector{cotton});
			};
			for (const Gone how : {Gone::AnotherOutfitFollowed, Gone::OutfitDeleted, Gone::SetDeleted}) {
				SCOPED_TRACE(static_cast<int>(how));
				check(how);
			}
		}

		TEST_F(OutfitResolverTest, WhatWasTheirsIsStillTheirsAfterAnotherSetPicksIt) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = anything()}}),
				setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true),
				setOf(WhenAlways{}, everydayEntries()),
			});
			const ecs::EntityID cap = wearing("Cap");
			circumstances.sleeping = true;
			dress();
			EXPECT_FALSE(isOn(cap));
			circumstances = {.activityRows = {kFelling}, .sleeping = false};
			dress();
			EXPECT_TRUE(isOn(cap));
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(cap));
		}

		TEST_F(OutfitResolverTest, ACapASetAbovePicksOverAnothersHatIsStillTheirs) {
			colony({
				setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = any(kind("cap"))}}),
				setOf(WhenDoing{"gathering"}, {{.spot = kHead, .wear = any(garment("LoggingHat"))}}),
			});
			const ecs::EntityID cap = wearing("Cap");
			const ecs::EntityID hat = lying("LoggingHat");
			circumstances.activityRows = {"gathering"};
			dress();
			EXPECT_TRUE(isOn(hat));
			circumstances.activityRows = {kFelling, "gathering"};
			dress();
			EXPECT_TRUE(isOn(cap));
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(cap));
		}

		TEST_F(OutfitResolverTest, WhatEverydayPutOnIsTheirsAndOnAgainInTheMorningWhateverOutfitTheyFollowByThen) {
			colony({setOf(WhenSleeping{}, {{.spot = kBody, .wear = WearNothing{}}}), setOf(WhenAlways{}, everydayEntries())});
			const OutfitId other = outfits->add("Plain", outfits->outfits().front().id).value();
			ASSERT_TRUE(outfits->removeSet(outfits->find(other)->sets.back().id));
			const ecs::EntityID shirt = lying("Shirt");
			dress();
			circumstances.sleeping = true;
			dress();
			EXPECT_FALSE(isOn(shirt));
			ASSERT_TRUE(outfits->follow(kAna, other));
			circumstances = {};
			dress();
			EXPECT_TRUE(isOn(shirt));
		}

		TEST_F(OutfitResolverTest, LosingASetSendsNobodyForWhatItOncePutOn) {
			enum class Gone { SetDeletedAfter, SetDeletedDuring, AnotherOutfitFollowed };
			for (const Gone how : {Gone::SetDeletedAfter, Gone::SetDeletedDuring, Gone::AnotherOutfitFollowed}) {
				SCOPED_TRACE(static_cast<int>(how));
				garments.clear();
				dressing = {};
				colony({
					setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = any(garment("LoggingHat"))}}),
					setOf(WhenDoing{"gathering"}, {{.spot = kHead, .wear = any(kind("cap"))}}),
				});
				const SetId			gathering = set(1);
				const OutfitId		other = outfits->add("Plain", outfits->outfits().front().id).value();
				const ecs::EntityID cap = lying("Cap");
				const ecs::EntityID hat = lying("LoggingHat");
				circumstances.activityRows = {"gathering"};
				dress();
				EXPECT_TRUE(isOn(cap));
				circumstances.activityRows = {kFelling, "gathering"};
				dress();
				EXPECT_TRUE(isOn(hat));
				if (how == Gone::SetDeletedDuring) {
					outfits->removeSet(gathering);
				}
				circumstances.activityRows = {"crafting"};
				dress();
				EXPECT_FALSE(isOn(hat));
				EXPECT_FALSE(isOn(cap));
				EXPECT_TRUE(dressing.records.empty()) << "nothing wants either, so they are nothing to her";
				if (how == Gone::SetDeletedAfter) {
					outfits->removeSet(gathering);
				} else if (how == Gone::AnotherOutfitFollowed) {
					outfits->follow(kAna, other);
				}
				EXPECT_TRUE(ask().steps.empty());
			}
		}

		TEST_F(OutfitResolverTest, UnderwearOffForTheNightIsNoTripInTheMorning) {
			colony({setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true), setOf(WhenAlways{}, everydayEntries())}
			);
			const ecs::EntityID under = wearing("Underclothes");
			const ecs::EntityID cap = wearing("Cap");
			circumstances.sleeping = true;
			dress();
			circumstances = {};
			garmentOf(under).distance = 50.0F;
			garmentOf(cap).distance = 50.0F;
			EXPECT_EQ(ask().wearing, std::vector{cap});
			EXPECT_FLOAT_EQ(ask().outOfReachBy, 40.0F);
			garmentOf(under).distance = 10.0F;
			EXPECT_EQ(ask().wearing, (std::vector{under, cap}));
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
			colony({setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true), setOf(WhenAlways{}, everydayEntries())}
			);
			const ecs::EntityID coat = wearing("LongCoat");
			circumstances.sleeping = true;
			dress();
			EXPECT_FALSE(isOn(coat));
			circumstances.sleeping = false;
			dress();
			EXPECT_TRUE(isOn(coat)) << "going back on is no fetching for the weather";
		}

		TEST_F(OutfitResolverTest, SomeoneCalledAwayHalfwayGoesOnFromThere) {
			colony(
				{setOf(WhenDoing{kFelling}, {{.spot = kHead, .wear = any(garment("LoggingHat"))}}), setOf(WhenAlways{}, everydayEntries())}
			);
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
				 EXPECT_TRUE(own(kAna, set(0), {.spot = kBodyOver, .wear = std::move(wear)}));
				 return ask().at(kBodyOver).garment;
			};
			EXPECT_EQ(picked(WearNothing{}), kNobody);
			EXPECT_EQ(picked(anything()), jacket);
			EXPECT_EQ(picked(any(kind("coat"))), parka) << "a modded coat is a coat";
			EXPECT_EQ(picked(any(garment("LongCoat"))), cotton);
			EXPECT_EQ(picked(any(Choice{.kind = {}, .garment = "LongCoat", .material = "WoolCloth", .color = {}})), wool);
			EXPECT_EQ(picked(any(Choice{.kind = "coat", .garment = {}, .material = "WoolCloth", .color = {}})), wool)
				<< "any coat, in wool";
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
			EXPECT_EQ(
				answer.at(kHeadOver).reason,
				(Reason{.why = Why::OutOfReach, .set = set(0), .garment = hat, .distance = 101.0F, .howMany = 1})
			);
			garmentOf(hat).distance = 100.0F;
			EXPECT_EQ(ask().at(kHeadOver).garment, hat);

			garmentOf(hat).distance = std::numeric_limits<float>::quiet_NaN();
			EXPECT_EQ(ask().at(kHeadOver).reason.why, Why::OutOfReach) << "a distance nobody could work out";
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
			ASSERT_TRUE(own(kDex, set(0), {.spot = kBodyOver, .wear = WearThisOne{coat}}));
			EXPECT_EQ(
				ask().at(kBodyOver).reason,
				(Reason{.why = Why::SomeoneElses, .set = set(0), .garment = coat, .colonist = kDex, .howMany = 1})
			);
		}

		TEST_F(OutfitResolverTest, AskingForSomeoneElsesGarmentByNameTakesItFromNobody) {
			colony({setOf(WhenAlways{}, {{.spot = kBodyOver, .wear = any(kind("coat"))}})});
			const ecs::EntityID coat = wearing("LongCoat");
			EXPECT_FALSE(own(kDex, set(0), {.spot = kBodyOver, .wear = WearThisOne{coat}}));

			garmentOf(coat).owner = kNobody;
			ASSERT_TRUE(own(kDex, set(0), {.spot = kBodyOver, .wear = WearThisOne{coat}}));
			EXPECT_FALSE(ask().steps.empty()) << "nobody's, so it is kept for Dex";
			garmentOf(coat).owner = kAna;
			EXPECT_TRUE(ask().steps.empty()) << "hers, whatever Dex's version says";
		}

		TEST_F(OutfitResolverTest, ANightshirtGivesWayToTheTrousersEvenWithNoShirt) {
			colony({setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("nightshirt"))}}, true), setOf(WhenAlways{}, everydayEntries())}
			);
			const ecs::EntityID trousers = wearing("Trousers");
			lying("Nightshirt");
			circumstances.sleeping = true;
			dress();
			circumstances = {};
			EXPECT_EQ(dress().wearing, std::vector{trousers});
			EXPECT_TRUE(ask().steps.empty());
		}

		TEST_F(OutfitResolverTest, TheOrderGarmentsAreListedInDecidesNothing) {
			colony({setOf(WhenAlways{}, everydayEntries())});
			for (const char* name : {"Shirt", "Shirt", "Dress", "Trousers", "Trousers", "Boots", "Shoes", "Underclothes"}) {
				lying(name);
			}
			wearing("Cap");
			wearing("Breastplate");
			wearing("Backpack");
			circumstances.sleeping = true;
			const Answer listed = ask();
			EXPECT_EQ(listed.steps.at(0).takesOff.size(), 2U);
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
			ASSERT_TRUE(outfits->setEntry(
				set(1), {.spot = kBody, .wear = any(Choice{.kind = "shirt", .garment = {}, .material = "WoolCloth", .color = {}})}
			));

			ASSERT_EQ(ask().steps.size(), 1U);
			EXPECT_EQ(ask().steps[0].putOn, wool);
			EXPECT_EQ(ask().steps[0].takesOff, std::vector{cotton});
			EXPECT_EQ(ask().steps[0].letsGo, std::vector{cotton});
			EXPECT_TRUE(ask().steps[0].goesBackLater.empty());

			ASSERT_TRUE(own(kAna, set(0), {.spot = kBody, .wear = WearThisOne{cotton}}));
			EXPECT_TRUE(ask().steps[0].letsGo.empty());
			EXPECT_EQ(ask().steps[0].goesBackLater, std::vector{cotton});
		}

		TEST_F(OutfitResolverTest, AGarmentAnotherEntryHadLastAndStillAcceptsIsNotLetGo) {
			colony({
				setOf(WhenSleeping{}, {{.spot = kBody, .wear = any(kind("shirt"))}}),
				setOf(WhenAlways{}, {{.spot = kBody, .wear = any(kind("shirt"))}}),
			});
			const Entry wool{.spot = kBody, .wear = any(Choice{.kind = "shirt", .garment = {}, .material = "WoolCloth", .color = {}})};
			const ecs::EntityID cotton = wearing("Shirt");
			lying("Shirt", {.material = "WoolCloth"});
			dress();
			circumstances.sleeping = true;
			dress();
			circumstances = {};
			ASSERT_TRUE(outfits->setEntry(set(1), wool));
			ASSERT_EQ(ask().steps.size(), 1U);
			EXPECT_TRUE(ask().steps[0].letsGo.empty()) << "it is still what they sleep in";

			ASSERT_TRUE(outfits->setEntry(set(0), wool));
			EXPECT_EQ(ask().steps[0].letsGo, std::vector{cotton});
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

		// ─── Asking no more than needed ──────────────────────────────────────────────────────────────────────

		TEST_F(OutfitResolverTest, AnAnswerIsGoodUntilWhatItCameFromChangesOrSomethingMissingComesWithinReach) {
			colony({setOf(WhenDoing{kFelling}, {{.spot = kHandsOver, .wear = any(kind("gloves"))}}), setOf(WhenAlways{}, everydayEntries())}
			);
			std::vector<ecs::EntityID> on = {wearing("Shirt")};
			const auto				   now = [&] {
				return stampOf({.outfits = *outfits, .clothes = clothes, .colonist = kAna, .circumstances = circumstances, .wearing = on});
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

			const Answer awake = ask();
			ASSERT_TRUE(stillGood(awake, now(), 0.0F));
			circumstances.sleeping = true;
			EXPECT_FALSE(stillGood(awake, now(), 0.0F));
			circumstances.sleeping = false;
			on.clear();
			EXPECT_FALSE(stillGood(awake, now(), 0.0F));
		}

		/// A colony of a random outfit and clothes, and random things done to it.
		class RandomColonyTest : public OutfitResolverTest {
		  protected:
			size_t below(size_t count) { return static_cast<size_t>(rng() % count); }

			const std::string& anyName() {
				static const std::vector<std::string> names = {
					"Underclothes",
					"Shirt",
					"Dress",
					"Nightshirt",
					"Trousers",
					"Shoes",
					"Boots",
					"Cap",
					"LoggingHat",
					"LongCoat",
					"ModdedParka",
					"PaddedJacket",
					"WorkGloves",
					"Mittens",
					"Scarf",
					"WoolHat",
					"Breastplate",
					"Helmet",
					"Backpack"
				};
				return names[below(names.size())];
			}

			Entry anyEntry() {
				const auto				  worn = static_cast<WornWhen>(below(3));
				const assets::GarmentDef& def = defOf(anyName());
				const Spot				  spot = allSpots()[below(allSpots().size())];
				switch (below(4)) {
					case 0:
						return {.spot = spot, .wear = WearNothing{}};
					case 1:
						return {.spot = spot, .wear = anything(), .worn = worn};
					default:
						return {.spot = {.place = def.places.front(), .layer = def.layer}, .wear = any(kind(def.kind)), .worn = worn};
				}
			}

			void start() {
				garments.clear();
				dressing = {};
				states.clear();
				nextGarment = 1;
				std::vector<OutfitSet> sets;
				for (const Condition& condition :
					 std::vector<Condition>{WhenDoing{kFelling}, WhenDoing{kCold}, WhenSleeping{}, WhenAlways{}}) {
					std::vector<Entry> entries;
					for (size_t count = below(6); count > 0; --count) {
						entries.push_back(anyEntry());
					}
					sets.push_back(setOf(condition, std::move(entries), below(3) == 0));
				}
				colony(std::move(sets));
				for (int count = 0; count < 16; ++count) {
					const std::string&	name = anyName();
					const float			at = static_cast<float>(below(130));
					const ecs::EntityID id = lying(name, {.at = at, .owner = std::vector{kNobody, kAna, kDex}[below(3)]});
					const bool			fits =
						std::ranges::none_of(allSpots(), [&](const Spot& spot) { return covers(defOf(name), spot) && onAt(spot) > 0; });
					if (garmentOf(id).owner == kAna && fits) {
						garmentOf(id).wornBy = kAna;
						garmentOf(id).distance = 0.0F;
						states[id] = kNoSet;
					}
				}
			}

			// The table of docs/technical/outfits.md ("What a garment is to them"), kept here apart from Dressing: by garment,
			// kNoSet for theirs, or the set whose it is. On or off is what they wear.

			[[nodiscard]] const OutfitSet* setNow(SetId id) const {
				const auto found = std::ranges::find(sets, id, &OutfitSet::id);
				return found != sets.end() ? &*found : nullptr;
			}
			[[nodiscard]] bool applies(const OutfitSet& set) const { return holds(set.condition, circumstances); }

			[[nodiscard]] static bool accepts(const Entry& entry, const Garment& garment) {
				const auto* exact = std::get_if<WearThisOne>(&entry.wear);
				const auto* anyOf = std::get_if<WearAnyOf>(&entry.wear);
				return covers(*garment.def, entry.spot) &&
					   (exact != nullptr ? exact->garment == garment.id
										 : anyOf != nullptr && std::ranges::any_of(anyOf->choices, [&](const Choice& choice) {
											   return choice.kind.empty() || choice.kind == garment.def->kind;
										   }));
			}

			/// Whether a set's garment is wanted, once the spots it covers have nothing else.
			[[nodiscard]] bool isWanted(const Garment& garment) const {
				const OutfitSet* behind = setNow(states.at(garment.id));
				return (behind != nullptr && applies(*behind)) || std::ranges::any_of(sets, [&](const OutfitSet& set) {
						   return applies(set) && std::ranges::any_of(set.entries, [&](const Entry& entry) {
									  const bool asks =
										  entry.worn != WornWhen::AsNeeded && !std::holds_alternative<WearNothing>(entry.wear);
									  return accepts(entry, garment) || (asks && covers(*garment.def, entry.spot));
								  });
					   });
			}

			/// The sets as they are now, and what losing one or having one that always applies makes theirs.
			void setsChange() {
				sets = outfits->setsFor(kAna);
				for (auto& [id, state] : states) {
					const OutfitSet* behind = setNow(state);
					if ((behind == nullptr && isOn(id)) || (behind != nullptr && std::holds_alternative<WhenAlways>(behind->condition))) {
						state = kNoSet;
					}
				}
			}

			/// His, or nobody's and named by his version of the outfit.
			[[nodiscard]] bool isForDex(const Garment& garment) const {
				return garment.owner == kDex || (garment.owner == kNobody && outfits->keptFor(garment.id) == kDex);
			}

			/// Takes a step, checking and following the table.
			void takeByTable(const Step& step) {
				if (step.putOn != kNobody) {
					const auto known = states.find(step.putOn);
					if (step.set == kNoSet) {
						ASSERT_NE(known, states.end()) << "nothing to them, and no entry asks for it";
						ASSERT_TRUE(known->second == kNoSet || isWanted(garmentOf(step.putOn))) << "a set's, and nothing wants it";
					} else if (known == states.end() || known->second != kNoSet) {
						states[step.putOn] = step.set;
					}
				}
				for (const ecs::EntityID off : step.takesOff) {
					if (isForDex(garmentOf(off))) {
						states.erase(off);
					}
				}
				for (const ecs::EntityID gone : step.letsGo) {
					states.erase(gone);
				}
				take(step);
			}

			/// Whether Dressing says of the garment what the table does. One a set put on is nothing to them once it is off and
			/// nothing wants it.
			void checkRecord(const Garment& garment) {
				const auto known = states.find(garment.id);
				const auto record = std::ranges::find(dressing.records, garment.id, &Dressing::Record::garment);
				const bool on = garment.wornBy == kAna;
				const bool recorded = record != dressing.records.end();
				if (known != states.end() && known->second != kNoSet && !on && !recorded) {
					const OutfitSet* behind = setNow(known->second);
					ASSERT_FALSE(behind != nullptr && applies(*behind)) << garment.defName << " is still its set's";
					states.erase(known);
					return;
				}
				ASSERT_EQ(recorded, known != states.end() && !(on && known->second == kNoSet)) << garment.defName << (on ? " on" : " off")
																							   << (known == states.end()	 ? ""
																								   : known->second == kNoSet ? ", theirs"
																															 : ", a set's");
				ASSERT_TRUE(!recorded || record->set == known->second) << garment.defName;
			}

			/// Why something of theirs that is off is rightly off, once they are dressed.
			[[nodiscard]] bool mayBeOff(const Garment& garment, const Answer& answer) const {
				float farthest = choosing.farthest;
				for (const Spot& spot : allSpots()) {
					if (!covers(*garment.def, spot)) {
						continue;
					}
					const SpotAnswer& there = answer.at(spot);
					if (there.garment != kNobody || there.reason.why == Why::AskedBare || there.reason.why == Why::Asleep ||
						there.reason.why == Why::LeftOut) {
						return true;
					}
					const auto top = std::ranges::find(answer.entries, spot, &EntryAnswer::spot);
					if (top != answer.entries.end() && setNow(top->set)->entryFor(spot)->worn == WornWhen::IfToHand) {
						farthest = choosing.toHand;
					}
				}
				return garment.distance > farthest || isForDex(garment);
			}

			std::map<ecs::EntityID, SetId> states;
			std::vector<OutfitSet>		   sets;

			/// The player, or the colony's day, changes one thing.
			void somethingHappens() {
				const std::vector<Outfit>& list = outfits->outfits();
				const Outfit&			   outfit = list[below(list.size())];
				Garment&				   one = garments[below(garments.size())];
				switch (below(10)) {
					case 0:
						outfits->follow(kAna, outfit.id);
						break;
					case 1:
						outfits->remove(outfit.id);
						break;
					case 2:
						outfits->add("Outfit " + std::to_string(clothes), outfit.id);
						break;
					case 3:
					case 4:
						if (!outfit.sets.empty()) {
							const Spot spot{.place = one.def->places.front(), .layer = one.def->layer};
							own(below(2) == 0 ? kAna : kDex,
								outfit.sets[below(outfit.sets.size())].id,
								{.spot = spot, .wear = WearThisOne{one.id}});
						}
						break;
					case 5:
						if (!outfit.sets.empty()) {
							outfits->setEntry(outfit.sets[below(outfit.sets.size())].id, anyEntry());
						}
						break;
					case 6:
						if (outfit.sets.size() > 1) {
							outfits->removeSet(outfit.sets[below(outfit.sets.size())].id);
						}
						break;
					case 7:
						if (garments.size() > 1) {
							const ecs::EntityID gone = one.id;
							outfits->garmentGone(gone);
							forget(dressing, gone);
							states.erase(gone);
							std::erase_if(garments, [&](const Garment& garment) { return garment.id == gone; });
						}
						break;
					case 8:
						one.owner = std::vector{kNobody, kAna, kDex}[below(3)];
						if (one.owner != kNobody) {
							outfits->garmentOwned(one.id, one.owner);
						}
						if (one.owner == kDex) {
							forget(dressing, one.id);
							states.erase(one.id);
						}
						break;
					default:
						if (one.wornBy == kNobody) {
							one.distance = static_cast<float>(below(130));
						}
						break;
				}
				++clothes;
				circumstances = {.activityRows = {}, .sleeping = below(3) == 0};
				for (const std::string& row : {kFelling, kCold}) {
					if (below(2) == 0) {
						circumstances.activityRows.push_back(row);
					}
				}
			}

			[[nodiscard]] std::ptrdiff_t onAt(const Spot& spot) const {
				return std::ranges::count_if(garments, [&](const Garment& garment) {
					return garment.wornBy == kAna && covers(*garment.def, spot);
				});
			}

			/// Whether an entry that applies, and isn't only as needed, went without for `spot`, with nothing to say it is
			/// to be bare.
			[[nodiscard]] bool goesWithout(const Answer& answer, const std::vector<OutfitSet>& sets, const Spot& spot) const {
				return answer.at(spot).garment == kNobody && std::ranges::any_of(answer.entries, [&](const EntryAnswer& entry) {
						   const Why why = entry.reason.why;
						   return entry.spot == spot && (why == Why::NoneInColony || why == Why::OutOfReach || why == Why::SomeoneElses) &&
								  std::ranges::find(sets, entry.set, &OutfitSet::id)->entryFor(spot)->worn != WornWhen::AsNeeded;
					   });
			}

			/// Whether some spot the garment covers is to be bare.
			[[nodiscard]] static bool isToBeBare(const Answer& answer, const Garment& garment) {
				return std::ranges::any_of(answer.spots, [&](const SpotAnswer& spot) {
					return covers(*garment.def, spot.spot) && (spot.reason.why == Why::AskedBare || spot.reason.why == Why::Asleep);
				});
			}

			std::mt19937 rng{1602};
		};

		// Whatever the outfit and the clothes, and wherever the last change of clothes was broken off: nobody wears two that
		// clash or another's, nothing comes off for nothing where that leaves bare what a set wants dressed, every garment
		// goes by the table, and doing what the answer says leaves nothing more to do.
		TEST_F(RandomColonyTest, EveryGarmentGoesByTheTableAndDoingWhatTheAnswerSaysLeavesNothingToDo) {
			for (int round = 0; round < 1500; ++round) {
				start();
				for (int change = 0; change < 12; ++change) {
					SCOPED_TRACE("round " + std::to_string(round) + " change " + std::to_string(change));
					somethingHappens();
					setsChange();
					const Answer answer = ask();
					for (const Step& step : answer.steps) {
						for (const ecs::EntityID off : step.takesOff) {
							const Garment& garment = garmentOf(off);
							for (const Spot& spot : allSpots()) {
								ASSERT_FALSE(
									step.putOn == kNobody && garment.owner == kAna && covers(*garment.def, spot) &&
									!isToBeBare(answer, garment) && goesWithout(answer, sets, spot)
								) << garment.defName;
							}
						}
					}
					settle(dressing, answer);
					const bool brokenOff = below(3) == 0;
					for (const Step& step :
						 answer.steps | std::views::take(brokenOff ? below(answer.steps.size() + 1) : answer.steps.size())) {
						takeByTable(step);
						if (HasFatalFailure()) {
							return;
						}
					}
					if (brokenOff) {
						for (const Garment& garment : garments) {
							ASSERT_NO_FATAL_FAILURE(checkRecord(garment));
						}
						continue;
					}
					for (const Spot& spot : allSpots()) {
						ASSERT_LE(onAt(spot), 1);
						ASSERT_EQ(onAt(spot) == 1, answer.at(spot).garment != kNobody);
					}
					for (const Garment& garment : garments) {
						ASSERT_NO_FATAL_FAILURE(checkRecord(garment));
						const bool on = garment.wornBy == kAna;
						ASSERT_EQ(on, contains(answer.wearing, garment.id));
						ASSERT_FALSE(on && garment.owner == kDex);
						const auto known = states.find(garment.id);
						if (known == states.end()) {
							ASSERT_FALSE(on);
						} else if (known->second == kNoSet) {
							ASSERT_TRUE(on || mayBeOff(garment, answer)) << garment.defName << " was theirs, and nothing keeps it off";
						} else {
							ASSERT_TRUE(!on || isWanted(garment)) << garment.defName << " was a set's, and nothing wants it";
						}
					}
					ASSERT_TRUE(ask().steps.empty());
				}
			}
		}

	} // namespace

} // namespace outfits
