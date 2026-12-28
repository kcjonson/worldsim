#include "assets/CultivationSchema.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/AssetValidator.h"
#include "assets/TreeDefSchema.h"
#include "assets/placement/globe/PlantTestWorld.h"

#include <gtest/gtest.h>
#include <pugixml.hpp>
#include <test-support/RepoRoot.h>
#include <world/globe/GroundSamples.test.h>
#include <worldgen/data/Biome.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace assets {
	namespace {

		constexpr const char* kAgeClasses =
			R"(<ageClasses><ageClass name="Young" variants="1"/><ageClass name="Ripe" variants="2" weight="1"/><ageClass name="PastRipe" variants="1"/></ageClasses>)";
		constexpr const char* kCultivation = R"(<cultivation>
  <seed item="TestGrain" perM2="0.5"/>
  <product item="TestGrain" perM2="3"/>
  <growth baseC="-1" ceilingC="30" sowAtLeastC="5">
    <stage name="Young" degreeDays="120"/>
    <stage name="Ripe" degreeDays="400"/>
  </growth>
  <afterRipe holdsDays="30" lossPerDay="0.03"/>
</cultivation>)";

		std::string replaced(std::string text, const std::string& from, const std::string& to) {
			const std::size_t at = text.find(from);
			EXPECT_NE(at, std::string::npos) << from;
			return at == std::string::npos ? text : text.replace(at, from.size(), to);
		}

		struct Read {
			std::vector<AgeClass>	   ageClasses;
			std::optional<Cultivation> cultivation;
			std::vector<TreeDefIssue>  issues;
		};
		Read read(const std::string& inner) {
			pugi::xml_document doc;
			EXPECT_TRUE(doc.load_string(("<AssetDef>" + inner + "</AssetDef>").c_str()));
			Read out;
			out.ageClasses = readAgeClasses(doc.child("AssetDef"), out.issues);
			out.cultivation = readCultivation(doc.child("AssetDef"), out.ageClasses, out.issues);
			return out;
		}

		std::string cropWith(const std::string& from, const std::string& to) {
			return kAgeClasses + replaced(kCultivation, from, to);
		}

		// Each stage is a square of its own size: Young 0.2 m, Ripe 0.5 m and 0.634 m, and PastRipe 0.9 m.
		constexpr const char* kSquares = R"(
