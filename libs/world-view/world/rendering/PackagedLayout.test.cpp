#include "world/rendering/PackagedLayout.h"

#include "assets/AssetRegistry.h"
#include "assets/PartsAsset.h"
#include "assets/TurnQuanta.h"
#include "assets/ViewConfig.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

using namespace worldview;

namespace {

	// The crate and the six things that are made packaged, as shipped.
	class PackagedLayoutTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			const std::filesystem::path repo = test_support::repoRoot() / "assets";
			for (const char* folder : {"ui/PackagingCrate", "storage/StorageBox", "storage/Shelf", "stations/Workbench", "stations/Loom", "furniture/Chair", "beds/StrawBed"}) {
				const std::filesystem::path from = repo / "world" / folder;
				std::filesystem::copy(from, temporary.path() / from.filename(), std::filesystem::copy_options::recursive);
			}
			ASSERT_TRUE(assets::GameViewConfig::Get().loadFromFile(repo / "config", assets::kViewConfigFile));
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			registry.setSharedScriptsPath(repo / "shared" / "scripts");
			registry.loadDefinitionsFromFolder(temporary.path().string(), assets::AssetChecks::Authoring);
		}
		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		test_support::TempFolder temporary{"packaged-layout"};
	};

	constexpr const char* kCratedItems[] = {"StorageBox", "Shelf", "Workbench", "Loom", "Chair", "StrawBed"};

} // namespace

// The fit is the item's own size when it goes in the room, and else the largest uniform scale at which its width, its
// depth and its height all do. It never enlarges.
TEST(PackagedLayout, TheFitShrinksToTheRoomAndNeverEnlarges) {
	const glm::vec3 room{0.8F, 0.5F, 0.9F};
	EXPECT_EQ(crateFitPermille({0.1F, 0.1F, 0.1F}, room), 1000U);
	EXPECT_EQ(crateFitPermille({0.8F, 0.5F, 0.9F}, room), 1000U);
	EXPECT_EQ(crateFitPermille({1.6F, 0.5F, 0.9F}, room), 500U) << "its width";
	EXPECT_EQ(crateFitPermille({0.8F, 2.0F, 0.9F}, room), 250U) << "its depth";
	EXPECT_EQ(crateFitPermille({0.4F, 0.4F, 1.8F}, room), 500U) << "its height";
	EXPECT_EQ(crateFitPermille({0.0F, 0.0F, 0.0F}, room), 1000U);
	for (const glm::vec3 size : {glm::vec3{0.3F, 2.7F, 0.2F}, glm::vec3{1.9F, 0.9F, 0.6F}, glm::vec3{1.0F, 0.4F, 1.5F}, glm::vec3{0.81F, 0.5F, 0.1F}}) {
		const uint32_t permille = crateFitPermille(size, room);
		EXPECT_LT(permille, 1000U);
		const float scale = static_cast<float>(permille) / 1000.0F;
		EXPECT_LE(size.x * scale, room.x);
		EXPECT_LE(size.y * scale, room.y);
		EXPECT_LE(size.z * scale, room.z);
		const float next = static_cast<float>(permille + 2) / 1000.0F;
		EXPECT_TRUE(size.x * next > room.x || size.y * next > room.y || size.z * next > room.z) << "it fills the room on one side";
	}
}

// The crate is a parts item that hides nothing of what stands on it: a flat deck and short posts. At every turn it
// stands within the ground a packaged entity is given, which drops and other crates keep clear of.
TEST_F(PackagedLayoutTest, TheCrateIsADeckAndShortPostsWithinItsGround) {
	assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
	const assets::AssetDefinition* crate = registry.getDefinition(kCrateDefName);
	ASSERT_TRUE(crate != nullptr && crate->parts != nullptr);
	EXPECT_TRUE(registry.getValidationReport().issues.empty());
	EXPECT_GT(assets::partsHeightMeters(*crate->parts), 0.0F);
	EXPECT_LE(assets::partsHeightMeters(*crate->parts), 0.25F) << "no side tall enough to hide what is on it";
	for (const auto& footprint : crate->parts->placedFootprints) {
		for (const glm::vec2& corner : footprint) {
			EXPECT_LE(std::hypot(corner.x, corner.y), std::hypot(kPackagedGroundWidth, kPackagedGroundDepth) * 0.5F);
		}
	}
	EXPECT_EQ(packagedFootprintCenter({2.0F, 5.0F}), (glm::vec2{2.0F, 5.0F - kPackagedGroundDepth * 0.5F}));
}

