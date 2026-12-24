// A slot's tree of types as the player reads it: its rows, and the names of what is ticked.

#include "ClothingTypes.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace world_sim::test {

	namespace {

		using outfits::TickState;

		const assets::GarmentType kOuterwear{
			.name = "All outerwear",
			.garment = {},
			.children = {
				{.name = "Coats",
				 .garment = {},
				 .children =
					 {{.name = "Long Coat", .garment = "LongCoat", .children = {}}, {.name = "Parka", .garment = "Parka", .children = {}}}},
				{.name = "Jackets", .garment = {}, .children = {{.name = "Padded Jacket", .garment = "PaddedJacket", .children = {}}}},
			}
		};
		const outfits::TypePath kLongCoat{.branches = {"Coats"}, .garment = "LongCoat"};

	} // namespace

	TEST(ClothingTypes, TheRowsAreNothingThenEachBranchBeforeWhatIsUnderIt) {
		outfits::TypeTicks ticks = outfits::TypeTicks::startOf(assets::ClothingSlot::Outerwear);
		ticks.set(kLongCoat, false, kOuterwear);
		std::vector<std::string> rows;
		for (const ClothingTypeRow& row : clothingTypeRows(kOuterwear, ticks)) {
			const char* state = row.state == TickState::Ticked ? " on" : row.state == TickState::Mixed ? " part" : " off";
			rows.push_back(std::string(static_cast<std::size_t>(row.depth), '-') + row.label + state + (row.hasTypesUnder ? " +" : ""));
		}
		EXPECT_EQ(
			rows,
			(std::vector<std::string>{
				"Nothing on",
				"All outerwear part +",
				"-Coats part +",
				"--Long Coat off",
				"--Parka on",
				"-Jackets on +",
				"--Padded Jacket on"
			})
		);
		EXPECT_EQ(clothingTypeRows(kOuterwear, ticks)[3].at, kLongCoat);
	}

	TEST(ClothingTypes, WhatIsTickedGoesByItsBroadestNames) {
		outfits::TypeTicks ticks = outfits::TypeTicks::startOf(assets::ClothingSlot::Outerwear);
		EXPECT_EQ(tickedLine(kOuterwear, ticks), "All outerwear, Nothing");
		ticks.set(kLongCoat, false, kOuterwear);
		EXPECT_EQ(tickedLine(kOuterwear, ticks), "Parka, Jackets, Nothing");
		EXPECT_EQ(tickedLine(kOuterwear, {}), "");
	}

	TEST(ClothingTypes, WhatWasAskedForReadsInASentence) {
		EXPECT_EQ(askedForText({}), "");
		EXPECT_EQ(askedForText({"All outerwear"}), "outerwear");
		EXPECT_EQ(askedForText({"Warm Gloves", "Mittens"}), "warm gloves or mittens");
		EXPECT_EQ(askedForText({"Coats", "Jackets", "Parka"}), "coats, jackets, or parka");
		EXPECT_EQ(askedForText({"Coats", "Jackets", "Parka", "Cape"}), "coats, jackets, or 2 more");
	}

} // namespace world_sim::test
