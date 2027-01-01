// Tests for AssetRegistry asynchronous loading (beginLoadAsync).

#include "assets/AssetBootstrap.h"
#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/PartsAsset.h"
#include "assets/Quality.h"
#include "assets/RecipeRegistry.h"
#include "assets/figure/FigureDef.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>
#include <cedar/utils/ResourcePath.h>

#include <algorithm>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace assets;

namespace {} // namespace

// The game's normal start: initializeAssetSystem(async) loads definitions on the worker, and the
// recipes it loads must name their items by the ids of the finished index.
TEST(AssetRegistryAsyncTest, AsyncBootstrapLoadsDefinitionsThenRecipes) {
	auto& reg = AssetRegistry::Get();
	auto& recipes = RecipeRegistry::Get();
	reg.clear();
	recipes.clear();

	cedar::setResourceRoots({test_support::repoRoot()});

	EXPECT_FALSE(reg.loadProgress().started.load());
	initializeAssetSystem(true, assets::AssetChecks::Game);
	EXPECT_TRUE(reg.loadProgress().started.load());

	waitForAsyncLoad(reg);
	EXPECT_GT(reg.getDefinitionNames().size(), 0U);
	EXPECT_GT(reg.loadProgress().defsLoaded.load(), 0);
	ASSERT_TRUE(loadedClean(reg)); // shipped library is clean

	ASSERT_EQ(recipes.problems(), std::vector<std::string>{});
	const std::map<std::string, float> workAmounts = {
		{"CraftingArea", 0.0F}, {"SleepingSpot", 0.0F}, {"HoleInTheGround", 0.0F}, {"StorageBox", 3000.0F}, {"Shelf", 4000.0F}, {"StrawBed", 5000.0F}, {"Chair", 3000.0F},
		{"Loom", 12000.0F}, {"ReedCloth", 6000.0F}, {"Workbench", 24000.0F}, {"Recipe_AxePrimitive", 36000.0F}, {"ShovelPrimitive", 36000.0F}, {"Recipe_AxeAtTestPartsStation", 15000.0F}
	};
	ASSERT_EQ(recipes.size(), workAmounts.size());
	for (const auto& [name, workAmount] : workAmounts) {
		const RecipeDef* recipe = recipes.getRecipe(name);
		ASSERT_NE(recipe, nullptr) << name;
		EXPECT_EQ(recipe->workAmount, workAmount) << name;
	}
	EXPECT_EQ(recipes.getRecipe("Recipe_AxePrimitive")->inputs.size(), 3U);
	EXPECT_EQ(recipes.getRecipe("Recipe_AxePrimitive")->inputs[0].count, 2U);
	EXPECT_EQ(recipes.recipeMaking("StorageBox"), recipes.getRecipe("StorageBox"));
	EXPECT_EQ(recipes.recipeMaking("SleepingSpot"), recipes.getRecipe("SleepingSpot"));
	EXPECT_EQ(recipes.recipeMaking("TestPartsBox"), nullptr) << "placeable, and nothing makes it";
	EXPECT_EQ(recipes.recipeMaking("AxePrimitive"), nullptr) << "made, and not placeable";
	EXPECT_EQ(recipes.getRecipe("Recipe_AxePrimitive")->skillDefName, "Woodworking");
	EXPECT_TRUE(recipes.getRecipe("StorageBox")->innate);
	EXPECT_EQ(recipes.getRecipe("Shelf")->stationDefName, "Workbench");
	EXPECT_FALSE(recipes.getRecipe("Recipe_AxePrimitive")->innate);
	// The Sleeping Spot is placed for nothing, the Straw Bed made at the workbench from wood and fiber, and the bed
	// sleeps better than the spot.
	const RecipeDef* spot = recipes.getRecipe("SleepingSpot");
	EXPECT_TRUE(spot->isStationless() && spot->inputs.empty() && spot->innate);
	EXPECT_EQ(reg.siteOf("SleepingSpot"), nullptr);
	// The Hole In The Ground costs nothing either, but its site has to be dug, and digging gives nothing.
	const RecipeDef* hole = recipes.getRecipe("HoleInTheGround");
	EXPECT_TRUE(hole->isStationless() && hole->inputs.empty() && hole->innate);
	const AssetDefinition* site = reg.siteOf("HoleInTheGround");
	ASSERT_NE(site, nullptr);
	EXPECT_EQ(site->defName, "HoleInTheGroundSite");
	EXPECT_TRUE(site->isSite());
	EXPECT_EQ(site->capabilities.harvestable->becomes, "HoleInTheGround");
	EXPECT_EQ(site->capabilities.harvestable->requiredToolType, "Shovel");
	EXPECT_EQ(site->capabilities.harvestable->amountMin, 0U);
	EXPECT_EQ(site->capabilities.harvestable->amountMax, 0U);
	EXPECT_EQ(reg.harvestYieldId(reg.getDefNameId(site->defName)), 0U);
	EXPECT_TRUE(reg.getDefinition("HoleInTheGround")->capabilities.toilet.has_value());
	const RecipeDef* bed = recipes.getRecipe("StrawBed");
	EXPECT_EQ(bed->stationDefName, "Workbench");
	ASSERT_EQ(bed->inputs.size(), 2U);
	EXPECT_EQ(bed->inputs[0].defName, "Wood");
	EXPECT_EQ(bed->inputs[1].defName, "PlantFiber");
	const std::optional<float> spotQuality = reg.getDefinition("SleepingSpot")->capabilities.qualityOf(CapabilityType::Sleepable);
	const std::optional<float> bedQuality = reg.getDefinition("StrawBed")->capabilities.qualityOf(CapabilityType::Sleepable);
	ASSERT_TRUE(spotQuality.has_value() && bedQuality.has_value());
	EXPECT_EQ(qualityTier(*spotQuality), QualityTier::Normal);
	EXPECT_EQ(qualityTier(*bedQuality), QualityTier::Good);
	// Cloth is woven at the Loom, has the colour garments take, and is in the group every cloth is in.
	const RecipeDef* cloth = recipes.getRecipe("ReedCloth");
	ASSERT_NE(cloth, nullptr);
	EXPECT_EQ(cloth->stationDefName, "Loom");
	ASSERT_EQ(cloth->outputs.size(), 1U);
	const AssetDefinition* woven = reg.getDefinition(cloth->outputs[0].defName);
	ASSERT_TRUE(woven != nullptr && woven->itemProperties.has_value());
	EXPECT_TRUE(woven->itemProperties->color.has_value());
	EXPECT_EQ(std::ranges::count(reg.getGroupMembers("cloth"), "ReedCloth"), 1);
	// The other cloths came with the crew: nothing makes one, and storage lists none.
	for (const std::string& name : reg.getGroupMembers("cloth")) {
		const bool made = std::ranges::any_of(recipes.allRecipes(), [&](const auto& entry) {
			return std::ranges::any_of(entry.second.outputs, [&](const RecipeOutput& output) { return output.defName == name; });
		});
		EXPECT_EQ(made, name == "ReedCloth") << name;
		EXPECT_EQ(reg.getDefinition(name)->capabilities.carryable.has_value(), made) << name;
	}
	for (const auto& [name, recipe] : recipes.allRecipes()) {
		ASSERT_FALSE(recipe.inputs.empty() && recipe.outputs.empty()) << name;
		for (const RecipeInput& input : recipe.inputs) {
			ASSERT_EQ(input.items.size(), 1U) << name << " input " << input.defName;
			EXPECT_NE(input.items[0], 0U) << name << " input " << input.defName;
			EXPECT_EQ(reg.getDefName(input.items[0]), input.defName) << name;
		}
		for (const RecipeOutput& output : recipe.outputs) {
			EXPECT_NE(output.defNameId, 0U) << name << " output " << output.defName;
			EXPECT_EQ(reg.getDefName(output.defNameId), output.defName) << name;
		}
		if (!recipe.stationDefName.empty() && recipe.stationDefName != "none") {
			EXPECT_EQ(reg.getDefName(recipe.stationDefNameId), recipe.stationDefName) << name;
		}
	}

	cedar::setResourceRoots({});
	recipes.clear();
	// clear() joins the worker and resets progress.
	reg.clear();
	EXPECT_FALSE(reg.loadProgress().started.load());
}

