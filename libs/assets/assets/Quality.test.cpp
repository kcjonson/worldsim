// Tests for quality: the 0 to 100 number a capability carries, its tiers, and how an asset's XML gives it.

#include "assets/Quality.h"
#include "assets/AssetRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>

using namespace assets;

namespace {

	namespace fs = std::filesystem;

	/// An asset folder of one def per call, removed with the object.
	struct QualityAssets {
		fs::path root;

		QualityAssets() {
			static std::atomic<int> counter{0};
			root = fs::temp_directory_path() / ("quality_test_" + std::to_string(counter++));
			fs::remove_all(root);
			fs::create_directories(root);
		}
		~QualityAssets() {
			std::error_code ignored;
			fs::remove_all(root, ignored);
		}
		QualityAssets(const QualityAssets&) = delete;
		QualityAssets& operator=(const QualityAssets&) = delete;

		/// A food whose edible capability is written `edible`, as the item's and the entity's.
		void food(const std::string& name, const std::string& edible) const {
			fs::create_directories(root / name);
			std::ofstream(root / name / (name + ".xml"))
				<< "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>" << name << "</defName><assetType>simple</assetType>"
				<< "<category>Food</category><item><stackSize>10</stackSize>" << edible << "</item>"
				<< "<capabilities>" << edible << "</capabilities></AssetDef></AssetDefinitions>";
		}
	};

	long qualityErrorsFor(const std::string& defName) {
		const ValidationReport& report = AssetRegistry::Get().getValidationReport();
		return std::ranges::count_if(report.issues, [&defName](const ValidationIssue& issue) {
			return issue.severity == Severity::Error && issue.defName == defName && issue.field == "quality";
		});
	}

} // namespace

TEST(Quality, EachTierStartsAtItsFloor) {
	EXPECT_EQ(qualityTier(0.0F), QualityTier::Terrible);
	EXPECT_EQ(qualityTier(19.99F), QualityTier::Terrible);
	EXPECT_EQ(qualityTier(20.0F), QualityTier::Poor);
	EXPECT_EQ(qualityTier(39.99F), QualityTier::Poor);
	EXPECT_EQ(qualityTier(40.0F), QualityTier::Normal);
	EXPECT_EQ(qualityTier(59.99F), QualityTier::Normal);
	EXPECT_EQ(qualityTier(60.0F), QualityTier::Good);
	EXPECT_EQ(qualityTier(79.99F), QualityTier::Good);
	EXPECT_EQ(qualityTier(80.0F), QualityTier::Excellent);
	EXPECT_EQ(qualityTier(100.0F), QualityTier::Excellent);

	// The five steps the scale was written in land one to a tier.
	EXPECT_EQ(qualityTierLabel(0.0F), "Terrible");
	EXPECT_EQ(qualityTierLabel(25.0F), "Poor");
	EXPECT_EQ(qualityTierLabel(50.0F), "Normal");
	EXPECT_EQ(qualityTierLabel(75.0F), "Good");
	EXPECT_EQ(qualityTierLabel(100.0F), "Excellent");

	EXPECT_EQ(qualityTierNamed("good"), QualityTier::Good);
	EXPECT_FALSE(qualityTierNamed("Good").has_value()) << "config names a tier in lower case";
}

TEST(Quality, AnAssetGivesItAsANumberFromZeroToOneHundred) {
	auto&		  registry = AssetRegistry::Get();
	QualityAssets assets;
	assets.food("Stew", R"(<edible nutrition="0.5" quality="75"/>)");
	assets.food("Gruel", R"(<edible nutrition="0.5"/>)");
	assets.food("Ash", R"(<edible nutrition="0.5" quality="0"/>)");
	assets.food("Feast", R"(<edible nutrition="0.5" quality="100"/>)");
	assets.food("Spoiled", R"(<edible nutrition="0.5" quality="-1"/>)");
	assets.food("Ambrosia", R"(<edible nutrition="0.5" quality="101"/>)");
	assets.food("Tasty", R"(<edible nutrition="0.5" quality="good"/>)");
	assets.food("Fraction", R"(<edible nutrition="0.5" quality="0.5x"/>)");

	registry.clearDefinitions();
	registry.loadDefinitionsFromFolder(assets.root.string(), AssetChecks::Game);

	const AssetDefinition* stew = registry.getDefinition("Stew");
	ASSERT_NE(stew, nullptr);
	ASSERT_TRUE(stew->itemProperties.has_value() && stew->itemProperties->edible.has_value());
	EXPECT_FLOAT_EQ(stew->itemProperties->edible->quality, 75.0F);
	EXPECT_EQ(stew->capabilities.qualityOf(CapabilityType::Edible), 75.0F);
	EXPECT_EQ(registry.getDefinition("Gruel")->capabilities.qualityOf(CapabilityType::Edible), kQualityDefault)
		<< "left out, a capability is Normal";
	EXPECT_EQ(registry.getDefinition("Ash")->capabilities.qualityOf(CapabilityType::Edible), 0.0F);
	EXPECT_EQ(registry.getDefinition("Feast")->capabilities.qualityOf(CapabilityType::Edible), 100.0F);
	for (const char* fine : {"Stew", "Gruel", "Ash", "Feast"}) {
		EXPECT_EQ(qualityErrorsFor(fine), 0) << fine;
	}

	// Out of range, a word, or not wholly a number: a load error naming the asset, once for the item's and once for
	// the entity's edible, and the capability is dropped rather than read as some other quality.
	for (const char* bad : {"Spoiled", "Ambrosia", "Tasty", "Fraction"}) {
		EXPECT_EQ(qualityErrorsFor(bad), 2) << bad;
		const AssetDefinition* def = registry.getDefinition(bad);
		ASSERT_NE(def, nullptr) << bad;
		EXPECT_FALSE(def->isEdible()) << bad;
		EXPECT_FALSE(def->capabilities.edible.has_value()) << bad;
	}
	EXPECT_TRUE(registry.getValidationReport().hasErrors());

	registry.clearDefinitions();
}