// Each thing made packaged stands on the crate as itself: its own parts at its own size or uniformly smaller, never
// larger, inside the crate's ground and under the height a colonist carries, and no two of them are one drawing.
TEST_F(PackagedLayoutTest, EveryCratedItemIsItsOwnPartsFittedInsideTheCrate) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	std::set<uint32_t>	   templates;
	for (const char* name : kCratedItems) {
		SCOPED_TRACE(name);
		const CratedItem&			   crated = cratedItem(name);
		const assets::AssetDefinition* whole = registry.getDefinition(name);
		ASSERT_TRUE(whole != nullptr && whole->parts != nullptr);
		ASSERT_NE(crated.crateTemplate, 0U);
		ASSERT_NE(crated.itemTemplate, 0U);
		EXPECT_NE(crated.itemTemplate, crated.crateTemplate);
		EXPECT_TRUE(templates.insert(crated.itemTemplate).second);
		EXPECT_LE(crated.scalePermille, 1000U);
		EXPECT_GE(crated.scalePermille, 400U) << "small enough to be hard to tell";
		const assets::AssetDefinition* drawn = registry.templateRecord(crated.itemTemplate).def;
		ASSERT_TRUE(drawn != nullptr && drawn->parts != nullptr);
		const float scale = static_cast<float>(crated.scalePermille) / 1000.0F;
		EXPECT_NEAR(assets::partsHeightMeters(*drawn->parts), assets::partsHeightMeters(*whole->parts) * scale, 1.0e-4F);
		EXPECT_LE(assets::partsHeightMeters(*drawn->parts), kCrateRoomHeightMeters + 1.0e-4F);
		ASSERT_EQ(drawn->parts->placedFootprints.size(), whole->parts->placedFootprints.size()) << "every part of it is there";
		for (const auto& footprint : drawn->parts->placedFootprints) {
			for (const glm::vec2& corner : footprint) {
				const glm::vec2 onCrate = corner - crated.itemMiddle;
				EXPECT_LE(std::abs(onCrate.x), crated.halfExtent.x);
				EXPECT_LE(std::abs(onCrate.y), crated.halfExtent.y);
			}
		}
		EXPECT_EQ(&cratedItem(name), &crated) << "looked up once";
	}
	EXPECT_EQ(cratedItem("StorageBox").scalePermille, 1000U) << "the crate is made to its size";
	EXPECT_EQ(cratedItem("Chair").scalePermille, 1000U);
	EXPECT_LT(cratedItem("Workbench").scalePermille, 1000U);

	// A thing with no parts is a crate with nothing on it.
	const CratedItem& none = cratedItem("NoSuchItem");
	EXPECT_NE(none.crateTemplate, 0U);
	EXPECT_EQ(none.itemTemplate, 0U);
}

// The load readies the crate: with the shipped crate nothing is wrong and every placed item's template on it is made,
// and a registry with no crate def is an error and draws nothing packaged.
TEST_F(PackagedLayoutTest, TheLoadChecksTheCrateAndMakesEveryPlacedItemsTemplateOnIt) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	EXPECT_TRUE(readyCratedItems().empty());
	for (const char* name : {"Shelf", "Workbench", "StrawBed"}) {
		const uint32_t made = registry.stripLayoutsMade();
		EXPECT_NE(cratedItem(name).itemTemplate, 0U) << name;
		EXPECT_NE(registry.templateRecord(cratedItem(name).itemTemplate).def, registry.getDefinition(name)) << name << " is drawn smaller";
		EXPECT_EQ(registry.stripLayoutsMade(), made);
	}
	registry.clear();
	const std::vector<std::string> problems = readyCratedItems();
	ASSERT_EQ(problems.size(), 1U);
	EXPECT_NE(problems.front().find(kCrateDefName), std::string::npos);
	EXPECT_EQ(cratedItem("Chair").crateTemplate, 0U);
}

