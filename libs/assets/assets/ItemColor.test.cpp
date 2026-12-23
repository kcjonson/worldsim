// Tests for an item's <color>: the colour of what is made from it and what that colour is called, as its XML gives them.

#include "assets/AssetRegistry.test.h"

#include <gtest/gtest.h>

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

	auto& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.loadDefinitionsFromFolder(folder.root.string(), AssetChecks::Game);

	const auto colorOf = [&](const char* name) { return registry.getDefinition(name)->itemProperties->color; };
	ASSERT_TRUE(colorOf("Blue").has_value());
	EXPECT_NEAR(colorOf("Blue")->value.b, 48.0F / 255.0F, 1.0e-4F);
	EXPECT_EQ(colorOf("Blue")->name, "Ink");
	EXPECT_FALSE(colorOf("Plain").has_value());

	const auto& issues = registry.getValidationReport().issues;
	for (const std::string name : {"Named", "Blank", "Nameless"}) {
		EXPECT_FALSE(colorOf(name.c_str()).has_value()) << name;
		EXPECT_EQ(std::ranges::count_if(issues, [&](const ValidationIssue& issue) {
			return issue.severity == Severity::Error && issue.defName == name && issue.field == "color" &&
				   issue.message.find(name + ".xml") != std::string::npos;
		}), 1) << name;
	}
	EXPECT_EQ(std::ranges::count_if(issues, [](const ValidationIssue& issue) { return issue.field == "color"; }), 3);
	registry.clearDefinitions();
}