namespace {

	void writeItem(const TempAssetFolder& folder, const std::string& name) {
		folder.write(
			name + "/" + name + ".xml",
			"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>" + name +
				"</defName><assetType>simple</assetType></AssetDef></AssetDefinitions>"
		);
	}

	// One recipe: two Test_Stone and a Test_Stick at Test_Bench make a Test_Axe.
	void writeAxeRecipe(const TempAssetFolder& folder) {
		folder.write("Axe.xml", R"(<?xml version="1.0"?><RecipeDef>
  <defName>Recipe_TestAxe</defName>
  <inputs><input thing="Test_Stone" count="2"/><input thing="Test_Stick" count="1"/></inputs>
  <station>Test_Bench</station>
  <outputs><output thing="Test_Axe" count="1"/></outputs>
  <workAmount>500</workAmount>
</RecipeDef>)");
	}

	AssetSources sourcesOf(const TempAssetFolder& definitions, const TempAssetFolder& recipes) {
		return {.definitions = definitions.root.string(), .sharedScripts = "", .recipes = recipes.root.string(), .config = testConfigFolder().string()};
	}

} // namespace

// A reload rebuilds the id index, where a name can land on another id, so the recipes are resolved
// again with it; a recipe naming a definition that is gone fails the recipe load.
TEST(AssetBootstrapTest, ReloadResolvesRecipesAgainstTheNewIndex) {
	auto& reg = AssetRegistry::Get();
	auto& recipes = RecipeRegistry::Get();

	const TempAssetFolder definitionFolder;
	const TempAssetFolder recipeFolder;
	for (const char* name : {"Test_Stone", "Test_Stick", "Test_Bench", "Test_Axe"}) {
		writeItem(definitionFolder, name);
	}
	writeAxeRecipe(recipeFolder);

	loadAssetSystem(sourcesOf(definitionFolder, recipeFolder), false, assets::AssetChecks::Game);
	const RecipeDef* axe = recipes.getRecipe("Recipe_TestAxe");
	ASSERT_NE(axe, nullptr);
	ASSERT_EQ(axe->inputs.size(), 2U);
	EXPECT_EQ(axe->inputs[0].items, std::vector<uint32_t>{reg.getDefNameId("Test_Stone")});

	// The library changes on disk: enough new definitions to reorder the index.
	for (int i = 0; i < 40; ++i) {
		writeItem(definitionFolder, "Test_Extra" + std::to_string(i));
	}
	loadAssetSystem(sourcesOf(definitionFolder, recipeFolder), false, assets::AssetChecks::Game);

	EXPECT_TRUE(recipes.problems().empty());
	EXPECT_EQ(recipes.size(), 1U);
	EXPECT_EQ(recipes.getRecipesForStation("Test_Bench").size(), 1U);
	axe = recipes.getRecipe("Recipe_TestAxe");
	ASSERT_NE(axe, nullptr);
	ASSERT_EQ(axe->inputs.size(), 2U);
	EXPECT_EQ(axe->inputs[0].items, std::vector<uint32_t>{reg.getDefNameId("Test_Stone")});
	EXPECT_EQ(axe->inputs[1].items, std::vector<uint32_t>{reg.getDefNameId("Test_Stick")});
	EXPECT_EQ(reg.getDefName(axe->inputs[0].items.front()), "Test_Stone");
	ASSERT_EQ(axe->outputs.size(), 1U);
	EXPECT_EQ(reg.getDefName(axe->outputs[0].defNameId), "Test_Axe");
	EXPECT_EQ(reg.getDefName(axe->stationDefNameId), "Test_Bench");

	std::filesystem::remove_all(definitionFolder.root / "Test_Stick");
	loadAssetSystem(sourcesOf(definitionFolder, recipeFolder), false, assets::AssetChecks::Game);
	EXPECT_EQ(recipes.size(), 0U);
	EXPECT_EQ(
		recipes.problems(),
		std::vector<std::string>{"Axe.xml: <RecipeDef defName=\"Recipe_TestAxe\"> input thing \"Test_Stick\" names no definition"}
	);

	recipes.clear();
	reg.clear();
}

