// Which outfits there are, who follows which, and what each has changed (docs/technical/outfits.md).

#include "ColonyOutfits.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

namespace outfits {

	namespace {

		constexpr ecs::EntityID kAna = 101;
		constexpr ecs::EntityID kDex = 102;
		constexpr ecs::EntityID kCoat = 7;
		constexpr Spot			kBodyOver{.place = assets::GarmentPlace::Body, .layer = assets::GarmentLayer::Over};
		constexpr Spot			kFeet{.place = assets::GarmentPlace::Feet, .layer = assets::GarmentLayer::Clothes};

		Entry asking(const Spot& spot, const std::string& kind) {
			return {.spot = spot, .wear = WearAnyOf{.choices = {Choice{.kind = kind, .garment = {}, .material = {}, .color = {}}}}};
		}

		ColonyOutfits everyday() {
			OutfitSet always;
			always.put(asking(kBodyOver, "coat"));
			return ColonyOutfits({Outfit{.id = 0, .name = "Everyday", .sets = {always}}});
		}

		TEST(ColonyOutfitsTest, EveryoneFollowsTheFirstOutfitUntilToldOtherwise) {
			ColonyOutfits  outfits = everyday();
			const OutfitId first = outfits.outfits().front().id;
			const auto	   second = outfits.add("Woodcutters", first);
			ASSERT_TRUE(second.has_value());
			EXPECT_NE(outfits.find(*second)->sets.front().id, outfits.find(first)->sets.front().id) << "a set of its own, not the other's";
			ASSERT_TRUE(outfits.follow(kDex, *second));
			EXPECT_EQ(outfits.followedBy(kAna).id, first);
			EXPECT_EQ(outfits.followedBy(kDex).id, *second);

			ASSERT_TRUE(outfits.remove(*second));
			EXPECT_EQ(outfits.followedBy(kDex).id, first);
			EXPECT_FALSE(outfits.remove(first)) << "the last outfit stays";
		}

		TEST(ColonyOutfitsTest, AnOwnChangeIsForOneColonistAndTheRestOfTheOutfitStillFollows) {
			ColonyOutfits outfits = everyday();
			const SetId	  set = outfits.outfits().front().sets.front().id;
			ASSERT_TRUE(outfits.setOwn(kAna, {.set = set, .spot = kBodyOver, .entry = asking(kBodyOver, "jacket")}));
			ASSERT_TRUE(outfits.setEntry(set, asking(kFeet, "boots")));
			EXPECT_EQ(*outfits.setsFor(kAna).front().entryFor(kBodyOver), asking(kBodyOver, "jacket"));
			EXPECT_EQ(*outfits.setsFor(kAna).front().entryFor(kFeet), asking(kFeet, "boots"));
			EXPECT_EQ(*outfits.setsFor(kDex).front().entryFor(kBodyOver), asking(kBodyOver, "coat"));

			ASSERT_TRUE(outfits.setOwn(kAna, {.set = set, .spot = kBodyOver, .entry = std::nullopt}));
			EXPECT_EQ(outfits.setsFor(kAna).front().entryFor(kBodyOver), nullptr) << "leave it as it is";
			EXPECT_EQ(outfits.ownChanges(kAna).size(), 1U);

			ASSERT_TRUE(outfits.setOwn(kAna, {.set = set, .spot = kBodyOver, .entry = asking(kBodyOver, "coat")}));
			EXPECT_TRUE(outfits.ownChanges(kAna).empty()) << "what the outfit says is no change";
		}

		TEST(ColonyOutfitsTest, OwnChangesWaitWhileAnotherOutfitIsFollowedAndGoWithTheirSet) {
			ColonyOutfits  outfits = everyday();
			const OutfitId first = outfits.outfits().front().id;
			const SetId	   set = outfits.outfits().front().sets.front().id;
			const auto	   second = outfits.add("Woodcutters", first);
			ASSERT_TRUE(outfits.setOwn(kAna, {.set = set, .spot = kFeet, .entry = asking(kFeet, "boots")}));
			ASSERT_TRUE(outfits.follow(kAna, *second));
			EXPECT_TRUE(outfits.ownChanges(kAna).empty());
			ASSERT_TRUE(outfits.follow(kAna, first));
			EXPECT_EQ(outfits.ownChanges(kAna).size(), 1U);
			ASSERT_TRUE(outfits.removeSet(set));
			EXPECT_TRUE(outfits.ownChanges(kAna).empty());
		}

		TEST(ColonyOutfitsTest, OneExactGarmentIsOneColonistsOwnAndNeverTheOutfits) {
			ColonyOutfits outfits = everyday();
			const SetId	  set = outfits.outfits().front().sets.front().id;
			const Entry	  exact{.spot = kBodyOver, .wear = WearThisOne{kCoat}};
			EXPECT_FALSE(outfits.setEntry(set, exact));
			ASSERT_TRUE(outfits.setOwn(kDex, {.set = set, .spot = kBodyOver, .entry = exact}));
			EXPECT_EQ(outfits.keptFor(kCoat), kDex);
			EXPECT_FALSE(outfits.setOwn(kAna, {.set = set, .spot = kBodyOver, .entry = exact}));
			outfits.forget(kDex);
			EXPECT_TRUE(outfits.setOwn(kAna, {.set = set, .spot = kBodyOver, .entry = exact}));
		}

		TEST(ColonyOutfitsTest, SetsAreAddedAtTheTopAndMoved) {
			ColonyOutfits  outfits = everyday();
			const OutfitId first = outfits.outfits().front().id;
			const SetId	   always = outfits.outfits().front().sets.front().id;
			const SetId	   sleep = outfits.addSet(first, WhenSleeping{}).value();
			const SetId	   felling = outfits.addSet(first, WhenDoing{"fell_trees"}).value();
			const auto	   order = [&] {
				std::vector<SetId> ids;
				for (const OutfitSet& set : outfits.outfits().front().sets) {
					ids.push_back(set.id);
				}
				return ids;
			};
			EXPECT_EQ(order(), (std::vector{felling, sleep, always}));
			ASSERT_TRUE(outfits.moveSet(felling, 2));
			EXPECT_EQ(order(), (std::vector{sleep, always, felling}));
			ASSERT_TRUE(outfits.moveSet(felling, 1));
			EXPECT_EQ(order(), (std::vector{sleep, felling, always}));
			EXPECT_FALSE(outfits.moveSet(felling, 3));
		}

		TEST(ColonyOutfitsTest, TheRevisionGoesUpWithAChangeAndNotWithARefusal) {
			ColonyOutfits  outfits = everyday();
			const uint64_t before = outfits.revision();
			EXPECT_FALSE(outfits.setOnly(999, true));
			EXPECT_FALSE(outfits.follow(kAna, 999));
			EXPECT_EQ(outfits.revision(), before);
			EXPECT_TRUE(outfits.setOnly(outfits.outfits().front().sets.front().id, true));
			EXPECT_GT(outfits.revision(), before);
		}

	} // namespace

} // namespace outfits
