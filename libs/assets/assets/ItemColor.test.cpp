// Tests for what an item's XML says of the things made from it: <color>, its colour and what that is called, and <effect>,
// how it shifts a garment's effects.

#include "assets/AssetRegistry.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <string>

using namespace assets;

TEST(ItemColor, IsHexWithANameAndAnythingElseIsALoadErrorNamingTheFile) {
	const TempAssetFolder folder;
	const auto writeCloth = [&](const std::string& name, const std::string& color) {
		folder.write(
			name + "/" + name + ".xml",
			"<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>" + name +
				"</defName><assetType>simple</assetType><item>" + color + "</item></AssetDef></AssetDefinitions>"
		);
	};
	writeCloth("Blue", "<color name=\"Ink\">#102030</color>");
	writeCloth("Plain", "");
	writeCloth("Named", "<color name=\"Ink\">blue</color>");
	writeCloth("Blank", "<color/>");
	writeCloth("Nameless", "<color>#102030</color>");
	writeCloth("Spaces", "<color name=\"  \">#102030</color>");

	auto& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.loadDefinitionsFromFolder(folder.root.string(), AssetChecks::Game);

	const auto colorOf = [&](const char* name) { return registry.getDefinition(name)->itemProperties->color; };
	ASSERT_TRUE(colorOf("Blue").has_value());
	EXPECT_NEAR(colorOf("Blue")->value.b, 48.0F / 255.0F, 1.0e-4F);
	EXPECT_EQ(colorOf("Blue")->name, "Ink");
	EXPECT_FALSE(colorOf("Plain").has_value());

	const auto& issues = registry.getValidationReport().issues;
	for (const std::string name : {"Named", "Blank", "Nameless", "Spaces"}) {
		EXPECT_FALSE(colorOf(name.c_str()).has_value()) << name;
		EXPECT_EQ(std::ranges::count_if(issues, [&](const ValidationIssue& issue) {
			return issue.severity == Severity::Error && issue.defName == name && issue.field == "color" &&
				   issue.message.find(name + ".xml") != std::string::npos;
		}), 1) << name;
	}
	EXPECT_EQ(std::ranges::count_if(issues, [](const ValidationIssue& issue) { return issue.field == "color"; }), 4);
	registry.clearDefinitions();
}

TEST(ItemEffect, IsANameAndAFactorAndAnythingElseIsALoadError) {
	const TempAssetFolder folder;
	const auto			  writeCloth = [&](const std::string& name, const std::string& effect) {
		   folder.write(
			   name + "/" + name + ".xml",
			   "<AssetDefinitions><AssetDef><defName>" + name + "</defName><assetType>simple</assetType><item>" + effect +
				   "</item></AssetDef></AssetDefinitions>"
		   );
	};
	writeCloth("Wool", "<effect name=\"warmth\" factor=\"1.5\"/>");
	writeCloth("Nameless", "<effect factor=\"1.5\"/>");
	writeCloth("Below", "<effect name=\"warmth\" factor=\"-1\"/>");
	writeCloth("Blank", "<effect name=\"warmth\"/>");
	writeCloth("Twice", "<effect name=\"warmth\" factor=\"2\"/><effect name=\"warmth\" factor=\"3\"/>");

	auto& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.loadDefinitionsFromFolder(folder.root.string(), AssetChecks::Game);
	const auto effectsOf = [&](const char* name) { return registry.getDefinition(name)->itemProperties->effectFactors; };
	ASSERT_EQ(effectsOf("Wool").size(), 1U);
	EXPECT_EQ(effectsOf("Wool")[0].name, "warmth");
	EXPECT_FLOAT_EQ(effectsOf("Wool")[0].factor, 1.5F);
	ASSERT_EQ(effectsOf("Twice").size(), 1U);
	EXPECT_FLOAT_EQ(effectsOf("Twice")[0].factor, 2.0F);
	const auto& issues = registry.getValidationReport().issues;
	EXPECT_EQ(std::ranges::count(issues, std::string("Twice"), &ValidationIssue::defName), 1);
	for (const std::string name : {"Nameless", "Below", "Blank"}) {
		EXPECT_TRUE(effectsOf(name.c_str()).empty()) << name;
		EXPECT_EQ(std::ranges::count_if(issues, [&](const ValidationIssue& issue) { return issue.defName == name && issue.field == "effect"; }), 1) << name;
	}
	registry.clearDefinitions();
}

// A cloth's colour is written once: its script draws it in the item's.
TEST(ItemColor, AProceduralItemsScriptIsGivenItAndItsParamsCannotNameAnother) {
	const TempAssetFolder folder;
	const auto			  writeCloth = [&](const std::string& name, const std::string& params) {
		   folder.write(name + "/draw.lua", R"(lib.shape.emit(lib.shape.polygon({ 0, 1, 0 }, { 0, 0, 1 }), lib.color.hex("color", "#FFFFFF"), 1))");
		   folder.write(
			   name + "/" + name + ".xml", "<AssetDefinitions><AssetDef><defName>" + name +
											   "</defName><assetType>procedural</assetType><generator><scriptPath>draw.lua</scriptPath>" + params +
											   "</generator><item><color name=\"Ink\">#102030</color></item></AssetDef></AssetDefinitions>"
		   );
	};
	writeCloth("Once", "");
	writeCloth("Twice", "<params><color>#405060</color></params>");

	auto& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.setSharedScriptsPath(test_support::repoRoot() / "assets" / "shared" / "scripts");
	registry.loadDefinitionsFromFolder(folder.root.string(), AssetChecks::Game);
	GeneratedAsset drawn;
	ASSERT_TRUE(registry.generateAsset("Once", 1, drawn));
	ASSERT_EQ(drawn.paths.size(), 1U);
	EXPECT_NEAR(drawn.paths[0].fillColor.b, 48.0F / 255.0F, 1.0e-4F);
	const auto& issues = registry.getValidationReport().issues;
	EXPECT_EQ(std::ranges::count_if(issues, [](const ValidationIssue& issue) { return issue.field == "color" && issue.defName == "Twice"; }), 1);
	EXPECT_EQ(std::ranges::count_if(issues, [](const ValidationIssue& issue) { return issue.field == "color"; }), 1);
	registry.setSharedScriptsPath({});
	registry.clearDefinitions();
}
