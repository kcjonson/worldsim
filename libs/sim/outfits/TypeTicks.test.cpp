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

	/// All of them, as assets::garmentTypes gives them.
	const assets::GarmentType kTypes = [] {
		const auto garment = [](const char* name) { return assets::GarmentType{.name = name, .garment = name, .children = {}}; };
		return assets::GarmentType{
			.name = "All outerwear",
			.garment = {},
			.children = {
				{.name = "Coats",
				 .garment = {},
				 .children = {{.name = "Bulletproof Coats", .garment = {}, .children = {garment("GreyBulletproofCoat"), garment("RedBulletproofCoat")}}, garment("LongCoat")}},
				{.name = "Jackets", .garment = {}, .children = {garment("PaddedJacket")}},
			}
		};
	}();

	bool ticked(const TypeTicks& ticks, const TypePath& garment) {
		return ticks.includes(garment.branches, garment.garment);
	}

	TEST(TypeTicks, ABranchTicksEverythingUnderItNowAndLater) {
		TypeTicks ticks;
		EXPECT_TRUE(ticks.noneTicked());
		ticks.set(kCoats, true, kTypes);
		EXPECT_TRUE(ticked(ticks, kLongCoat));
		EXPECT_TRUE(ticked(ticks, kRed));
		EXPECT_TRUE(ticks.includes(std::vector<std::string>{"Coats", "Parkas"}, "AddedByAMod"));
		EXPECT_FALSE(ticked(ticks, kJacket));
		EXPECT_EQ(ticks.stateOf(kCoats), TickState::Ticked);
		EXPECT_EQ(ticks.stateOf(kAll), TickState::Mixed);
	}

	TEST(TypeTicks, SomeUnderATickedBranchAreUnticked) {
		TypeTicks ticks;
		ticks.set(kAll, true, kTypes);
		ticks.set(kBulletproof, false, kTypes);
		ticks.set(kRed, true, kTypes);
		EXPECT_TRUE(ticked(ticks, kLongCoat));
		EXPECT_TRUE(ticked(ticks, kRed));
		EXPECT_FALSE(ticks.includes(kBulletproof.branches, "GreyBulletproofCoat"));
		EXPECT_EQ(ticks.stateOf(kBulletproof), TickState::Mixed);
		EXPECT_EQ(ticks.stateOf(kLongCoat), TickState::Ticked);

		ticks.set(kCoats, false, kTypes);
		EXPECT_FALSE(ticked(ticks, kRed)) << "setting a branch again sets everything under it";
		EXPECT_EQ(ticks.stateOf(kCoats), TickState::Unticked);
		ticks.set(kAll, false, kTypes);
		EXPECT_TRUE(ticks.noneTicked());
	}

	TEST(TypeTicks, ABranchWithEverythingUnderItUntickedIsUntickedItself) {
		TypeTicks ticks;
		ticks.set(kAll, true, kTypes);
		ticks.set(kRed, false, kTypes);
		EXPECT_EQ(ticks.stateOf(kBulletproof), TickState::Mixed);
		ticks.set({.branches = kBulletproof.branches, .garment = "GreyBulletproofCoat"}, false, kTypes);
		EXPECT_EQ(ticks.stateOf(kBulletproof), TickState::Unticked);
		EXPECT_FALSE(ticks.includes(kBulletproof.branches, "AddedByAMod"));
		EXPECT_EQ(ticks.stateOf(kCoats), TickState::Mixed) << "the long coat is still ticked";
		ticks.set(kLongCoat, false, kTypes);
		EXPECT_EQ(ticks.stateOf(kCoats), TickState::Unticked);
		EXPECT_FALSE(ticks.noneTicked());
		ticks.set(kJacket, false, kTypes);
		EXPECT_TRUE(ticks.noneTicked());
		EXPECT_EQ(ticks.stateOf(kAll), TickState::Unticked);

		ticks.set(kCoats, true, kTypes);
		ticks.set(kCoats, false, kTypes);
		EXPECT_TRUE(ticks.noneTicked());
	}

	TEST(TypeTicks, ABranchWithEverythingUnderItTickedIsTickedItself) {
		TypeTicks ticks;
		ticks.set(kAll, true, kTypes);
		ticks.set(kCoats, false, kTypes);
		ticks.set(kLongCoat, true, kTypes);
		ticks.set(kRed, true, kTypes);
		EXPECT_EQ(ticks.stateOf(kCoats), TickState::Mixed) << "the grey one is still unticked";
		ticks.set({.branches = kBulletproof.branches, .garment = "GreyBulletproofCoat"}, true, kTypes);
		EXPECT_EQ(ticks.stateOf(kBulletproof), TickState::Ticked);
		EXPECT_EQ(ticks.stateOf(kCoats), TickState::Ticked);
		EXPECT_EQ(ticks.stateOf(kAll), TickState::Ticked);
		EXPECT_TRUE(ticks.includes(kBulletproof.branches, "AddedByAMod"));
		EXPECT_FALSE(ticks.nothing()) << "it isn't one of the types";

		TypeTicks fromNone;
		fromNone.set(kJacket, true, kTypes);
		EXPECT_EQ(fromNone.stateOf({.branches = {"Jackets"}, .garment = {}}), TickState::Ticked);
		EXPECT_EQ(fromNone.stateOf(kAll), TickState::Mixed);
	}

	TEST(TypeTicks, NothingIsABoxOfItsOwn) {
		TypeTicks ticks;
		ticks.setNothing(true);
		EXPECT_FALSE(ticks.noneTicked());
		EXPECT_FALSE(ticked(ticks, kLongCoat));
		ticks.set(kAll, false, kTypes);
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
