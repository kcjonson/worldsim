#include "StorageConfiguration.h"

#include <gtest/gtest.h>

namespace ecs::test {

TEST(StorageConfigurationTests, SetRuleReplacesTheRuleForTheSameItem) {
	StorageConfiguration config;
	config.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 3});
	EXPECT_EQ(config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 200}), 0U);
	EXPECT_EQ(config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 800}), 1U);

	ASSERT_EQ(config.getRuleCount(), 2U);
	EXPECT_EQ(config.getMinAmountFor("Wood", assets::ItemCategory::RawMaterial), 800U);
	EXPECT_EQ(config.getMinAmountFor("Stone", assets::ItemCategory::RawMaterial), 3U);
}

TEST(StorageConfigurationTests, SetRuleReplacesAWildcardOnlyInItsOwnCategory) {
	StorageConfiguration config;
	config.setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 4});
	config.setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::Food});

	EXPECT_EQ(config.setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 9}), 1U);
	ASSERT_EQ(config.getRuleCount(), 2U);
	EXPECT_EQ(config.getMinAmountFor("Wood", assets::ItemCategory::RawMaterial), 9U);
	EXPECT_TRUE(config.acceptsItem("Berry", assets::ItemCategory::Food));
}

TEST(StorageConfigurationTests, AMinimumAboveTheMaximumCountsAsTheMaximum) {
	StorageConfiguration config;
	config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10, .maxAmount = 4});
	EXPECT_EQ(config.getMinAmountFor("Wood", assets::ItemCategory::RawMaterial), 4U);
	EXPECT_EQ(config.getNamedMinAmountFor("Wood", assets::ItemCategory::RawMaterial), 4U);

	config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10});
	EXPECT_EQ(config.getMinAmountFor("Wood", assets::ItemCategory::RawMaterial), 10U) << "no maximum";
}

} // namespace ecs::test
