// What a colonist starts in (skeleton-figures.md, sections 4.8 and 4.13): one seed is one outfit in one set of
// colours, drawn after the body so the body does not move, and only from the outfits the wardrobe starts in.

#include "WornRoll.h"

#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace ecs {

	namespace {

		class WornRollTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				const std::filesystem::path world = test_support::repoRoot() / "assets" / "world";
				std::filesystem::copy(world / "creatures" / "Human", temporary.path() / "Human");
				std::filesystem::copy(world / "garments", temporary.path() / "garments", std::filesystem::copy_options::recursive);
				registry.clear();
				registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
				const assets::AssetDefinition* human = registry.getDefinition("Human");
				ASSERT_TRUE(human != nullptr && human->figure != nullptr);
				figure = human->figure;
			}
			void TearDown() override { registry.clear(); }

			/// The outfit of the figure whose garments `worn` are; empty for none.
			[[nodiscard]] std::string outfitOf(const Worn& worn) const {
				for (const assets::OutfitDef& outfit : figure->outfits) {
					if (std::ranges::is_permutation(outfit.wears, worn.garments, {}, &assets::OutfitWearDef::garment, &Worn::Garment::defName)) {
						return outfit.name;
					}
				}
				return {};
			}

			[[nodiscard]] static const Worn::Garment* garmentOf(const Worn& worn, const std::string& name) {
				const auto found = std::ranges::find(worn.garments, name, &Worn::Garment::defName);
				return found != worn.garments.end() ? &*found : nullptr;
			}

			test_support::TempFolder				 temporary{"worn-roll"};
			assets::AssetRegistry&					 registry = assets::AssetRegistry::Get();
			std::shared_ptr<const assets::FigureDef> figure;
		};

	} // namespace

	TEST_F(WornRollTest, OneSeedIsOneOutfitInOneSetOfColours) {
		std::mt19937 first(7);
		std::mt19937 again(7);
		const Worn	 worn = rollWorn(*figure, registry, first);
		EXPECT_EQ(worn, rollWorn(*figure, registry, again));
		EXPECT_FALSE(worn.garments.empty());
		// One draw for the outfit and one a dye, whatever came up, so what is rolled after does not depend on it.
		std::mt19937 counted(7);
		counted.discard(1 + figure->wardrobe.dyes.size());
		EXPECT_EQ(first(), counted());
	}

	// Every start of the wardrobe comes up, the commoner the heavier its weight, and no outfit it does not start in;
	// a dye colours the shirt and its trim together, except where the outfit sets the colour itself.
	TEST_F(WornRollTest, StartsAreTheWardrobesByWeightAndDyesLeaveAnOutfitsOwnColours) {
		std::map<std::string, int>	 outfits;
		std::set<std::array<int, 3>> shirts;
		const cedar::Color			 travellersShirt = *assets::parseRgbHexColor("#B9B08F");
		for (uint32_t seed = 0; seed < 2000; ++seed) {
			std::mt19937	  rng(seed);
			const Worn		  worn = rollWorn(*figure, registry, rng);
			const std::string outfit = outfitOf(worn);
			ASSERT_FALSE(outfit.empty()) << "seed " << seed;
			++outfits[outfit];
			const Worn::Garment* shirt = garmentOf(worn, "Shirt");
			ASSERT_NE(shirt, nullptr);
			ASSERT_EQ(shirt->colors.size(), 2U);
			if (outfit == "Traveller") {
				EXPECT_EQ(shirt->colors[0].toVec4(), travellersShirt.toVec4()) << "the outfit's own colour stands";
				EXPECT_EQ(worn.garments[0].defName, "Shirt") << "under his trousers";
				EXPECT_EQ(worn.garments[1].defName, "Trousers");
			} else {
				shirts.insert({static_cast<int>(shirt->colors[0].r * 255.0F), static_cast<int>(shirt->colors[0].g * 255.0F), static_cast<int>(shirt->colors[0].b * 255.0F)});
				EXPECT_NEAR(shirt->colors[1].r, shirt->colors[0].r * 0.62F, 1.0e-4F) << "its trim is the dye's shade";
			}
		}
		EXPECT_EQ(outfits.size(), 4U);
		EXPECT_EQ(outfits.count("Guard") + outfits.count("Underclothes"), 0U);
		EXPECT_GT(outfits["Settler"], outfits["Coat"]);
		EXPECT_GT(outfits["Coat"], outfits["Traveller"]);
		EXPECT_EQ(shirts.size(), 8U);
	}

	TEST_F(WornRollTest, AnOutfitIsWornAsItsDefWritesIt) {
		const Worn guard = wornOutfit(*figure->outfit("Guard"), registry);
		ASSERT_EQ(guard.garments.size(), 5U);
		EXPECT_EQ(guard.garments[3].defName, "Breastplate");
		EXPECT_EQ(guard.garments[0].colors[0].toVec4(), assets::parseRgbHexColor("#7B6A55")->toVec4()) << "the wear's override";
		EXPECT_EQ(guard.garments[2].colors[0].toVec4(), assets::parseRgbHexColor("#4E3524")->toVec4()) << "the Boots' own";
	}

	// A colour that is a shade of main follows it, dyed or as an outfit says.
	TEST_F(WornRollTest, AShadeFollowsMainAsItIsWorn) {
		const std::filesystem::path file = temporary.path() / "garments" / "Trousers" / "Trousers.xml";
		std::stringstream			text;
		text << std::ifstream(file).rdbuf();
		std::string		  def = text.str();
		const std::string trim = "<color name=\"trim\" value=\"#2B2119\"/>";
		ASSERT_NE(def.find(trim), std::string::npos);
		def.replace(def.find(trim), trim.size(), "<color name=\"trim\" shade=\"0.5\"/>");
		std::ofstream(file) << def;
		registry.clear();
		registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);

		const Worn guard = wornOutfit(*figure->outfit("Guard"), registry);
		EXPECT_NEAR(garmentOf(guard, "Trousers")->colors[1].g, assets::parseRgbHexColor("#4A443C")->g / 2.0F, 1.0e-5F);
		std::set<float> mains;
		for (uint32_t seed = 0; seed < 32; ++seed) {
			std::mt19937		 rng(seed);
			const Worn			 worn = rollWorn(*figure, registry, rng);
			const Worn::Garment* trousers = garmentOf(worn, "Trousers");
			ASSERT_NE(trousers, nullptr);
			mains.insert(trousers->colors[0].b);
			EXPECT_NEAR(trousers->colors[1].b, trousers->colors[0].b / 2.0F, 1.0e-5F);
		}
		EXPECT_GT(mains.size(), 1U);
	}

	// The rules are the assets library's (FigureGarments.test.cpp); this is that a colonist's garment keeps its colours,
	// comes back when it comes off, and survives a def that is gone.
	TEST_F(WornRollTest, AGarmentPutOnGivesBackWhatItClashedWith) {
		const cedar::Color	 red{0.8F, 0.1F, 0.1F, 1.0F};
		Worn				 worn = wornOutfit(*figure->outfit("Coat"), registry);
		const Worn::Garment	 coat = worn.garments.back();
		const Worn::Garment	 jacket{.defName = "PaddedJacket", .colors = {red, red}};
		EXPECT_EQ(putOn(worn, jacket, registry), std::vector<Worn::Garment>{coat});
		EXPECT_EQ(worn.garments.back(), jacket);
		EXPECT_EQ(worn.garments.size(), 4U);

		EXPECT_TRUE(putOn(worn, {.defName = "Gone", .colors = {}}, registry).empty());
		EXPECT_TRUE(putOn(worn, {.defName = "Helmet", .colors = {}}, registry).empty());
		EXPECT_EQ(putOn(worn, coat, registry), std::vector<Worn::Garment>{jacket});
		EXPECT_EQ(worn.garments.size(), 6U);
	}

} // namespace ecs