// A recipe file with a mistake names it by its path under the recipes folder and the <RecipeDef>, and the
// recipes load nothing, the good files included.
TEST(AssetBootstrapTest, RecipeMistakesNameTheFileAndTheRecipeAndLoadNoRecipes) {
	auto& definitions = AssetRegistry::Get();
	auto& recipes = RecipeRegistry::Get();
	definitions.clearDefinitions();
	for (const char* name : {"Test_Stone", "Test_Stick", "Test_Bench", "Test_Axe"}) {
		AssetDefinition definition;
		definition.defName = name;
		definitions.registerTestDefinition(std::move(definition));
	}
	const auto problemsWith = [&recipes](const std::string& outputs, const std::string& body) {
		const TempAssetFolder folder;
		writeAxeRecipe(folder);
		folder.write("tools/Bad.xml", "<RecipeDef><defName>Recipe_Bad</defName><outputs>" + outputs + "</outputs>" + body + "</RecipeDef>");
		EXPECT_FALSE(recipes.loadRecipesFromFolder(folder.root));
		EXPECT_EQ(recipes.size(), 0U);
		return recipes.problems();
	};
	const auto problemsFor = [&problemsWith](const std::string& body) {
		return problemsWith("<output thing=\"Test_Axe\"/>", body);
	};
	const auto onlyProblem = [](const std::string& problem) {
		return std::vector<std::string>{"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\"> " + problem};
	};

	EXPECT_EQ(problemsFor(""), std::vector<std::string>{"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\"> workAmount is missing"});
	EXPECT_EQ(
		problemsFor("<workAmount>lots</workAmount>"),
		std::vector<std::string>{"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\"> workAmount must be a number, got \"lots\""}
	);
	EXPECT_EQ(
		problemsFor("<workAmount>-5</workAmount>"),
		std::vector<std::string>{
			"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\"> workAmount must be a number of work ticks, 0 or more, got \"-5\""
		}
	);
	EXPECT_EQ(
		problemsFor("<workAmount> 90 </workAmount><time>3</time>"),
		std::vector<std::string>{"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\">: unknown element <time>"}
	) << "element text is trimmed, so only the unknown element is a mistake";

	const std::string work = "<workAmount>90</workAmount>";
	EXPECT_EQ(
		problemsWith("<output thing=\"Test_Axe\" count=\"eight\"/>", work),
		onlyProblem("<output> 1 count must be a whole number, got \"eight\"")
	);
	EXPECT_EQ(
		problemsWith("<output thing=\"Test_Axe\" count=\"8x\"/>", work), onlyProblem("<output> 1 count must be a whole number, got \"8x\"")
	);
	EXPECT_EQ(
		problemsWith("<output thing=\"Test_Axe\" count=\"0\"/>", work),
		onlyProblem("<output> 1 count must be a whole number, 1 or more, got \"0\"")
	);
	EXPECT_EQ(problemsFor(work + "<innate>ture</innate>"), onlyProblem("innate must be true or false, got \"ture\""));
	EXPECT_EQ(problemsWith("<output thing=\"Test_Wod\"/>", work), onlyProblem("output thing \"Test_Wod\" names no definition"));

	AssetDefinition bush;
	bush.defName = "Test_Bush";
	bush.capabilities.harvestable = HarvestableCapability{};
	bush.capabilities.harvestable->yieldDefName = "Test_Twig";
	definitions.registerTestDefinition(std::move(bush));
	definitions.registerSyntheticDefinition("Test_Shore", 0);
	ASSERT_NE(definitions.getDefNameId("Test_Twig"), 0U) << "an undefined yield is interned";
	EXPECT_EQ(
		problemsWith("<output thing=\"Test_Twig\"/>", work + "<station>Test_Shore</station>"),
		(std::vector<std::string>{
			"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\"> output thing \"Test_Twig\" names no definition",
			"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\"> station \"Test_Shore\" names no definition"
		})
	) << "an interned yield and a synthetic name have no definition";
	EXPECT_EQ(
		problemsFor(work + "<inputs><input thing=\"Wod\"/></inputs><station>Test_Bnch</station>"),
		(std::vector<std::string>{
			"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\"> input thing \"Wod\" names no definition",
			"tools/Bad.xml: <RecipeDef defName=\"Recipe_Bad\"> station \"Test_Bnch\" names no definition"
		})
	);

	AssetDefinition table;
	table.defName = "Test_Table";
	table.parts = std::make_shared<const PartsAsset>(PartsAsset{});
	definitions.registerTestDefinition(std::move(table));
	{
		const TempAssetFolder twice;
		for (const char* name : {"Recipe_OneTable", "Recipe_TwoTable"}) {
			twice.write(
				std::string(name) + ".xml",
				"<RecipeDef><defName>" + std::string(name) + "</defName><outputs><output thing=\"Test_Table\"/></outputs>" + work + "</RecipeDef>"
			);
		}
		EXPECT_FALSE(recipes.loadRecipesFromFolder(twice.root));
		EXPECT_EQ(
			recipes.problems(),
			std::vector<std::string>{"Recipe_TwoTable.xml: <RecipeDef defName=\"Recipe_TwoTable\"> makes \"Test_Table\", as \"Recipe_OneTable\" "
									 "does: a placeable item has one recipe"}
		);
	}

	const TempAssetFolder folder;
	writeAxeRecipe(folder);
	folder.write(
		"Spot.xml",
		"<RecipeDef><defName>Recipe_Spot</defName><station>none</station><outputs><output thing=\"Test_Bench\"/></outputs>" + work +
			"<innate>true</innate></RecipeDef>"
	);
	ASSERT_TRUE(recipes.loadRecipesFromFolder(folder.root)) << recipes.problems().front();
	const RecipeDef* spot = recipes.getRecipe("Recipe_Spot");
	ASSERT_NE(spot, nullptr);
	EXPECT_TRUE(spot->innate);
	EXPECT_EQ(spot->outputs[0].count, 1U) << "a count left out is one";
	EXPECT_FALSE(recipes.getRecipe("Recipe_TestAxe")->innate) << "innate left out is false";
	EXPECT_EQ(recipes.getInnateRecipes(), std::vector<const RecipeDef*>{spot});
	recipes.clear();
	definitions.clearDefinitions();
}