// The records of a crated item at a turn are the strips of the crate's layout and of the item's, in the order they are
// drawn: the deck under everything, the item, and after it whatever of the crate is nearer the viewer. Each is keyed
// where it stands, and a point on the item or the deck is on the thing while one beside it is not.
TEST_F(PackagedLayoutTest, TheDeckIsUnderTheItemAndTheNearPostsOverItAtEveryTurn) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	const glm::vec2		   stands{3.0F, -2.0F};
	for (const char* name : kCratedItems) {
		const CratedItem& crated = cratedItem(name);
		for (int heading = 0; heading < 16; ++heading) {
			SCOPED_TRACE(testing::Message() << name << " at heading " << heading);
			const uint32_t					  turn = assets::turnQuantaFromRadians(static_cast<float>(heading) * 3.14159265F / 8.0F);
			std::vector<assets::EntitySprite> records;
			std::vector<assets::GroundSpan>	  spans;
			cratedRecords(crated, stands, turn, records, &spans);
			ASSERT_EQ(records.size(), cratedRecordCount(crated, turn));
			const assets::ItemLayout* crateLayout = registry.stripLayout(crated.crateTemplate, turn);
			const assets::ItemLayout* itemLayout = registry.stripLayout(crated.itemTemplate, turn);
			ASSERT_TRUE(crateLayout != nullptr && itemLayout != nullptr);
			ASSERT_EQ(records.size(), crateLayout->layout.strips.size() + itemLayout->layout.strips.size());
			EXPECT_FALSE(spans.empty());

			EXPECT_EQ(records.front().templateId, crated.crateTemplate);
			EXPECT_TRUE(crateLayout->layout.strips[records.front().strip].flat) << "the deck is first";
			size_t firstItem = records.size();
			size_t lastItem = 0;
			for (size_t index = 0; index < records.size(); ++index) {
				const assets::EntitySprite& record = records[index];
				const bool					ofItem = record.templateId == crated.itemTemplate;
				ASSERT_TRUE(ofItem || record.templateId == crated.crateTemplate);
				const assets::ItemLayout* layout = ofItem ? itemLayout : crateLayout;
				EXPECT_EQ(record.itemLayout, layout);
				EXPECT_EQ(record.layoutGeneration, registry.generation());
				EXPECT_EQ(record.anchorY, assets::computeAnchorY(record.position.y, layout->layout.strips[record.strip].anchorLocalY, 1.0F));
				if (index > 0) {
					EXPECT_GE(record.anchorY, records[index - 1].anchorY) << "drawn in the order of their keys";
				}
				if (ofItem) {
					firstItem = std::min(firstItem, index);
					lastItem = index;
				} else {
					EXPECT_EQ(record.position, stands);
				}
			}
			ASSERT_LT(firstItem, records.size());
			EXPECT_GE(firstItem, 1U);
			EXPECT_LT(lastItem + 1, records.size()) << "something of the crate is nearer than the item";
			EXPECT_FALSE(crateLayout->layout.strips[records.back().strip].flat);

			EXPECT_TRUE(cratedUnder(crated, stands, turn, stands)) << "the middle of the deck";
			EXPECT_FALSE(cratedUnder(crated, stands, turn, stands + glm::vec2{1.2F, 0.0F}));
			EXPECT_FALSE(cratedUnder(crated, stands, turn, stands + glm::vec2{0.0F, 1.2F}));
		}
	}
}
