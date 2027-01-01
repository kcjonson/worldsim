#include "StorageConfiguration.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

namespace ecs::test {

TEST(StorageConfigurationTests, SetRuleReplacesTheRuleForTheSameItem) {
	StorageConfiguration config;
	config.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 3});
	EXPECT_EQ(config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 200}), 0U);
	EXPECT_EQ(config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 800}), 1U);

	ASSERT_EQ(config.getRuleCount(), 2U);
	EXPECT_EQ(config.governingRule("Wood", assets::ItemCategory::RawMaterial)->minAmount, 800U);
	EXPECT_EQ(config.governingRule("Stone", assets::ItemCategory::RawMaterial)->minAmount, 3U);
}

TEST(StorageConfigurationTests, SetRuleReplacesAWildcardOnlyInItsOwnCategory) {
	StorageConfiguration config = StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial, assets::ItemCategory::Food});
	config.setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 4});

	EXPECT_EQ(config.setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 9}), 1U);
	ASSERT_EQ(config.getRuleCount(), 2U);
	EXPECT_EQ(config.categoryValues(assets::ItemCategory::RawMaterial).minAmount, 9U);
	EXPECT_TRUE(config.acceptsItem("Berry", assets::ItemCategory::Food));
}

TEST(StorageConfigurationTests, AMinimumAboveTheMaximumCountsAsTheMaximum) {
	StorageConfiguration config;
	config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10, .maxAmount = 4});
	EXPECT_EQ(config.governingRule("Wood", assets::ItemCategory::RawMaterial)->keptMinimum(), 4U);

	config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10});
	EXPECT_EQ(config.governingRule("Wood", assets::ItemCategory::RawMaterial)->keptMinimum(), 10U) << "no maximum";
}

class StorageItemRulesTest : public ::testing::Test {
  protected:
	static constexpr assets::ItemCategory kRaw = assets::ItemCategory::RawMaterial;
	static constexpr assets::ItemCategory kFood = assets::ItemCategory::Food;

	/// The priority `item` goes by, and the numbers of its own.
	void expectValues(const std::string& item, StoragePriority priority, uint32_t minimum, uint32_t maximum) const {
		SCOPED_TRACE(item);
		const StorageRule* rule = config.governingRule(item, kRaw);
		ASSERT_NE(rule, nullptr);
		EXPECT_EQ(config.getPriorityFor(item, kRaw), priority);
		EXPECT_EQ(rule->isWildcard() ? 0U : rule->minAmount, minimum);
		EXPECT_EQ(rule->isWildcard() ? 0U : rule->maxAmount, maximum);
	}

	void expectCategory(StoragePriority priority, uint32_t minimum, uint32_t maximum) const {
		const StorageRule values = config.categoryValues(kRaw);
		EXPECT_EQ(values.priority, priority);
		EXPECT_EQ(values.minAmount, minimum);
		EXPECT_EQ(values.maxAmount, maximum);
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
	expectValues("Stick", StoragePriority::Low, 0, 0);
	expectCategory(StoragePriority::Low, 2, 9);
}

TEST_F(StorageItemRulesTest, AnItemAtItsCategorysPriorityWithNoNumbersFollowsTheCategoryWhicheverIsSetLast) {
	const auto expectFollows = [&] {
		EXPECT_TRUE(config.governingRule("Wood", kRaw)->isWildcard());
		EXPECT_FALSE(config.seeksItem("Wood", kRaw));
	};
	config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::High});
	EXPECT_TRUE(config.seeksItem("Wood", kRaw));
	config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::High, .minAmount = 5, .maxAmount = 40});
	expectFollows();

	config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::Low});
	EXPECT_EQ(config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::High}), 1U)
		<< "its own rule goes, and none takes its place";
	expectFollows();

	// With a number of its own it keeps a rule, and its priority still follows the category's.
	for (const StorageRule& numbered :
		 {StorageRule{.defName = "Wood", .category = kRaw, .priority = StoragePriority::High, .minAmount = 1},
		  StorageRule{.defName = "Wood", .category = kRaw, .priority = StoragePriority::High, .maxAmount = 1}}) {
		config.setRule(numbered);
		config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::Critical, .minAmount = 7});
		EXPECT_TRUE(config.seeksItem("Wood", kRaw));
		expectValues("Wood", StoragePriority::Critical, numbered.minAmount, numbered.maxAmount);
		config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::High});
		expectValues("Wood", StoragePriority::High, numbered.minAmount, numbered.maxAmount);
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
	expectValues("Wood", StoragePriority::Critical, 0, 0);
	expectCategory(StoragePriority::Critical, 8, 9);

	config.takeItem("Stick", kRaw);
	expectValues("Stick", StoragePriority::High, 5, 0);

	config.refuseItem("Stick", kRaw);
	config.setRule({.defName = "Stick", .category = kRaw, .priority = StoragePriority::Low});
	expectValues("Stick", StoragePriority::Low, 0, 0);
}

