#include "assets/GroundSpeedModifiers.h"

#include "assets/AssetRegistry.h"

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

// Two defs painting one surface resolve to the first by name, as paint does; a surface no def paints and a
// modifier that is not a positive number both walk at 1.
TEST(GroundSpeedModifiersTest, DuplicatesTakeTheFirstNameAndMissingOrBadValuesWalkAtOne) {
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

	const world::SurfaceSpeedModifiers modifiers = groundSpeedModifiers(registry);
	EXPECT_FLOAT_EQ(modifierOf(modifiers, world::Surface::Sand), 0.7F);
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
	registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / "ground").string(), AssetChecks::Game);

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
}
