// Ticking the tree of types (slots.md, "The tree of types").

#include "TypeTicks.h"

#include <gtest/gtest.h>

using namespace outfits;

namespace {

	const TypePath kAll{};
	const TypePath kCoats{.branches = {"Coats"}, .garment = {}};
	const TypePath kBulletproof{.branches = {"Coats", "Bulletproof Coats"}, .garment = {}};
	const TypePath kRed{.branches = {"Coats", "Bulletproof Coats"}, .garment = "RedBulletproofCoat"};
	const TypePath kLongCoat{.branches = {"Coats"}, .garment = "LongCoat"};
	const TypePath kJacket{.branches = {"Jackets"}, .garment = "PaddedJacket"};

	bool ticked(const TypeTicks& ticks, const TypePath& garment) {
		return ticks.includes(garment.branches, garment.garment);
	}

	TEST(TypeTicks, ABranchTicksEverythingUnderItNowAndLater) {
		TypeTicks ticks;
		EXPECT_TRUE(ticks.noneTicked());
		ticks.set(kCoats, true);
		EXPECT_TRUE(ticked(ticks, kLongCoat));
		EXPECT_TRUE(ticked(ticks, kRed));
		EXPECT_TRUE(ticks.includes(std::vector<std::string>{"Coats", "Parkas"}, "AddedByAMod"));
		EXPECT_FALSE(ticked(ticks, kJacket));
		EXPECT_EQ(ticks.stateOf(kCoats), TickState::Ticked);
		EXPECT_EQ(ticks.stateOf(kAll), TickState::Mixed);
	}

	TEST(TypeTicks, SomeUnderATickedBranchAreUnticked) {
		TypeTicks ticks;
		ticks.set(kAll, true);
		ticks.set(kBulletproof, false);
		ticks.set(kRed, true);
		EXPECT_TRUE(ticked(ticks, kLongCoat));
		EXPECT_TRUE(ticked(ticks, kRed));
		EXPECT_FALSE(ticks.includes(kBulletproof.branches, "GreyBulletproofCoat"));
		EXPECT_EQ(ticks.stateOf(kBulletproof), TickState::Mixed);
		EXPECT_EQ(ticks.stateOf(kLongCoat), TickState::Ticked);

		ticks.set(kCoats, false);
		EXPECT_FALSE(ticked(ticks, kRed)) << "setting a branch again sets everything under it";
		EXPECT_EQ(ticks.stateOf(kCoats), TickState::Unticked);
		ticks.set(kAll, false);
		EXPECT_TRUE(ticks.noneTicked());
	}

	TEST(TypeTicks, NothingIsABoxOfItsOwn) {
		TypeTicks ticks;
		ticks.setNothing(true);
		EXPECT_FALSE(ticks.noneTicked());
		EXPECT_FALSE(ticked(ticks, kLongCoat));
		ticks.set(kAll, false);
		EXPECT_TRUE(ticks.nothing()) << "it isn't one of the types";
	}

	TEST(TypeTicks, ASlotTakenOffAutoStartsWithAllTickedAndNothingTooUnlessItIsKeptCovered) {
		using assets::ClothingSlot;
		for (const ClothingSlot slot : {ClothingSlot::Outerwear, ClothingSlot::Midlayer, ClothingSlot::Head, ClothingSlot::Belt}) {
			EXPECT_TRUE(TypeTicks::startOf(slot).nothing());
			EXPECT_EQ(TypeTicks::startOf(slot).stateOf(kAll), TickState::Ticked);
		}
		for (const ClothingSlot slot : {ClothingSlot::Underwear, ClothingSlot::Tops, ClothingSlot::Bottoms, ClothingSlot::Footwear}) {
			EXPECT_FALSE(TypeTicks::startOf(slot).nothing());
			EXPECT_EQ(TypeTicks::startOf(slot).stateOf(kAll), TickState::Ticked);
		}
	}

} // namespace