// An input that takes any of a group takes its carried materials, and every way it can be wrong names the recipe.
TEST(AssetBootstrapTest, ARecipeTakesAnyMaterialOfAGroup) {
	auto& definitions = AssetRegistry::Get();
	auto& recipes = RecipeRegistry::Get();
	definitions.clearDefinitions();
	const auto material = [&](const std::string& name, const std::string& group, bool carried, bool colored) {
		AssetDefinition definition;
		definition.defName = name;
		definition.label = name;
		definition.placement.groups = {group};
		definition.itemProperties = ItemProperties{};
		if (colored) {
			definition.itemProperties->color.emplace();
		}
		if (carried) {
			definition.capabilities.carryable = CarryableCapability{1};
		}
		definitions.registerTestDefinition(std::move(definition));
	};
	material("Test_Reed", "test-cloth", true, true);
	material("Test_Wool", "test-cloth", true, true);
	material("Test_Uniform", "test-cloth", false, true);
	material("Test_Rag", "test-cloth", true, false);
	material("Test_Hide", "leather", true, true);
	material("Test_Uniform", "uniforms", false, true);
	material("Test_Thread", "thread", true, false);
	auto garment = std::make_shared<GarmentDef>();
	garment->materialGroup = "test-cloth";
	AssetDefinition shirt;
	shirt.defName = "Test_Shirt";
	shirt.garment = std::move(garment);
	definitions.registerTestDefinition(std::move(shirt));

	const auto load = [&recipes](const std::string& inputs, const std::string& output = "Test_Reed") {
		const TempAssetFolder folder;
		folder.write(
			"Sew.xml", "<RecipeDef><defName>Recipe_Sew</defName><inputs>" + inputs + "</inputs><outputs><output thing=\"" + output +
						   "\"/></outputs><workAmount>90</workAmount></RecipeDef>"
		);
		static_cast<void>(recipes.loadRecipesFromFolder(folder.root));
		return recipes.problems();
	};
	const auto onlyProblem = [](const std::string& problem) {
		return std::vector<std::string>{"Sew.xml: <RecipeDef defName=\"Recipe_Sew\">" + problem};
	};
	EXPECT_EQ(load("<input group=\"silk\"/>"), onlyProblem(" input group \"silk\" names no group"));
	EXPECT_EQ(load("<input group=\"uniforms\"/>"), onlyProblem(" input group \"uniforms\" has no material a colonist can carry"));
	EXPECT_EQ(load("<input group=\"thread\"/>"), onlyProblem(" input group \"thread\" has no material a colonist can carry"));
	EXPECT_EQ(load("<input group=\"\"/>").size(), 1U);
	EXPECT_EQ(load("<input thing=\"Test_Reed\" group=\"test-cloth\"/>").size(), 1U);
	EXPECT_EQ(
		load("<input group=\"test-cloth\"/><input group=\"leather\"/>"),
		onlyProblem(" takes any of \"test-cloth\" and any of \"leather\": a recipe has one group")
	);
	EXPECT_EQ(
		load("<input thing=\"Test_Hide\"/>", "Test_Shirt"),
		onlyProblem(" makes the garment \"Test_Shirt\" from no material of its group \"test-cloth\"")
	);

	ASSERT_EQ(load("<input thing=\"Test_Reed\" count=\"2\"/><input thing=\"Test_Hide\"/><input group=\"test-cloth\" count=\"4\"/>", "Test_Shirt"),
			  std::vector<std::string>{});
	const RecipeDef& sew = *recipes.getRecipe("Recipe_Sew");
	const uint32_t	 reed = definitions.getDefNameId("Test_Reed");
	const uint32_t	 wool = definitions.getDefNameId("Test_Wool");
	const uint32_t	 hide = definitions.getDefNameId("Test_Hide");
	ASSERT_NE(sew.choice(), nullptr);
	EXPECT_EQ(sew.choice()->items, (std::vector<uint32_t>{reed, wool})) << "by name";
	EXPECT_EQ(sew.outputs[0].madeOf, 2U) << "the cloth there is a choice of";
	EXPECT_EQ(RecipeRegistry::labelOf(*sew.choice()), "Any Test Cloth");
	EXPECT_EQ(RecipeRegistry::labelOf(sew.inputs[1]), "Test_Hide");
	EXPECT_EQ(sew.countOf(reed, reed), 6U) << "its own line and the choice";
	EXPECT_EQ(sew.countOf(reed, wool), 2U);
	EXPECT_EQ(sew.countOf(wool, 0), 0U) << "nothing is settled";
	EXPECT_FALSE(sew.isSettledBy(0));

	// Known by any one cloth, and a second cloth is no news.
	std::vector<uint32_t> known{hide, reed};
	const auto			  knows = [&known](uint32_t item) { return std::ranges::find(known, item) != known.end(); };
	EXPECT_TRUE(sew.isUnlockedBy(reed, knows));
	known.push_back(wool);
	EXPECT_FALSE(sew.isUnlockedBy(wool, knows));
	known = {hide, wool};
	EXPECT_FALSE(sew.isUnlockedBy(wool, knows)) << "the reed its first line names isn't known";

	recipes.clear();
	definitions.clearDefinitions();
}