TEST_F(StorageItemRulesTest, AnItemTakenAgainHasItsOwnValuesBack) {
	const StorageRule wood{.defName = "Wood", .category = kRaw, .priority = StoragePriority::High, .minAmount = 50, .maxAmount = 60};
	config.setRule(wood);
	config.refuseItem("Wood", kRaw);
	EXPECT_FALSE(config.seeksItem("Wood", kRaw));
	EXPECT_EQ(config.governingRule("Wood", kRaw), nullptr);
	expectCategory(StoragePriority::Medium, 0, 0);
	config.takeItem("Wood", kRaw);
	expectValues("Wood", StoragePriority::High, 50, 60);
	EXPECT_TRUE(config.untakenCategories.empty());

	// With its category untaken, whose own values stay apart from its.
	config.refuseCategory(kRaw);
	expectCategory(StoragePriority::Medium, 0, 0);
	config.takeItem("Wood", kRaw);
	expectValues("Wood", StoragePriority::High, 50, 60);
	config.refuseItem("Wood", kRaw);
	expectCategory(StoragePriority::Medium, 0, 0);
	config.takeCategory(kRaw);
	expectValues("Wood", StoragePriority::High, 50, 60);

	// Set anew while it isn't taken, it has the new values alone.
	config.refuseItem("Wood", kRaw);
	config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::Low});
	expectValues("Wood", StoragePriority::Low, 0, 0);
	EXPECT_TRUE(config.untakenCategories.empty());
}

TEST_F(StorageItemRulesTest, AnItemNotTakenFollowsItsCategoryAsOneTakenDoes) {
	config.refuseItem("Stick", kRaw);
	config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::Medium, .minAmount = 5});
	config.refuseItem("Wood", kRaw);
	config.setRule({.defName = "Stone", .category = kRaw, .priority = StoragePriority::Low});
	config.refuseItem("Stone", kRaw);
	config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::High, .minAmount = 8, .maxAmount = 9});
	for (const char* const item : {"Stick", "Wood", "Stone"}) {
		config.takeItem(item, kRaw);
	}
	expectValues("Stick", StoragePriority::High, 0, 0);
	EXPECT_TRUE(config.governingRule("Stick", kRaw)->isWildcard()) << "it never had values of its own";
	expectValues("Wood", StoragePriority::High, 5, 0);
	expectValues("Stone", StoragePriority::Low, 0, 0);

	// Its category given the priority that was its own, it follows from then on.
	config.refuseItem("Stone", kRaw);
	config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::Low});
	config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::Critical});
	config.takeItem("Stone", kRaw);
	EXPECT_TRUE(config.governingRule("Stone", kRaw)->isWildcard());
	expectValues("Stone", StoragePriority::Critical, 0, 0);
}

