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

class StorageItemRulesTest : public ::testing::Test {
  protected:
	static constexpr assets::ItemCategory kRaw = assets::ItemCategory::RawMaterial;
	static constexpr assets::ItemCategory kFood = assets::ItemCategory::Food;

	void expectValues(const std::string& item, StoragePriority priority, uint32_t minimum, uint32_t maximum) const {
		SCOPED_TRACE(item);
		EXPECT_TRUE(config.acceptsItem(item, kRaw));
		EXPECT_EQ(config.getPriorityFor(item, kRaw), priority);
		EXPECT_EQ(config.getMinAmountFor(item, kRaw), minimum);
		EXPECT_EQ(config.getMaxAmountFor(item, kRaw), maximum);
	}

	StorageConfiguration config = StorageConfiguration::createAcceptAll({kRaw, kFood});
};

TEST_F(StorageItemRulesTest, AnItemsRuleLeavesTheRestOfItsCategoryAlone) {
	config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::High, .minAmount = 5, .maxAmount = 40});
	expectValues("Wood", StoragePriority::High, 5, 40);
	expectValues("Stick", StoragePriority::Medium, 0, 0);
	ASSERT_NE(config.categoryRule(kRaw), nullptr);

	config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::Low, .minAmount = 2, .maxAmount = 9});
	expectValues("Wood", StoragePriority::High, 5, 40);
	expectValues("Stick", StoragePriority::Low, 2, 9);
}

TEST_F(StorageItemRulesTest, AnItemWithItsCategorysValuesFollowsTheCategoryWhicheverIsSetLast) {
	const StorageRule wood{.defName = "Wood", .category = kRaw, .priority = StoragePriority::High, .minAmount = 5, .maxAmount = 40};
	StorageRule		  raw = wood;
	raw.defName = "*";
	const auto expectFollows = [&] {
		EXPECT_TRUE(config.governingRule("Wood", kRaw)->isWildcard());
		EXPECT_EQ(config.getNamedMinAmountFor("Wood", kRaw), 0U);
		config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::Critical});
		expectValues("Wood", StoragePriority::Critical, 0, 0);
	};

	config.setRule(wood);
	EXPECT_FALSE(config.governingRule("Wood", kRaw)->isWildcard());
	config.setRule(raw);
	expectFollows();

	config.setRule(raw);
	config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::Low});
	EXPECT_EQ(config.setRule(wood), 1U) << "its own rule goes, and none takes its place";
	expectFollows();

	// One value apart is a rule of its own.
	for (const StorageRule& apart :
		 {StorageRule{.defName = "Wood", .category = kRaw, .priority = StoragePriority::Low},
		  StorageRule{.defName = "Wood", .category = kRaw, .priority = StoragePriority::Critical, .minAmount = 1},
		  StorageRule{.defName = "Wood", .category = kRaw, .priority = StoragePriority::Critical, .maxAmount = 1}}) {
		config.setRule(apart);
		EXPECT_FALSE(config.governingRule("Wood", kRaw)->isWildcard());
	}
}

TEST_F(StorageItemRulesTest, ARefusedItemIsNotTakenWhateverItsCategorysRuleBecomes) {
	config.setRule({.defName = "Stick", .category = kRaw, .priority = StoragePriority::High, .minAmount = 5});
	config.refuseItem("Stick", kRaw);
	config.refuseItem("Stick", kRaw);
	EXPECT_EQ(config.refusedItems.size(), 1U);
	config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::Critical, .minAmount = 8, .maxAmount = 9});

	EXPECT_FALSE(config.acceptsItem("Stick", kRaw));
	EXPECT_EQ(config.governingRule("Stick", kRaw), nullptr);
	EXPECT_EQ(config.getPriorityFor("Stick", kRaw), StoragePriority::Low);
	EXPECT_EQ(config.getMinAmountFor("Stick", kRaw), 0U);
	EXPECT_EQ(config.getNamedMinAmountFor("Stick", kRaw), 0U);
	EXPECT_EQ(config.getMaxAmountFor("Stick", kRaw), 0U);
	expectValues("Wood", StoragePriority::Critical, 8, 9);

	config.takeItem("Stick", kRaw);
	expectValues("Stick", StoragePriority::Critical, 8, 9);
	EXPECT_TRUE(config.governingRule("Stick", kRaw)->isWildcard()) << "taken again, it follows its category";

	config.refuseItem("Stick", kRaw);
	config.setRule({.defName = "Stick", .category = kRaw, .priority = StoragePriority::Low});
	expectValues("Stick", StoragePriority::Low, 0, 0);
}

TEST_F(StorageItemRulesTest, AnItemTakenWithoutItsCategoryStartsAtMediumUnlimited) {
	config.refuseCategory(kRaw);
	config.takeItem("Wood", kRaw);
	expectValues("Wood", StoragePriority::Medium, 0, 0);
	EXPECT_FALSE(config.acceptsItem("Stick", kRaw));
	EXPECT_EQ(config.categoryRule(kRaw), nullptr);

	config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::High});
	config.takeItem("Wood", kRaw);
	expectValues("Wood", StoragePriority::High, 0, 0);

	config.refuseItem("Wood", kRaw);
	EXPECT_FALSE(config.acceptsItem("Wood", kRaw));
	EXPECT_TRUE(config.refusedItems.empty()) << "nothing takes it to refuse";
}

TEST_F(StorageItemRulesTest, AWholeCategoryClearsItsItemsOwnRulesAndRefusals) {
	const auto setItems = [&] {
		config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::High, .minAmount = 3, .maxAmount = 30});
		config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::Low});
		config.refuseItem("Stick", kRaw);
		config.refuseItem("Berry", kFood);
	};
	setItems();
	config.takeCategory(kRaw);
	expectValues("Wood", StoragePriority::High, 3, 30);
	expectValues("Stick", StoragePriority::High, 3, 30);
	EXPECT_FALSE(config.acceptsItem("Berry", kFood)) << "another category's";

	setItems();
	config.refuseCategory(kRaw);
	EXPECT_FALSE(config.acceptsItem("Wood", kRaw));
	EXPECT_FALSE(config.acceptsItem("Stick", kRaw));
	EXPECT_TRUE(config.acceptsItem("Mushroom", kFood));
	EXPECT_FALSE(config.acceptsItem("Berry", kFood));

	config.takeCategory(kRaw);
	expectValues("Wood", StoragePriority::Medium, 0, 0);
	expectValues("Stick", StoragePriority::Medium, 0, 0);
}

TEST_F(StorageItemRulesTest, ACategorysRefusalsGoWithItsRule) {
	config.refuseItem("Stick", kRaw);
	config.refuseItem("Berry", kFood);
	config.removeRule(0);
	config.setRule({.defName = "*", .category = kRaw});
	EXPECT_TRUE(config.acceptsItem("Stick", kRaw));
	EXPECT_FALSE(config.acceptsItem("Berry", kFood));

	config.clear();
	EXPECT_FALSE(config.hasRules());
	EXPECT_TRUE(config.refusedItems.empty());
}

} // namespace ecs::test