// A load that fails early must leave the validation report reflecting the failure
// (not stale/empty), so an async splash can reliably gate on it.
TEST(AssetRegistryAsyncTest, MissingFolderRecordsValidationError) {
	auto& reg = AssetRegistry::Get();
	reg.clear();

	const size_t loaded = reg.loadDefinitionsFromFolder("__no_such_assets_folder__", assets::AssetChecks::Game);
	EXPECT_EQ(loaded, 0U);
	EXPECT_GT(reg.getValidationReport().errorCount(), 0);

	reg.clear();
}

// Capability bitmask must cover ALL 9 capability types, including Storage at bit 8 and Craftable
// at bit 7 -- both overflow a uint8_t and were dropped before the mask widened to uint16_t and
// kCapabilityTypeCount went 7 -> 9. This guards the widening directly: if getCapabilityMask ever
// narrows back to uint8_t, the Storage bit vanishes and this test fails (the indirect storage-haul
// tests would all still pass, so the bug would otherwise slip through).
TEST(AssetRegistryCapabilityTest, MaskCoversStorageAndCraftableHighBits) {
	auto& reg = AssetRegistry::Get();
	reg.clearDefinitions();

	AssetDefinition def;
	def.defName = "Test_StorageCraftable";
	def.label = "Test Storage Craftable";
	def.category = ItemCategory::Furniture;
	def.capabilities.storage = StorageCapability{};		// bit 8 -- overflows uint8_t
	def.capabilities.craftable = CraftableCapability{}; // bit 7 -- also fixed by the count bump
	reg.registerTestDefinition(std::move(def));

	const uint32_t id = reg.getDefNameId("Test_StorageCraftable");
	ASSERT_NE(id, 0u) << "the def must get a non-zero interning id";

	const uint16_t mask = reg.getCapabilityMask(id);
	const uint16_t storageBit = static_cast<uint16_t>(1u << static_cast<size_t>(CapabilityType::Storage));
	const uint16_t craftableBit = static_cast<uint16_t>(1u << static_cast<size_t>(CapabilityType::Craftable));
	EXPECT_NE(mask & storageBit, 0) << "Storage (bit 8) must survive in the widened mask";
	EXPECT_NE(mask & craftableBit, 0) << "Craftable (bit 7) must survive in the widened mask";
	EXPECT_TRUE(reg.hasCapability(id, CapabilityType::Storage)) << "hasCapability must see Storage at bit 8";
	EXPECT_TRUE(reg.hasCapability(id, CapabilityType::Craftable)) << "hasCapability must see Craftable at bit 7";

	reg.clearDefinitions();
}