TEST_F(StorageItemRulesTest, AnUntakenCategorysValuesTakeNothingAndItsPriorityMovesTheItemsThatHadIt) {
	config.refuseCategory(kRaw);
	config.takeItem("Wood", kRaw);
	config.setRule({.defName = "Stone", .category = kRaw, .priority = StoragePriority::Low, .maxAmount = 7});
	expectValues("Wood", StoragePriority::Medium, 0, 0);

	const StorageRule raw{.defName = "*", .category = kRaw, .priority = StoragePriority::High, .minAmount = 3, .maxAmount = 30};
	EXPECT_EQ(config.setRule(raw), 0U);
	EXPECT_EQ(config.categoryRule(kRaw), nullptr);
	expectCategory(StoragePriority::High, 3, 30);
	expectValues("Wood", StoragePriority::High, 0, 0);
	expectValues("Stone", StoragePriority::Low, 0, 7);
	EXPECT_FALSE(config.acceptsItem("Stick", kRaw));
	EXPECT_EQ(config.getRuleCount(), 3U) << "Wood's, Stone's, and the food category's";

	config.takeItem("Stick", kRaw);
	expectValues("Stick", StoragePriority::High, 0, 0);
	config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::Critical});
	expectValues("Wood", StoragePriority::Critical, 0, 0);
	expectValues("Stick", StoragePriority::Critical, 0, 0);
	expectValues("Stone", StoragePriority::Low, 0, 7);

	// Given an item's own priority, the category is what that item's goes by from then on; its numbers stay its own.
	config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::Low, .maxAmount = 7});
	config.setRule(raw);
	expectValues("Wood", StoragePriority::High, 0, 0);
	expectValues("Stick", StoragePriority::High, 0, 0);
	expectValues("Stone", StoragePriority::High, 0, 7);
	EXPECT_FALSE(config.acceptsItem("Clay", kRaw));
}

TEST_F(StorageItemRulesTest, WithNothingTakenACategorysValuesAreNoRule) {
	for (const assets::ItemCategory category : {kRaw, kFood}) {
		config.refuseCategory(category);
		config.setRule({.defName = "*", .category = category, .priority = StoragePriority::High, .minAmount = 10});
	}
	EXPECT_FALSE(config.hasRules());
	EXPECT_EQ(config.governingRule("Wood", kRaw), nullptr);
	EXPECT_EQ(config.getPriorityFor("Wood", kRaw), StoragePriority::Low);
	EXPECT_FALSE(config.seeksItem("Wood", kRaw));

	config.takeCategory(kRaw);
	expectValues("Wood", StoragePriority::High, 0, 0);
	expectCategory(StoragePriority::High, 10, 0);
	EXPECT_FALSE(config.acceptsItem("Berry", kFood));
}

// Whatever the order of ticks, unticks, and values, each step has its own effect alone.
TEST_F(StorageItemRulesTest, EveryOrderOfTicksAndValuesForAnItemAndItsCategory) {
	struct Model {
		bool		others = true; // An item nothing is done to by name
		bool		wood = true;
		StorageRule raw{.defName = "*", .category = kRaw};
		StorageRule woods{.defName = "Wood", .category = kRaw};
	};
	enum Step { TakeItem, RefuseItem, SetItem, TakeCategory, RefuseCategory, SetCategory, Steps };
	constexpr int kLength = 5;
	int			  sequences = 1;
	for (int step = 0; step < kLength; ++step) {
		sequences *= Steps;
	}
	const auto apply = [](StorageConfiguration& storage, Model& model, int step, int at) {
		const auto minimum = static_cast<uint32_t>(at + 1);
		switch (step) {
			case TakeItem:
				storage.takeItem("Wood", kRaw);
				model.wood = true;
				break;
			case RefuseItem:
				storage.refuseItem("Wood", kRaw);
				model.wood = false;
				break;
			case SetItem:
				model.woods.priority = static_cast<StoragePriority>((at + 1) % kStoragePriorityLevels);
				model.woods.minAmount = minimum;
				model.wood = true;
				storage.setRule(model.woods);
				break;
			case TakeCategory:
				storage.takeCategory(kRaw);
				model.wood = model.others = true;
				break;
			case RefuseCategory:
				storage.refuseCategory(kRaw);
				model.wood = model.others = false;
				break;
			case SetCategory: {
				const auto priority = static_cast<StoragePriority>(at % kStoragePriorityLevels);
				if (model.woods.priority == model.raw.priority) {
					model.woods.priority = priority;
				}
				model.raw.priority = priority;
				model.raw.minAmount = minimum;
				storage.setRule(model.raw);
				break;
			}
			default:
				break;
		}
	};
	for (int sequence = 0; sequence < sequences; ++sequence) {
		StorageConfiguration storage = StorageConfiguration::createAcceptAll({kRaw});
		Model				 model;
		std::string			 done;
		for (int at = 0, left = sequence; at < kLength; ++at, left /= Steps) {
			apply(storage, model, left % Steps, at);
			done += std::to_string(left % Steps);
			ASSERT_EQ(storage.acceptsItem("Wood", kRaw), model.wood) << done;
			ASSERT_EQ(storage.acceptsItem("Stick", kRaw), model.others) << done;
			const bool named = model.wood && !(model.others && model.woods.follows(model.raw));
			ASSERT_EQ(storage.seeksItem("Wood", kRaw), named) << done;
			if (model.wood) {
				ASSERT_EQ(storage.getPriorityFor("Wood", kRaw), model.woods.priority) << done;
				ASSERT_EQ(named ? storage.governingRule("Wood", kRaw)->minAmount : 0U, model.woods.minAmount) << done;
			}
			ASSERT_EQ(storage.categoryValues(kRaw).priority, model.raw.priority) << done;
			ASSERT_EQ(storage.categoryValues(kRaw).minAmount, model.raw.minAmount) << done;
			ASSERT_LE(storage.getRuleCount(), 2U) << done;
			const bool kept = !model.wood && !model.woods.follows(model.raw);
			ASSERT_EQ(storage.untakenCategories.size(), (model.others ? 0U : 1U) + (kept ? 1U : 0U)) << done;
		}
	}
}

