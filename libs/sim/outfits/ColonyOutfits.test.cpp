// Which outfits there are, who follows which, and what each has changed (docs/technical/outfits.md).

#include "ColonyOutfits.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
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

		bool own(ColonyOutfits& outfits, ecs::EntityID colonist, SetId set, Entry entry, ecs::EntityID owner = ecs::kInvalidEntity) {
			return outfits.setOwn(colonist, {.set = set, .says = std::move(entry)}, owner);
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
			ASSERT_TRUE(own(outfits, kAna, set, asking(kBodyOver, "jacket")));
			ASSERT_TRUE(outfits.setEntry(set, asking(kFeet, "boots")));
			EXPECT_EQ(*outfits.setsFor(kAna).front().entryFor(kBodyOver), asking(kBodyOver, "jacket"));
			EXPECT_EQ(*outfits.setsFor(kAna).front().entryFor(kFeet), asking(kFeet, "boots"));
			EXPECT_EQ(*outfits.setsFor(kDex).front().entryFor(kBodyOver), asking(kBodyOver, "coat"));

			ASSERT_TRUE(outfits.setOwn(kAna, {.set = set, .says = kBodyOver}, ecs::kInvalidEntity));
			EXPECT_EQ(outfits.setsFor(kAna).front().entryFor(kBodyOver), nullptr) << "leave it as it is";
			EXPECT_EQ(outfits.ownChanges(kAna).size(), 1U);

			ASSERT_TRUE(own(outfits, kAna, set, asking(kBodyOver, "coat")));
			EXPECT_TRUE(outfits.ownChanges(kAna).empty()) << "what the outfit says is no change";
		}

		TEST(ColonyOutfitsTest, OwnChangesWaitWhileAnotherOutfitIsFollowedAndGoWithTheirSet) {
			ColonyOutfits  outfits = everyday();
			const OutfitId first = outfits.outfits().front().id;
			const SetId	   set = outfits.outfits().front().sets.front().id;
			const auto	   second = outfits.add("Woodcutters", first);
			ASSERT_TRUE(own(outfits, kAna, set, asking(kFeet, "boots")));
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
			ASSERT_TRUE(own(outfits, kDex, set, exact));
			EXPECT_EQ(outfits.keptFor(kCoat), kDex);
			EXPECT_FALSE(own(outfits, kAna, set, exact));
			outfits.forget(kDex);
			EXPECT_TRUE(own(outfits, kAna, set, exact));
		}

		TEST(ColonyOutfitsTest, OneExactGarmentHasOneHolderWhateverOutfitTheyFollow) {
			const Entry exact{.spot = kBodyOver, .wear = WearThisOne{kCoat}};
			for (const bool deleted : {false, true}) {
				ColonyOutfits  outfits = everyday();
				const OutfitId first = outfits.outfits().front().id;
				const OutfitId second = outfits.add("Woodcutters", first).value();
				const SetId	   firstSet = outfits.find(first)->sets.front().id;
				ASSERT_TRUE(own(outfits, kAna, firstSet, exact));
				ASSERT_TRUE(outfits.follow(kAna, second));
				EXPECT_TRUE(own(outfits, kDex, firstSet, exact)) << "hers isn't in use, so it gives way";
				ASSERT_TRUE(deleted ? outfits.remove(second) : outfits.follow(kAna, first));
				EXPECT_EQ(*outfits.setsFor(kAna).front().entryFor(kBodyOver), asking(kBodyOver, "coat"));
				EXPECT_EQ(*outfits.setsFor(kDex).front().entryFor(kBodyOver), exact);
			}

			ColonyOutfits  outfits = everyday();
			const OutfitId first = outfits.outfits().front().id;
			const OutfitId second = outfits.add("Woodcutters", first).value();
			ASSERT_TRUE(own(outfits, kDex, outfits.find(first)->sets.front().id, exact));
			EXPECT_FALSE(own(outfits, kAna, outfits.find(second)->sets.front().id, exact)) << "in an outfit she doesn't follow, too";

			const Entry jacket{.spot = kBodyOver, .wear = WearThisOne{kCoat + 1}};
			ASSERT_TRUE(own(outfits, kAna, outfits.find(second)->sets.front().id, jacket));
			ASSERT_TRUE(own(outfits, kDex, outfits.find(first)->sets.front().id, jacket));
			ASSERT_TRUE(outfits.follow(kAna, second));
			EXPECT_TRUE(outfits.ownChanges(kAna).empty());
			EXPECT_EQ(outfits.keptFor(kCoat + 1), kDex);
		}

		TEST(ColonyOutfitsTest, WhatAskedForAGarmentThatIsGoneIsTheOutfitsAgain) {
			ColonyOutfits  outfits = everyday();
			const OutfitId first = outfits.outfits().front().id;
			const OutfitId second = outfits.add("Woodcutters", first).value();
			const SetId	   set = outfits.find(first)->sets.front().id;
			ASSERT_TRUE(own(outfits, kAna, set, {.spot = kBodyOver, .wear = WearThisOne{kCoat}}));
			ASSERT_TRUE(own(outfits, kAna, set, asking(kFeet, "boots")));
			EXPECT_FALSE(outfits.garmentGone(kCoat + 1));
			ASSERT_TRUE(outfits.follow(kAna, second));
			EXPECT_TRUE(outfits.garmentGone(kCoat)) << "one waiting in an outfit she doesn't follow, too";
			ASSERT_TRUE(outfits.follow(kAna, first));
			EXPECT_EQ(*outfits.setsFor(kAna).front().entryFor(kBodyOver), asking(kBodyOver, "coat"));
			EXPECT_EQ(outfits.ownChanges(kAna).size(), 1U) << "the boots are still her own change";
		}

		TEST(ColonyOutfitsTest, TheOwnersWordWins) {
			const Entry	  exact{.spot = kBodyOver, .wear = WearThisOne{kCoat}};
			ColonyOutfits outfits = everyday();
			const SetId	  set = outfits.outfits().front().sets.front().id;
			EXPECT_FALSE(own(outfits, kAna, set, exact, kDex)) << "it's Dex's";
			ASSERT_TRUE(own(outfits, kAna, set, exact)) << "nobody's yet";
			EXPECT_FALSE(own(outfits, kDex, set, exact)) << "nor his more than hers";
			EXPECT_TRUE(outfits.garmentOwned(kCoat, kDex));
			EXPECT_TRUE(outfits.ownChanges(kAna).empty());
			ASSERT_TRUE(own(outfits, kDex, set, exact, kDex));
			EXPECT_FALSE(outfits.garmentOwned(kCoat, kDex)) << "his own change stays";
			EXPECT_EQ(outfits.keptFor(kCoat), kDex);
		}

		TEST(ColonyOutfitsTest, ASpotThatCantBeAndANameThatIsTakenAreRefused) {
			ColonyOutfits  outfits = everyday();
			const OutfitId first = outfits.outfits().front().id;
			const SetId	   set = outfits.outfits().front().sets.front().id;
			constexpr Spot layeredBack{.place = assets::GarmentPlace::Back, .layer = assets::GarmentLayer::Over};
			constexpr Spot bareBody{.place = assets::GarmentPlace::Body, .layer = std::nullopt};
			for (const Spot& spot : {layeredBack, bareBody}) {
				EXPECT_FALSE(outfits.setEntry(set, asking(spot, "coat")));
				EXPECT_FALSE(own(outfits, kAna, set, asking(spot, "coat")));
				EXPECT_FALSE(outfits.setOwn(kAna, {.set = set, .says = spot}, ecs::kInvalidEntity));
			}

			const OutfitId second = outfits.add("Woodcutters", first).value();
			EXPECT_FALSE(outfits.add("", first).has_value());
			EXPECT_FALSE(outfits.add("Woodcutters", first).has_value());
			EXPECT_FALSE(outfits.rename(second, ""));
			EXPECT_FALSE(outfits.rename(second, "Everyday"));
			EXPECT_TRUE(outfits.rename(second, "Woodcutters")) << "its own name is no other's";
			EXPECT_EQ(outfits.outfits().size(), 2U);
		}

		TEST(ColonyOutfitsTest, TheOrderOfChoicesIsNoChange) {
			const Choice  coat{.kind = "coat", .garment = {}, .material = {}, .color = {}};
			const Choice  jacket{.kind = "jacket", .garment = {}, .material = {}, .color = {}};
			ColonyOutfits outfits = everyday();
			const SetId	  set = outfits.outfits().front().sets.front().id;
			ASSERT_TRUE(outfits.setEntry(set, {.spot = kBodyOver, .wear = WearAnyOf{{coat, jacket}}}));
			ASSERT_TRUE(own(outfits, kAna, set, {.spot = kBodyOver, .wear = WearAnyOf{{jacket, coat}}}));
			EXPECT_TRUE(outfits.ownChanges(kAna).empty());
			ASSERT_TRUE(own(outfits, kAna, set, {.spot = kBodyOver, .wear = WearAnyOf{{jacket, jacket}}}));
			EXPECT_EQ(outfits.ownChanges(kAna).size(), 1U);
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

		TEST(ColonyOutfitsTest, TheRevisionGoesUpWithEveryChangeAndWithNoRefusal) {
			// Two outfits of one set each, Ana on the first with a coat and boots of her own there.
			const auto made = [] {
				ColonyOutfits outfits = everyday();
				outfits.add("Woodcutters", 1);
				own(outfits, kAna, 1, {.spot = kBodyOver, .wear = WearThisOne{kCoat}});
				own(outfits, kAna, 1, asking(kFeet, "boots"));
				outfits.addSet(1, WhenSleeping{});
				return outfits;
			};
			struct Edit {
				const char*							name;
				std::function<bool(ColonyOutfits&)> change;
				std::function<bool(ColonyOutfits&)> refusal;
			};
			using Colony = ColonyOutfits;
			for (const Edit& edit : std::vector<Edit>{
					 {"add",
					  [](Colony& colony) { return colony.add("Miners", 1).has_value(); },
					  [](Colony& colony) {
						  return colony.add("Miners", 9).has_value();
					  }},
					 {"rename",
					  [](Colony& colony) { return colony.rename(1, "Miners"); },
					  [](Colony& colony) {
						  return colony.rename(9, "Miners");
					  }},
					 {"remove",
					  [](Colony& colony) { return colony.remove(2); },
					  [](Colony& colony) {
						  return colony.remove(9);
					  }},
					 {"addSet",
					  [](Colony& colony) { return colony.addSet(1, WhenAlways{}).has_value(); },
					  [](Colony& colony) {
						  return colony.addSet(9, WhenAlways{}).has_value();
					  }},
					 {"removeSet",
					  [](Colony& colony) { return colony.removeSet(1); },
					  [](Colony& colony) {
						  return colony.removeSet(9);
					  }},
					 {"moveSet",
					  [](Colony& colony) { return colony.moveSet(1, 0); },
					  [](Colony& colony) {
						  return colony.moveSet(1, 9);
					  }},
					 {"setCondition",
					  [](Colony& colony) { return colony.setCondition(1, WhenSleeping{}); },
					  [](Colony& colony) {
						  return colony.setCondition(9, WhenSleeping{});
					  }},
					 {"setOnly",
					  [](Colony& colony) { return colony.setOnly(1, true); },
					  [](Colony& colony) {
						  return colony.setOnly(9, true);
					  }},
					 {"setEntry",
					  [](Colony& colony) { return colony.setEntry(1, asking(kFeet, "shoes")); },
					  [](Colony& colony) {
						  return colony.setEntry(9, asking(kFeet, "shoes"));
					  }},
					 {"clearEntry",
					  [](Colony& colony) { return colony.clearEntry(1, kBodyOver); },
					  [](Colony& colony) {
						  return colony.clearEntry(9, kBodyOver);
					  }},
					 {"follow",
					  [](Colony& colony) { return colony.follow(kAna, 2); },
					  [](Colony& colony) {
						  return colony.follow(kAna, 9);
					  }},
					 {"setOwn",
					  [](Colony& colony) { return own(colony, kDex, 1, asking(kFeet, "boots")); },
					  [](Colony& colony) {
						  return own(colony, kDex, 1, {.spot = kBodyOver, .wear = WearThisOne{kCoat}});
					  }},
					 {"undoOwn",
					  [](Colony& colony) { return colony.undoOwn(kAna, 1, kFeet); },
					  [](Colony& colony) {
						  return colony.undoOwn(kDex, 1, kFeet);
					  }},
					 {"undoOwn, all of it",
					  [](Colony& colony) {
						  colony.undoOwn(kAna);
						  return true;
					  },
					  [](Colony& colony) {
						  colony.undoOwn(kDex);
						  return false;
					  }},
					 {"garmentOwned",
					  [](Colony& colony) { return colony.garmentOwned(kCoat, kDex); },
					  [](Colony& colony) {
						  return colony.garmentOwned(kCoat, kAna);
					  }},
					 {"garmentGone",
					  [](Colony& colony) { return colony.garmentGone(kCoat); },
					  [](Colony& colony) {
						  return colony.garmentGone(kCoat + 1);
					  }},
					 {"forget",
					  [](Colony& colony) {
						  colony.forget(kAna);
						  return true;
					  },
					  [](Colony& colony) {
						  colony.forget(kDex);
						  return false;
					  }},
				 }) {
				ColonyOutfits  outfits = made();
				const uint64_t before = outfits.revision();
				EXPECT_FALSE(edit.refusal(outfits)) << edit.name;
				EXPECT_EQ(outfits.revision(), before) << edit.name;
				EXPECT_TRUE(edit.change(outfits)) << edit.name;
				EXPECT_GT(outfits.revision(), before) << edit.name;
			}
		}

	} // namespace

} // namespace outfits
