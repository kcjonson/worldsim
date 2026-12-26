// What a colonist starts in (skeleton-figures.md, sections 4.8 and 4.13): one seed is one outfit of one set of
// materials, drawn after the body so the body does not move, and only from the outfits the wardrobe starts in.

#include "WornRoll.h"

#include "VariedWardrobe.test.h"

#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <set>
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
				std::filesystem::copy(world / "materials", temporary.path() / "materials", std::filesystem::copy_options::recursive);
				load();
			}
			void load() {
				registry.clear();
				registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
				const assets::AssetDefinition* human = registry.getDefinition("Human");
				ASSERT_TRUE(human != nullptr && human->figure != nullptr);
				figure = human->figure;
			}
			/// The stand-in wardrobe in place of the shipped one.
			void vary() {
				test::writeVariedWardrobe(temporary.path());
				load();
			}
			void TearDown() override { registry.clear(); }

			/// The outfit of the figure whose garments `worn` are; empty for none.
			[[nodiscard]] std::string outfitOf(const WornLooks& worn) const {
				for (const assets::OutfitDef& outfit : figure->outfits) {
					if (std::ranges::is_permutation(outfit.wears, worn.garments, {}, &assets::OutfitWearDef::garment, &WornLooks::Garment::defName)) {
						return outfit.name;
					}
				}
				return {};
			}

			[[nodiscard]] static const WornLooks::Garment* garmentOf(const WornLooks& worn, const std::string& name) {
				const auto found = std::ranges::find(worn.garments, name, &WornLooks::Garment::defName);
				return found != worn.garments.end() ? &*found : nullptr;
			}

			test_support::TempFolder				 temporary{"worn-roll"};
			assets::AssetRegistry&					 registry = assets::AssetRegistry::Get();
			std::shared_ptr<const assets::FigureDef> figure;
		};

	} // namespace

	TEST_F(WornRollTest, EveryoneLandsDressedAlike) {
		const WornLooks settler{{
			{.defName = "Shirt", .material = "MaterialOne"},
			{.defName = "Trousers", .material = "MaterialTwo"},
			{.defName = "Shoes", .material = "MaterialTwo"},
		}};
		for (uint32_t seed = 0; seed < 200; ++seed) {
			std::mt19937 rng(seed);
			EXPECT_EQ(rollWorn(*figure, registry, rng), settler) << "seed " << seed;
		}
	}

	TEST_F(WornRollTest, OneSeedIsOneOutfitOfOneSetOfMaterials) {
		vary();
		std::mt19937 first(7);
		std::mt19937 again(7);
		const WornLooks worn = rollWorn(*figure, registry, first);
		EXPECT_EQ(worn, rollWorn(*figure, registry, again));
		EXPECT_FALSE(worn.garments.empty());
		// One draw for the outfit and one a garment, whatever came up, so what is rolled after does not depend on it.
		std::mt19937 counted(7);
		counted.discard(1 + figure->wardrobe.materials.size());
		EXPECT_EQ(first(), counted());
	}

	// Every start of the wardrobe comes up, the commoner the heavier its weight, and no outfit it does not start in; a
	// garment is made of any of what the wardrobe lists for it, except where the outfit says what itself.
	TEST_F(WornRollTest, StartsAreTheWardrobesByWeightAndAnOutfitsOwnMaterialsStand) {
		vary();
		std::map<std::string, int> outfits;
		std::set<std::string>	   shirts;
		for (uint32_t seed = 0; seed < 2000; ++seed) {
			std::mt19937	  rng(seed);
			const WornLooks	  worn = rollWorn(*figure, registry, rng);
			const std::string outfit = outfitOf(worn);
			ASSERT_FALSE(outfit.empty()) << "seed " << seed;
			++outfits[outfit];
			const WornLooks::Garment* shirt = garmentOf(worn, "Shirt");
			ASSERT_NE(shirt, nullptr);
			if (outfit == "Traveller") {
				EXPECT_EQ(shirt->material, "ClothC") << "the outfit's own";
				EXPECT_EQ(worn.garments[0].defName, "Shirt") << "under his trousers";
				EXPECT_EQ(worn.garments[1].defName, "Trousers");
			} else {
				shirts.insert(shirt->material);
			}
			EXPECT_TRUE(std::ranges::none_of(worn.garments, [](const WornLooks::Garment& garment) { return garment.material.empty(); }));
		}
		EXPECT_EQ(outfits.size(), 4U);
		EXPECT_EQ(outfits.count("Guard") + outfits.count("Underclothes"), 0U);
		EXPECT_GT(outfits["Settler"], outfits["Coat"]);
		EXPECT_GT(outfits["Coat"], outfits["Traveller"]);
		EXPECT_EQ(shirts, (std::set<std::string>{figure->wardrobe.materials[0].values.begin(), figure->wardrobe.materials[0].values.end()}));
	}

	TEST_F(WornRollTest, AnOutfitIsWornAsItsDefWritesIt) {
		vary();
		const WornLooks guard = wornOutfit(*figure->outfit("Guard"), registry);
		ASSERT_EQ(guard.garments.size(), 5U);
		EXPECT_EQ(guard.garments[0], (WornLooks::Garment{.defName = "Shirt", .material = "ClothC"})) << "the wear's";
		EXPECT_EQ(guard.garments[2], (WornLooks::Garment{.defName = "Boots", .material = "HideA"})) << "what the wardrobe lists first";
		EXPECT_EQ(guard.garments[3], (WornLooks::Garment{.defName = "Breastplate", .material = "MaterialTwo"}));
	}

} // namespace ecs