// A storage container holds the categories its definition lists, and every category only when it has no list. A
// list the loader can't read whole (a misspelt element, a category that isn't one, an empty or second list) is a
// load error, never a container that holds everything.
TEST(AssetRegistryCapabilityTest, AStorageContainerHoldsTheCategoriesItsDefinitionLists) {
	auto&				  reg = AssetRegistry::Get();
	const TempAssetFolder folder;
	const auto			  container = [&folder](const std::string& name, const std::string& storage) {
		   folder.write(
			   name + "/" + name + ".xml",
			   "<AssetDefinitions><AssetDef><defName>" + name + "</defName><assetType>simple</assetType><capabilities><storage>" + storage +
				   "</storage></capabilities></AssetDef></AssetDefinitions>"
		   );
	};
	container("ToolRack", "<acceptedCategories><category>Tool</category></acceptedCategories><capacity>20</capacity>");
	container("Chest", "<acceptedCategories><category>RawMaterial</category><category>Food</category></acceptedCategories>");
	container("Sack", "<capacity>5</capacity>");
	container("Misspelt", "<acceptsCategories><category>Tool</category></acceptsCategories>");
	container("Misfiled", "<acceptedCategories><category>Tools</category></acceptedCategories>");
	container("Capitalised", "<acceptedCategories><Category>Tool</Category></acceptedCategories>");
	container("Mixed", "<acceptedCategories><category>Tool</category><item>Wood</item></acceptedCategories>");
	container("Emptied", "<acceptedCategories/>");
	container(
		"Doubled",
		"<acceptedCategories><category>Tool</category></acceptedCategories><acceptedCategories><category>Food</category></"
		"acceptedCategories>"
	);

	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(folder.root.string(), AssetChecks::Game);
	const auto storageOf = [&reg](const char* name) {
		const AssetDefinition* def = reg.getDefinition(name);
		return def != nullptr && def->capabilities.storage.has_value() ? *def->capabilities.storage : StorageCapability{};
	};
	const auto storageErrors = [&reg](const std::string& name) {
		std::vector<std::string> messages;
		for (const ValidationIssue& issue : reg.getValidationReport().issues) {
			if (issue.severity == Severity::Error && issue.defName == name && issue.field == "storage") {
				messages.push_back(issue.message);
			}
		}
		return messages;
	};

	EXPECT_EQ(storageOf("ToolRack").categories(), (std::vector<ItemCategory>{ItemCategory::Tool, ItemCategory::Waste}));
	EXPECT_EQ(storageOf("ToolRack").maxCapacity, 20U);
	EXPECT_TRUE(storageOf("ToolRack").holds(ItemCategory::Tool));
	EXPECT_FALSE(storageOf("ToolRack").holds(ItemCategory::RawMaterial));
	EXPECT_EQ(storageOf("Chest").categories(), (std::vector<ItemCategory>{ItemCategory::RawMaterial, ItemCategory::Food, ItemCategory::Waste}));
	EXPECT_EQ(
		storageOf("Sack").categories(),
		(std::vector<ItemCategory>{
			ItemCategory::RawMaterial, ItemCategory::Food, ItemCategory::Tool, ItemCategory::Furniture, ItemCategory::Clothing,
			ItemCategory::Waste
		})
	);
	EXPECT_FALSE(storageOf("Sack").holds(ItemCategory::None));
	EXPECT_TRUE(reg.getDefinition("Sack")->capabilities.storageHolds(ItemCategory::Food));
	EXPECT_FALSE(reg.getDefinition("ToolRack")->capabilities.storageHolds(ItemCategory::Food));
	for (const char* fine : {"ToolRack", "Chest", "Sack"}) {
		EXPECT_TRUE(storageErrors(fine).empty()) << fine;
	}

	using Messages = std::vector<std::string>;
	EXPECT_EQ(storageErrors("Misspelt"), Messages{"<storage> has an unknown element <acceptsCategories>"});
	EXPECT_EQ(storageErrors("Misfiled"), Messages{"<storage> accepts an unknown category 'Tools' (RawMaterial, Food, Tool, Furniture, Clothing, Waste)"});
	const std::string noCategory = "<acceptedCategories> lists no <category>; a <storage> without the element holds every category";
	EXPECT_EQ(storageErrors("Capitalised"), (Messages{"<acceptedCategories> has an unknown element <Category>", noCategory}));
	EXPECT_EQ(storageErrors("Mixed"), Messages{"<acceptedCategories> has an unknown element <item>"});
	EXPECT_EQ(storageErrors("Emptied"), Messages{noCategory});
	EXPECT_EQ(storageErrors("Doubled"), Messages{"<storage> has more than one <acceptedCategories>"});

	reg.clearDefinitions();
}