TEST_F(StorageItemRulesTest, AnItemMayBeNamedByTheConfigurationsOwnEntry) {
	config.refuseItem("Stick", kRaw);
	config.refuseItem("Wood", kRaw);
	config.takeItem(config.refusedItems.front().defName, kRaw);
	EXPECT_TRUE(config.acceptsItem("Stick", kRaw));
	EXPECT_FALSE(config.acceptsItem("Wood", kRaw));

	config.setRule({.defName = "Stick", .category = kRaw, .minAmount = 5});
	config.setRule({.defName = "Clay", .category = kRaw, .minAmount = 6});
	const auto stick = std::ranges::find(config.rules, "Stick", &StorageRule::defName);
	ASSERT_NE(stick, config.rules.end());
	config.refuseItem(stick->defName, kRaw);
	EXPECT_FALSE(config.acceptsItem("Stick", kRaw));
	expectValues("Clay", StoragePriority::Medium, 6, 0);
}

TEST_F(StorageItemRulesTest, TickingACategoryTakesEveryItemAndKeepsTheirOwnValues) {
	const auto setItems = [&] {
		config.setRule({.defName = "*", .category = kRaw, .priority = StoragePriority::High, .minAmount = 3, .maxAmount = 30});
		config.setRule({.defName = "Wood", .category = kRaw, .priority = StoragePriority::Low});
		config.refuseItem("Stick", kRaw);
		config.refuseItem("Berry", kFood);
	};
	setItems();
	config.takeCategory(kRaw);
	expectValues("Wood", StoragePriority::Low, 0, 0);
	expectValues("Stick", StoragePriority::High, 0, 0);
	EXPECT_FALSE(config.acceptsItem("Berry", kFood)) << "another category's";

	setItems();
	config.refuseCategory(kRaw);
	EXPECT_FALSE(config.acceptsItem("Wood", kRaw));
	EXPECT_FALSE(config.acceptsItem("Stick", kRaw));
	EXPECT_TRUE(config.acceptsItem("Mushroom", kFood));
	EXPECT_FALSE(config.acceptsItem("Berry", kFood));

	config.takeCategory(kRaw);
	expectValues("Wood", StoragePriority::Low, 0, 0);
	expectValues("Stick", StoragePriority::High, 0, 0);
	expectCategory(StoragePriority::High, 3, 30);
}

TEST_F(StorageItemRulesTest, ACategorysRefusalsGoWithItsRuleAndItsValuesStay) {
	config.setRule({.defName = "*", .category = kFood, .priority = StoragePriority::High});
	config.refuseItem("Stick", kRaw);
	config.refuseItem("Berry", kFood);
	config.refuseCategory(kFood);
	EXPECT_EQ(config.categoryRule(kFood), nullptr);
	config.takeItem("Berry", kFood);
	EXPECT_EQ(config.getPriorityFor("Berry", kFood), StoragePriority::High);
	EXPECT_FALSE(config.acceptsItem("Mushroom", kFood));
	EXPECT_FALSE(config.acceptsItem("Stick", kRaw));

	config.clear();
	EXPECT_FALSE(config.hasRules());
	EXPECT_TRUE(config.refusedItems.empty());
	EXPECT_EQ(config.categoryValues(kFood).priority, StoragePriority::High);
}

} // namespace ecs::test
