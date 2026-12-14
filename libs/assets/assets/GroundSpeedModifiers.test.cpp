#include "assets/GroundSpeedModifiers.h"

#include "assets/AssetRegistry.h"
#include "assets/AssetValidator.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace assets;

namespace {

	float modifierOf(const world::SurfaceSpeedModifiers& modifiers, world::Surface surface) {
		return modifiers[static_cast<std::size_t>(surface)];
	}

	void writeGround(const std::filesystem::path& root, const std::string& defName, const std::string& surface, const std::string& speed) {
		const std::filesystem::path folder = root / defName;
		std::filesystem::create_directories(folder);
		std::ofstream(folder / "gen.lua") << "-- empty\n";
		std::ofstream(folder / (defName + ".xml"))
			<< "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>" << defName << "</defName><role>ground</role>"
			<< "<assetType>procedural</assetType><generator><scriptPath>gen.lua</scriptPath></generator><surface>" << surface
			<< "</surface><speedModifier>" << speed << "</speedModifier></AssetDef></AssetDefinitions>";
	}

} // namespace

// Two defs painting one surface resolve to the last by name, as the ground bank paints them; a surface no def paints and a
// modifier that is not a positive number both walk at 1.
TEST(GroundSpeedModifiersTest, DuplicatesTakeTheLastNameAndMissingOrBadValuesWalkAtOne) {
	const test_support::TempFolder temporary{"ground-speed"};
	writeGround(temporary.path(), "Ground_SandB", "Sand", "0.9");
	writeGround(temporary.path(), "Ground_SandA", "Sand", "0.7");
	writeGround(temporary.path(), "Ground_Mud", "Mud", "0");
	writeGround(temporary.path(), "Ground_Snow", "Snow", "-0.5");
	writeGround(temporary.path(), "Ground_Rock", "Rock", "inf");
	writeGround(temporary.path(), "Ground_Dirt", "Dirt", "nan");
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.loadDefinitionsFromFolder(temporary.path().string(), AssetChecks::Game);
	// The validator reports what this test breaks on purpose and nothing else: the four bad modifiers, the
	// Sand def the validator visits second (directory order, so either), and the four grasses no def paints.
	// The resolver sorts names itself, so the pace below does not depend on that order.
	int badModifiers = 0;
	int duplicates = 0;
	int unpainted = 0;
	for (const ValidationIssue& issue : registry.getValidationReport().issues) {
		if (issue.severity != Severity::Error) {
			continue;
		}
		if (issue.field == "speedModifier") {
			++badModifiers;
		} else if (issue.field == "surface" && (issue.defName == "Ground_SandA" || issue.defName == "Ground_SandB")) {
			++duplicates;
		} else if (issue.field == "surface" && issue.defName.empty()) {
			++unpainted;
		} else {
			ADD_FAILURE() << issue.defName << " " << issue.field << ": " << issue.message;
		}
	}
	EXPECT_EQ(badModifiers, 4);
	EXPECT_EQ(duplicates, 1);
	EXPECT_EQ(unpainted, 4);

	const world::SurfaceSpeedModifiers modifiers = groundSpeedModifiers(registry);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::Sand), 0.9F) << "Ground_SandB, the last by name";
	EXPECT_EQ(modifierOf(modifiers, world::Surface::Grass), 1.0F) << "no def paints Grass";
	EXPECT_EQ(modifierOf(modifiers, world::Surface::Mud), 1.0F);
	EXPECT_EQ(modifierOf(modifiers, world::Surface::Snow), 1.0F);
	EXPECT_EQ(modifierOf(modifiers, world::Surface::Rock), 1.0F);
	EXPECT_EQ(modifierOf(modifiers, world::Surface::Dirt), 1.0F);
	registry.clearDefinitions();
}

TEST(GroundSpeedModifiersTest, ShippedGroundsWalkAtTheirPaces) {
	AssetRegistry& registry = AssetRegistry::Get();
	registry.clearDefinitions();
	registry.setSharedScriptsPath(test_support::repoRoot() / "assets" / "shared" / "scripts");
	registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / "ground").string(), AssetChecks::Game);
	EXPECT_EQ(registry.getValidationReport().errorCount(), 0);

	const world::SurfaceSpeedModifiers modifiers = groundSpeedModifiers(registry);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::Rock), 1.05F);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::Dirt), 1.0F);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::GrassShort), 0.97F);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::Grass), 0.95F);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::GrassMeadow), 0.92F);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::GrassTall), 0.88F);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::Sand), 0.75F);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::Snow), 0.65F);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::Mud), 0.55F);
	registry.clearDefinitions();
	registry.setSharedScriptsPath({});
}