namespace {

	// The yield index, worked out the slow way: every definition, asked whether it is harvestable.
	std::map<std::string, std::vector<uint32_t>> harvestablesByYieldScan(const AssetRegistry& reg) {
		std::map<std::string, std::vector<uint32_t>> byYield;
		for (const std::string& name : reg.getDefinitionNames()) {
			const AssetDefinition* def = reg.getDefinition(name);
			if (def != nullptr && def->capabilities.harvestable.has_value() && !def->capabilities.harvestable->yieldDefName.empty()) {
				byYield[def->capabilities.harvestable->yieldDefName].push_back(reg.getDefNameId(name));
			}
		}
		for (auto& [yield, ids] : byYield) {
			std::ranges::sort(ids);
		}
		return byYield;
	}

	void expectYieldIndexMatchesScan(const AssetRegistry& reg) {
		const auto byYield = harvestablesByYieldScan(reg);
		ASSERT_FALSE(byYield.empty()) << "the shipped library has harvestables";
		for (const auto& [yield, ids] : byYield) {
			const uint32_t yieldId = reg.getDefNameId(yield);
			if (yieldId != 0) {
				EXPECT_EQ(reg.harvestablesYielding(yieldId), ids) << yield;
			}
		}
		for (const std::string& name : reg.getDefinitionNames()) {
			EXPECT_EQ(reg.getDefinitionById(reg.getDefNameId(name)), reg.getDefinition(name)) << name;
		}
	}

} // namespace

// The yield index after a folder load, after clear(), and after a clear and a second load of the
// folder (what a reload through loadAssetSystem does to the definitions): each time it names exactly the harvestables yielding each item.
TEST(AssetRegistryYieldIndexTest, MatchesDefinitionsAcrossReload) {
	auto& reg = AssetRegistry::Get();
	reg.clear();
	ASSERT_TRUE(loadShipped(reg));
	expectYieldIndexMatchesScan(reg);
	const uint32_t someYield = reg.getDefNameId(harvestablesByYieldScan(reg).begin()->first);

	reg.clear();
	EXPECT_TRUE(reg.harvestablesYielding(someYield).empty()) << "clear() empties the index";
	EXPECT_EQ(reg.getDefinitionById(someYield), nullptr);

	ASSERT_TRUE(loadShipped(reg));
	expectYieldIndexMatchesScan(reg);

	reg.clear();
}

