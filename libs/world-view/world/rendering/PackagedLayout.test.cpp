#include "world/rendering/PackagedLayout.h"

#include "assets/AssetRegistry.h"
#include "assets/PartsAsset.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <cmath>
#include <filesystem>

using namespace worldview;

// The crate is a parts item, so it is drawn at any turn, and at every turn it stands within the ground a packaged
// entity is given: the circle drops and other crates keep clear of.
TEST(PackagedLayout, TheCrateIsAPartsItemWithinItsGroundAtEveryTurn) {
	const std::filesystem::path folder = test_support::repoRoot() / "assets" / "world" / "ui" / "PackagingCrate";
	ASSERT_TRUE(std::filesystem::exists(folder)) << folder.string();
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	registry.clear();
	registry.loadDefinitionsFromFolder(folder.string(), assets::AssetChecks::Authoring);
	const assets::AssetDefinition* crate = registry.getDefinition(kCrateDefName);
	ASSERT_TRUE(crate != nullptr && crate->parts != nullptr);
	EXPECT_TRUE(registry.getValidationReport().issues.empty());
	EXPECT_GT(crate->parts->bodyTopMeters, 0.0F);
	for (const auto& footprint : crate->parts->placedFootprints) {
		for (const glm::vec2& corner : footprint) {
			EXPECT_LE(std::hypot(corner.x, corner.y), kPackagedFootprintRadius);
		}
	}
	EXPECT_EQ(packagedFootprintCenter({2.0F, 5.0F}), (glm::vec2{2.0F, 5.0F - kCrateHeight * 0.5F}));
	const uint32_t templateId = packagedCrateTemplate();
	EXPECT_NE(registry.stripLayout(templateId, kGroundCrateTurnQuanta), nullptr);
	registry.clear();
}