local side = ({ Young = 0.2, Ripe = 0.5 + 0.134 * variantIndex, PastRipe = 0.9 })[ageClass]
local p = Path()
p:addVertex(0, -side) p:addVertex(side, -side) p:addVertex(side, 0) p:addVertex(0, 0)
asset:addPath(p)
)";

		constexpr const char* kSvg = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"><path d="M0,0 L10,0 L10,10 Z" fill="#c0a040"/></svg>)";

		class CropLoading : public ::testing::Test {
		  protected:
			void SetUp() override { AssetRegistry::Get().clear(); }
			void TearDown() override { AssetRegistry::Get().clear(); }

			static std::string cropDef(const std::string& extra = {}, const std::string& type = "procedural") {
				return "<AssetDefinitions><AssetDef><defName>TestCrop</defName><assetType>" + type +
					   "</assetType><generator><scriptPath>stand.lua</scriptPath></generator>" + extra + kAgeClasses + kCultivation +
					   "</AssetDef></AssetDefinitions>";
			}
			static const AssetDefinition* load(
				const std::string& crop, const std::string& script = kSquares, const std::string& item = "<item><stackSize>200</stackSize></item>"
			) {
				const TempAssetFolder folder;
				folder.write("TestCrop/TestCrop.xml", crop);
				folder.write("TestCrop/stand.lua", script);
				folder.write("TestCrop/stand.svg", kSvg);
				folder.write(
					"TestGrain/TestGrain.xml",
					"<AssetDefinitions><AssetDef><defName>TestGrain</defName><assetType>simple</assetType><svgPath>grain.svg</svgPath>" + item +
						"</AssetDef></AssetDefinitions>"
				);
				folder.write("TestGrain/grain.svg", kSvg);
				AssetRegistry::Get().loadDefinitionsFromFolder(folder.root.string(), AssetChecks::Game);
				return AssetRegistry::Get().getDefinition("TestCrop");
			}
			static bool isRefusedFor(const std::string& message) {
				return std::ranges::any_of(AssetRegistry::Get().getValidationReport().issues, [&](const ValidationIssue& issue) {
					return issue.severity == Severity::Error && issue.defName == "TestCrop" && issue.message.find(message) != std::string::npos;
				});
			}
		};

	} // namespace

	TEST(CultivationSchema, ReadsACrop) {
		const Read crop = read(std::string(kAgeClasses) + kCultivation);
		EXPECT_TRUE(crop.issues.empty());
		ASSERT_TRUE(crop.cultivation.has_value());
		EXPECT_EQ(crop.cultivation->seed.itemDefName, "TestGrain");
		EXPECT_FLOAT_EQ(crop.cultivation->seed.perSquareMeter, 0.5F);
		EXPECT_EQ(crop.cultivation->product.itemDefName, "TestGrain");
		EXPECT_FLOAT_EQ(crop.cultivation->product.perSquareMeter, 3.0F);
		EXPECT_FLOAT_EQ(crop.cultivation->baseC, -1.0F);
		EXPECT_FLOAT_EQ(crop.cultivation->ceilingC, 30.0F);
		EXPECT_FLOAT_EQ(crop.cultivation->sowAtLeastC, 5.0F);
		ASSERT_EQ(crop.cultivation->stages.size(), 2U);
		EXPECT_EQ(crop.cultivation->stages[0].ageClass, 0);
		EXPECT_FLOAT_EQ(crop.cultivation->stages[0].degreeDays, 120.0F);
		EXPECT_EQ(crop.cultivation->stages[1].ageClass, 1);
		EXPECT_EQ(crop.cultivation->ripe, 1);
		EXPECT_EQ(crop.cultivation->pastRipe, 2);
		EXPECT_FLOAT_EQ(crop.cultivation->holdsDays, 30.0F);
		EXPECT_FLOAT_EQ(crop.cultivation->lossPerDay, 0.03F);
	}

	TEST(CultivationSchema, OnlyACropsClassMayLeaveOutItsWeight) {
		const Read crop = read(std::string(kAgeClasses) + kCultivation);
		ASSERT_EQ(crop.ageClasses.size(), 3U);
		EXPECT_FLOAT_EQ(crop.ageClasses[0].weight, 0.0F);
		EXPECT_FLOAT_EQ(crop.ageClasses[1].weight, 1.0F);
		EXPECT_FLOAT_EQ(crop.ageClasses[2].weight, 0.0F);

		const auto hasIssue = [](const Read& def, const std::string& message) {
			return std::ranges::any_of(def.issues, [&](const TreeDefIssue& issue) { return issue.message.find(message) != std::string::npos; });
		};
		EXPECT_TRUE(hasIssue(read(kAgeClasses), "weight must be a number above 0"));
		EXPECT_TRUE(hasIssue(read(replaced(kAgeClasses, "weight=\"1\"", "weight=\"0\"") + kCultivation), "weight must be a number above 0"));
		EXPECT_TRUE(hasIssue(read(replaced(kAgeClasses, "weight=\"1\"", "weight=\"0.5\"") + kCultivation), "sum to 1"));
		EXPECT_TRUE(hasIssue(read(replaced(kAgeClasses, "weight=\"1\"", "") + kCultivation), "sum to 1"));
	}

	TEST(CultivationSchema, RefusesABrokenBlock) {
		struct Case {
			std::string def;
			std::string field;
			std::string message;
		};
		const std::vector<Case> cases = {
			{kCultivation, "cultivation", "needs <ageClasses>"},
			{cropWith(R"(<seed item="TestGrain" perM2="0.5"/>)", ""), "cultivation", "needs a <seed>"},
			{cropWith(R"(<product item="TestGrain" perM2="3"/>)", ""), "cultivation", "needs a <product>"},
			{cropWith(R"(<afterRipe holdsDays="30" lossPerDay="0.03"/>)", ""), "cultivation", "needs a <afterRipe>"},
			{std::string(kAgeClasses) + R"(<cultivation><seed item="TestGrain" perM2="1"/><product item="TestGrain" perM2="1"/><afterRipe holdsDays="1" lossPerDay="1"/></cultivation>)",
			 "cultivation",
			 "needs a <growth>"},
			{cropWith(R"(<seed item="TestGrain")", "<seed"), "seed", "item must name an item"},
			{cropWith("perM2=\"0.5\"", "perM2=\"0\""), "seed", "perM2 must be a number above 0"},
			{cropWith("perM2=\"3\"", "perM2=\"-3\""), "product", "perM2 must be a number above 0"},
			{cropWith("holdsDays=\"30\"", "holdsDays=\"many\""), "afterRipe", "holdsDays must be a number above 0"},
			{cropWith("lossPerDay=\"0.03\"", ""), "afterRipe", "lossPerDay must be a number above 0"},
			{cropWith("baseC=\"-1\"", "baseC=\"cold\""), "growth", "baseC must be a number"},
			{cropWith("ceilingC=\"30\"", ""), "growth", "ceilingC must be a number"},
			{cropWith("sowAtLeastC=\"5\"", ""), "growth", "sowAtLeastC must be a number"},
			{cropWith("ceilingC=\"30\"", "ceilingC=\"-1\""), "growth", "ceilingC must be above baseC"},
			{cropWith("degreeDays=\"120\"", ""), "stage", "degreeDays must be a number above 0"},
			{cropWith("<stage name=\"Young\"", "<stage name=\"Budding\""), "stage", "one of the plant's age classes"},
			{cropWith("<stage name=\"Young\"", "<stage name=\"PastRipe\""), "stage", "PastRipe is no stage of growth"},
			{cropWith("<stage name=\"Young\"", "<stage name=\"Ripe\""), "stage", "duplicate stage"},
			{cropWith("<stage name=\"Young\" degreeDays=\"120\"/>", ""), "growth", "every age class but PastRipe needs a <stage>"},
			{cropWith("<stage name=\"Ripe\" degreeDays=\"400\"/>", ""), "growth", "the last <stage> must be Ripe"},
			{replaced(kAgeClasses, "<ageClass name=\"PastRipe\" variants=\"1\"/>", "") + kCultivation, "cultivation", "named PastRipe"},
		};
		for (const Case& broken : cases) {
			SCOPED_TRACE(broken.message);
			const Read def = read(broken.def);
			EXPECT_FALSE(def.cultivation.has_value());
			EXPECT_TRUE(std::ranges::any_of(def.issues, [&](const TreeDefIssue& issue) {
				return issue.field == broken.field && issue.message.find(broken.message) != std::string::npos;
			}));
		}
	}

	// As wide as its widest Ripe variant to the centimetre, whatever its other stages measure.
	TEST_F(CropLoading, AStandIsAsWideAsItsWidestRipeVariant) {
		const AssetDefinition* crop = load(cropDef());
		ASSERT_NE(crop, nullptr);
		EXPECT_TRUE(loadedClean(AssetRegistry::Get()));
		ASSERT_TRUE(crop->cultivation.has_value());
		EXPECT_FLOAT_EQ(crop->cultivation->standWidthMeters, 0.63F);
		EXPECT_EQ(AssetRegistry::matureTraits(*crop), (TreeTraits{.ageClass = 1, .variant = 0}));
	}

	TEST_F(CropLoading, RefusesAnItemThatIsNone) {
		const AssetDefinition* crop = load(cropDef(), kSquares, "");
		ASSERT_NE(crop, nullptr);
		EXPECT_FALSE(crop->cultivation.has_value());
		EXPECT_TRUE(isRefusedFor("its <seed> must name an item"));
		EXPECT_TRUE(isRefusedFor("its <product> must name an item"));
	}

	TEST_F(CropLoading, RefusesACollisionShape) {
		const AssetDefinition* crop = load(cropDef(), std::string("asset:setCollisionRect(0.1, 0.1, 0, 0)") + kSquares);
		ASSERT_NE(crop, nullptr);
		EXPECT_FALSE(crop->cultivation.has_value());
		EXPECT_TRUE(isRefusedFor("may not have a collision shape"));
	}

	TEST_F(CropLoading, RefusesAStageAMeterTall) {
		const AssetDefinition* crop = load(cropDef(), replaced(kSquares, "PastRipe = 0.9", "PastRipe = 1"));
		ASSERT_NE(crop, nullptr);
		EXPECT_FALSE(crop->cultivation.has_value());
		EXPECT_TRUE(isRefusedFor("under 1 m tall"));
	}

	TEST_F(CropLoading, RefusesACropNoGeneratorDraws) {
		const AssetDefinition* crop = load(cropDef("<svgPath>stand.svg</svgPath>", "simple"));
		ASSERT_NE(crop, nullptr);
		EXPECT_FALSE(crop->cultivation.has_value());
		EXPECT_TRUE(isRefusedFor("must be procedural"));
	}

	TEST_F(CropLoading, RefusesACropWithAVariantThatFails) {
		const AssetDefinition* crop = load(cropDef(), std::string("if ageClass == 'Ripe' and variantIndex == 1 then error('withered') end") + kSquares);
		ASSERT_NE(crop, nullptr);
		EXPECT_FALSE(crop->cultivation.has_value());
		EXPECT_TRUE(isRefusedFor("withered"));
	}

	// Every other plant of the shipped library stands where it would without the crop.
	TEST_F(CropLoading, TheShippedCropMovesNoOtherPlant) {
		ASSERT_TRUE(globe::test_support::loadShippedPlants());
		const geometry::globe::Planet	round(6'371'000'000);
		globe::test_support::PlantWorld on(round, worldgen::Biome::TemperateDeciduousForest);
		const world::globe::ChunkName	name = world::globe::testing::chunkSamples(on.allChunks)[2];
		const auto						others = [&] {
			 std::vector<std::pair<std::string, globe::PlacedPlant>> out;
			 for (globe::PlacedPlant plant : on.place(name)) {
				 const std::string defName = on.spawnOrder.at(plant.kind);
				 plant.kind = 0; // its number shifts with the crop's place in the order
				 if (defName != "CropOne") {
					 out.emplace_back(defName, plant);
				 }
			 }
			 return out;
		};
		const auto with = others();
		ASSERT_EQ(std::erase(on.spawnOrder, "CropOne"), 1U);
		on.placement.emplace(
			globe::PlantPlacement::Args{
				.registry = AssetRegistry::Get(), .spawnOrder = on.spawnOrder, .chunks = on.allChunks, .worldSeed = on.biomes.world().params.seed
			}
		);
		const auto without = others();
		EXPECT_GT(without.size(), 1'000U);
		EXPECT_TRUE(with == without);
	}

	// The shipped stand-in crop, with its grain: it loads, and grows in its own biomes, Ripe and nothing else.
	TEST_F(CropLoading, TheShippedCropGrowsRipeInItsBiomes) {
		const std::filesystem::path shipped = ::test_support::repoRoot() / "assets";
		AssetRegistry&				registry = AssetRegistry::Get();
		registry.setSharedScriptsPath(shipped / "shared" / "scripts");
		const std::vector<std::string> folders = {
			(shipped / "world" / "flora" / "CropOne").string(), (shipped / "world" / "misc" / "CropOneGrain").string()
		};
		ASSERT_EQ(registry.loadDefinitionsFromFolders(folders, AssetChecks::Game), 2U);
		ASSERT_TRUE(loadedClean(registry));
		const AssetDefinition* crop = registry.getDefinition("CropOne");
		ASSERT_NE(crop, nullptr);
		ASSERT_TRUE(crop->cultivation.has_value());
		EXPECT_NEAR(crop->cultivation->standWidthMeters, 1.05F, 0.15F);
		EXPECT_FALSE(registry.isTallDef("CropOne"));

		const geometry::globe::Planet round(6'371'000'000);
		const auto					  standing = [&](worldgen::Biome biome) {
			 const globe::test_support::PlantWorld on(round, biome);
			 return on.place(world::globe::testing::chunkSamples(on.allChunks)[2]);
		};
		for (const worldgen::Biome biome : {worldgen::Biome::TemperateGrassland, worldgen::Biome::TemperateDeciduousForest}) {
			const std::vector<globe::PlacedPlant> plants = standing(biome);
			EXPECT_GT(plants.size(), 50U);
			EXPECT_LT(plants.size(), 600U);
			for (const globe::PlacedPlant& plant : plants) {
				EXPECT_EQ(plant.traits.ageClass, crop->cultivation->ripe);
			}
		}
		EXPECT_TRUE(standing(worldgen::Biome::TropicalRainforest).empty());
	}

} // namespace assets