// A test definition registered again with another yield moves to that yield's list, and a yield
// registered after its harvestable still finds it.
TEST(AssetRegistryYieldIndexTest, ReregisteredDefinitionMovesToItsNewYield) {
	auto& reg = AssetRegistry::Get();
	reg.clearDefinitions();
	const auto registerDef = [&](const std::string& name, const std::string& yield) {
		AssetDefinition def;
		def.defName = name;
		if (!yield.empty()) {
			def.capabilities.harvestable = HarvestableCapability{};
			def.capabilities.harvestable->yieldDefName = yield;
		}
		reg.registerTestDefinition(std::move(def));
	};

	registerDef("Test_YieldA", "");
	registerDef("Test_YieldBush", "Test_YieldA");
	const uint32_t id = reg.getDefNameId("Test_YieldBush");
	const uint32_t yieldA = reg.getDefNameId("Test_YieldA");
	EXPECT_EQ(reg.harvestablesYielding(yieldA), std::vector<uint32_t>{id});
	registerDef("Test_YieldBush", "Test_YieldB");
	EXPECT_TRUE(reg.harvestablesYielding(yieldA).empty());
	registerDef("Test_YieldB", "");
	const uint32_t yieldB = reg.getDefNameId("Test_YieldB");
	EXPECT_EQ(reg.harvestablesYielding(yieldB), std::vector<uint32_t>{id}) << "filed before the yield was defined";
	EXPECT_EQ(reg.getDefinitionById(id), reg.getDefinition("Test_YieldBush"));

	reg.clearDefinitions();
	EXPECT_TRUE(reg.harvestablesYielding(yieldB).empty());
}

// A synthetic definition whose name was first interned as an undefined harvest yield keeps that id and
// takes its capabilities; a real definition's capabilities are not replaced by a synthetic registration.
TEST(AssetRegistryYieldIndexTest, ASyntheticDefinitionNamedAsAYieldTakesItsCapabilities) {
	auto& reg = AssetRegistry::Get();
	reg.clearDefinitions();
	AssetDefinition spring;
	spring.defName = "Test_Spring";
	spring.capabilities.harvestable = HarvestableCapability{};
	spring.capabilities.harvestable->yieldDefName = "Test_SynthWater";
	reg.registerTestDefinition(std::move(spring));
	const uint32_t interned = reg.getDefNameId("Test_SynthWater");
	ASSERT_NE(interned, 0U);
	ASSERT_EQ(reg.getCapabilityMask(interned), 0U);

	const auto	   drinkable = static_cast<uint16_t>(1U << static_cast<uint8_t>(CapabilityType::Drinkable));
	const uint32_t id = reg.registerSyntheticDefinition("Test_SynthWater", drinkable);
	EXPECT_EQ(id, interned);
	EXPECT_TRUE(reg.hasCapability(id, CapabilityType::Drinkable));

	const uint32_t springId = reg.getDefNameId("Test_Spring");
	const uint16_t springMask = reg.getCapabilityMask(springId);
	EXPECT_EQ(reg.registerSyntheticDefinition("Test_Spring", drinkable), springId);
	EXPECT_EQ(reg.getCapabilityMask(springId), springMask) << "a real definition keeps its own capabilities";

	reg.clearDefinitions();
}

// Placement's workers look names up with no lock, so the shore has its id before there is anything to place.
TEST(AssetRegistryInternTest, LoadingDefinitionsRegistersTheShore) {
	AssetRegistry&				   reg = AssetRegistry::Get();
	const test_support::TempFolder folder("shore-definition");
	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(folder.path().string(), AssetChecks::Game);
	const uint32_t shore = reg.getDefNameId("Terrain_Shore");
	EXPECT_NE(shore, 0U);
	EXPECT_TRUE(reg.hasCapability(shore, CapabilityType::Drinkable));
	EXPECT_TRUE(reg.hasCapability(shore, CapabilityType::Washable));
	EXPECT_EQ(reg.shoreDefNameId(), shore);
	reg.clearDefinitions();
}

// A placed entity holds its name's id in sixteen bits.
TEST(AssetRegistryInternTest, MoreNamesThanAPlacedEntityCanHoldIsAnError) {
	AssetRegistry&				   reg = AssetRegistry::Get();
	const test_support::TempFolder folder("too-many-names");
	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(folder.path().string(), AssetChecks::Game);
	const int  before = reg.getValidationReport().errorCount();
	const auto addNames = [&reg](uint32_t from, uint32_t to) {
		for (uint32_t id = from; id <= to; ++id) {
			ASSERT_EQ(reg.registerSyntheticDefinition("Test_Name" + std::to_string(id), 0), id);
		}
	};
	addNames(reg.shoreDefNameId() + 1, 65'535);
	EXPECT_EQ(reg.getValidationReport().errorCount(), before);
	addNames(65'536, 65'540);
	EXPECT_EQ(reg.getValidationReport().errorCount(), before + 1);
	reg.clearDefinitions();
	reg.loadDefinitionsFromFolder(folder.path().string(), AssetChecks::Game); // its report without the error
	reg.clearDefinitions();
}

// Id 0 is "none" to everything that reads an id, so no first registration into an empty table may take it.
TEST(AssetRegistryInternTest, AFirstSyntheticDefinitionDoesNotTakeTheInvalidId) {
	AssetRegistry& reg = AssetRegistry::Get();
	for (void (AssetRegistry::*empty)() : {&AssetRegistry::clear, &AssetRegistry::clearDefinitions}) {
		(reg.*empty)();
		EXPECT_EQ(reg.registerSyntheticDefinition("Test_Shore", 0), 1U);
		EXPECT_EQ(reg.getDefName(0), "");
	}
	reg.clearDefinitions();
}
