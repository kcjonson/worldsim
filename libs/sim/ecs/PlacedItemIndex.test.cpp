#include "PlacedItemIndex.h"

#include "ColliderEntityIndex.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Packaged.h"
#include "components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>

#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/ChunksNear.h>

#include <gtest/gtest.h>

#include <memory>
#include <numbers>
#include <utility>
#include <vector>
#include <ecs/LandingPoints.test.h>
#include <ecs/NearPlaces.test.h>
#include <ecs/PlaceRounding.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;
using ecs::test::kPlaceRoundingMeters;

using namespace ecs;
using assets::AssetDefinition;
using assets::AssetRegistry;

namespace {

	// A point the entry holds in its own frame, in metres from the landing with the ways that frame has where it stands:
	// near a pole they are turned from the landing's.
	glm::vec2 landed(const PlacedItemIndex::Entry& entry, glm::vec2 meters) { return world::offset(kLanding, entry.frame.origin()) + meters; }

	constexpr const char* kItem = "Test_PlacedItem";
	constexpr const char* kSimple = "Test_PlacedItemSimple";

	// A parts item 1.2 m by 0.6 m (`halfWidth` 0.6) with 0.5 m of clearance in front (+y).
	void registerItem(float halfWidth) {
		AssetDefinition item;
		item.defName = kItem;
		item.assetType = assets::AssetType::Parts;
		assets::PartsAsset parts{.bodyTopMeters = 0.8F};
		parts.clearance.polygons.push_back({.outer = {{-halfWidth, 0.3F}, {halfWidth, 0.3F}, {halfWidth, 0.8F}, {-halfWidth, 0.8F}}});
		item.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
		item.partsColliders.push_back(
			{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-halfWidth, -0.3F}, {halfWidth, -0.3F}, {halfWidth, 0.3F}, {-halfWidth, 0.3F}}}
		);
		AssetRegistry::Get().registerTestDefinition(item);
	}

	// The item, and a def with a collider that isn't parts.
	class PlacedItemIndexTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			registerItem(0.6F);
			AssetDefinition simple;
			simple.defName = kSimple;
			simple.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.5F, 0.5F}});
			AssetRegistry::Get().registerTestDefinition(simple);
		}
		void TearDown() override { AssetRegistry::Get().clearDefinitions(); }

		static EntityID place(World& world, const char* defName, glm::vec2 at, float turnRadians = 0.0F) {
			const EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, kLanding + at);
			world.addComponent<Rotation>(entity, Rotation{turnRadians});
			world.addComponent<Appearance>(entity, Appearance{defName});
			return entity;
		}

		// What a tick does: nav's walk refreshes the obstacles and the placed parts items, then the placed item system the index.
		void refresh() {
			static_cast<void>(obstacles.refresh(world, AssetRegistry::Get()));
			index.refresh(obstacles, world, AssetRegistry::Get());
		}

		World				world;
		ColliderEntityIndex obstacles;
		PlacedItemIndex		index;
	};

} // namespace

// An installed parts item is held with its collider and its reserved region (collider and clearance) in the world;
// a def that isn't parts is not. Its box answers a query; a box beside it doesn't.
TEST_F(PlacedItemIndexTest, HoldsInstalledPartsItemsWithTheirOutlines) {
	const EntityID item = place(world, kItem, {10.0F, 20.0F});
	place(world, kSimple, {14.0F, 20.0F});
	refresh();
	ASSERT_EQ(index.size(), 1U);
	const PlacedItemIndex::Entry* entry = index.find(item);
	ASSERT_NE(entry, nullptr);
	EXPECT_FALSE(entry->pending);
	ASSERT_EQ(entry->world.collider.size(), 1U);
	ASSERT_EQ(entry->world.reserved.size(), 1U);
	EXPECT_NEAR(landed(*entry, entry->lower).x, 9.4F, kPlaceRoundingMeters);
	EXPECT_NEAR(landed(*entry, entry->lower).y, 19.7F, kPlaceRoundingMeters);
	EXPECT_NEAR(landed(*entry, entry->upper).y, 20.8F, kPlaceRoundingMeters) << "the clearance reaches 0.5 m past the front";

	std::vector<const PlacedItemIndex::Entry*> found;
	index.query(world::Frame::at(kLanding), {10.0F, 20.7F}, {10.1F, 20.75F}, found);
	ASSERT_EQ(found.size(), 1U) << "a box in the clearance alone";
	found.clear();
	index.query(world::Frame::at(kLanding), {11.0F, 20.0F}, {12.0F, 21.0F}, found);
	EXPECT_TRUE(found.empty());
}

// Standing across the edge between two chunks, it is filed under both: asked for at either end, each in a chunk of its own,
// it is found, and once it is gone neither has it. Its ends are further from the edge than a chunk the search nearly
// meets may be.
TEST_F(PlacedItemIndexTest, AnItemAcrossAChunksEdgeIsFoundFromBothChunks) {
	constexpr float kHalfWidth = 5.0F;
	static_assert(kHalfWidth > 2.0 * world::globe::kChunksNearSlackMeters);
	registerItem(kHalfWidth);
	const world::WorldPoint middle = world::test::origin();
	const std::vector<world::ChunkCoordinate> beside = world::WorldGrid::active().neighbors(middle.chunk());
	ASSERT_FALSE(beside.empty());
	for (const world::ChunkCoordinate& next : beside) {
		world::WorldPoint inside = middle;
		world::WorldPoint outside = world::test::origin(next);
		while (world::distanceMeters(inside, outside) > 0.01) {
			const world::WorldPoint between = world::lerp(inside, outside, 0.5);
			(between.chunk() == middle.chunk() ? inside : outside) = between;
		}
		const glm::vec2	   across = glm::normalize(world::offset(inside, world::test::origin(next)));
		const world::Frame frame = world::Frame::at(inside);
		const EntityID	   item = world.createEntity();
		ecs::setPosition(world, item, inside);
		world.addComponent<Rotation>(item, Rotation{std::atan2(across.y, across.x)});
		world.addComponent<Appearance>(item, Appearance{kItem});
		refresh();

		const auto foundAt = [&](float along) {
			const glm::vec2							   end = across * along;
			std::vector<const PlacedItemIndex::Entry*> found;
			index.query(frame, end - glm::vec2{0.01F}, end + glm::vec2{0.01F}, found);
			return found.size();
		};
		constexpr float kNearTheEnd = kHalfWidth - 0.1F;
		ASSERT_NE(frame.point(across * -kNearTheEnd).chunk(), frame.point(across * kNearTheEnd).chunk());
		EXPECT_EQ(foundAt(-kNearTheEnd), 1U);
		EXPECT_EQ(foundAt(kNearTheEnd), 1U);
		world.destroyEntity(item);
		refresh();
		EXPECT_EQ(foundAt(-kNearTheEnd), 0U);
		EXPECT_EQ(foundAt(kNearTheEnd), 0U);
	}
}

// Asked for a long box from a frame well to one side of the item, 51 km from a pole, where the box stands turned in the
// item's own: one whose edge runs just inside the item finds it, though a box round two opposite corners would miss it.
TEST_F(PlacedItemIndexTest, ALongBoxAskedFromATurnedFrameFindsWhatItsEdgeRunsInto) {
	const world::WorldPoint at = world::test::pointAt(world::test::kTestPlaces[5]);
	const EntityID			item = world.createEntity();
	ecs::setPosition(world, item, at);
	world.addComponent<Rotation>(item, Rotation{});
	world.addComponent<Appearance>(item, Appearance{kItem});
	refresh();
	ASSERT_NE(index.find(item), nullptr);
	for (const float aside : {-160.0F, 160.0F}) {
		const world::Frame asker = world::Frame::at(at + glm::vec2{aside, 0.0F});
		const glm::vec2	   there = asker.meters(at);
		for (const auto& [north, south] : {std::pair{-1.2F, -0.2F}, std::pair{0.7F, 1.7F}}) {
			std::vector<const PlacedItemIndex::Entry*> found;
			index.query(asker, there + glm::vec2{-160.0F, north}, there + glm::vec2{160.0F, south}, found);
			EXPECT_EQ(found.size(), 1U) << "asked from " << aside << " m east, the box from " << north << " to " << south << " m south of it";
		}
	}
}

// The revision moves on an install, a move, a turn, and a removal, and on nothing else; the entry follows each.
TEST_F(PlacedItemIndexTest, TheRevisionMovesOnAddMoveTurnAndRemove) {
	refresh();
	std::uint64_t revision = index.revision();
	const EntityID item = place(world, kItem, {10.0F, 20.0F});
	refresh();
	EXPECT_GT(index.revision(), revision) << "installed";
	revision = index.revision();
	refresh();
	EXPECT_EQ(index.revision(), revision) << "nothing changed";

	ecs::setPosition(world, item, fromLanding(12.0F, 20.0F));
	refresh();
	EXPECT_GT(index.revision(), revision) << "moved";
	revision = index.revision();
	EXPECT_NEAR(landed(*index.find(item), index.find(item)->lower).x, 11.4F, kPlaceRoundingMeters);

	world.getComponent<Rotation>(item)->radians = std::numbers::pi_v<float> * 0.5F;
	refresh();
	EXPECT_GT(index.revision(), revision) << "turned";
	revision = index.revision();
	EXPECT_NEAR(landed(*index.find(item), index.find(item)->lower).x, 11.2F, kPlaceRoundingMeters) << "a quarter turn puts the clearance on the -x side";
	EXPECT_NEAR(landed(*index.find(item), index.find(item)->upper).y, 20.6F, kPlaceRoundingMeters);

	world.destroyEntity(item);
	refresh();
	EXPECT_GT(index.revision(), revision) << "removed";
	EXPECT_EQ(index.size(), 0U);
}

// A crate waiting for the player stands nowhere; given a target it is held there, pending, at the target's turn;
// installed (Packaged gone) it is held where it stands.
TEST_F(PlacedItemIndexTest, APendingTargetIsHeldAtItsTarget) {
	const EntityID crate = place(world, kItem, {2.0F, 2.0F});
	world.addComponent<Packaged>(crate, Packaged{});
	refresh();
	EXPECT_EQ(index.size(), 0U);

	world.getComponent<Packaged>(crate)->targetPosition = fromLanding(30.0F, 40.0F);
	world.getComponent<Packaged>(crate)->targetRotation = std::numbers::pi_v<float>;
	const std::uint64_t revision = index.revision();
	refresh();
	EXPECT_GT(index.revision(), revision);
	const PlacedItemIndex::Entry* entry = index.find(crate);
	ASSERT_NE(entry, nullptr);
	EXPECT_TRUE(entry->pending);
	EXPECT_EQ(entry->position, fromLanding(30.0F, 40.0F));
	EXPECT_NEAR(landed(*entry, entry->lower).y, 39.2F, kPlaceRoundingMeters) << "turned half round, the clearance is to the north";

	world.removeComponent<Packaged>(crate);
	ecs::setPosition(world, crate, fromLanding(30.0F, 40.0F));
	world.getComponent<Rotation>(crate)->radians = std::numbers::pi_v<float>;
	refresh();
	entry = index.find(crate);
	ASSERT_NE(entry, nullptr);
	EXPECT_FALSE(entry->pending);
	EXPECT_EQ(index.size(), 1U) << "installed, its pending target gone";
}

// A target held for a crate not yet spawned answers queries until the next refresh, which by then sees the crate.
TEST_F(PlacedItemIndexTest, AHeldTargetLastsUntilTheNextRefresh) {
	refresh();
	const std::uint64_t revision = index.revision();
	index.hold(kItem, fromLanding(5.0F, 5.0F), 0.0F, AssetRegistry::Get());
	EXPECT_GT(index.revision(), revision);
	std::vector<const PlacedItemIndex::Entry*> found;
	index.query(world::Frame::at(kLanding), {4.9F, 4.9F}, {5.1F, 5.1F}, found);
	ASSERT_EQ(found.size(), 1U);
	EXPECT_TRUE(found.front()->pending);
	refresh();
	found.clear();
	index.query(world::Frame::at(kLanding), {4.9F, 4.9F}, {5.1F, 5.1F}, found);
	EXPECT_TRUE(found.empty());
}

// An item put in as it is set up is the one entry the next refresh finds, with nothing to tell.
TEST_F(PlacedItemIndexTest, AnItemSetUpBetweenRefreshesIsSeenOnce) {
	refresh();
	const EntityID item = place(world, kItem, {5.0F, 5.0F});
	index.setInstalled(item, kItem, fromLanding(5.0F, 5.0F), 0.0F, AssetRegistry::Get());
	ASSERT_NE(index.find(item), nullptr);
	EXPECT_FALSE(index.find(item)->pending);
	const std::uint64_t revision = index.revision();
	refresh();
	EXPECT_EQ(index.size(), 1U);
	EXPECT_EQ(index.revision(), revision);
	EXPECT_EQ(index.changedBoxes().size(), 1U);
}

// A crate's target given or taken back between refreshes counts at once, and the next refresh tells where, so the use of
// the items beside it is worked out again.
TEST_F(PlacedItemIndexTest, ATargetIsSetAndDroppedBetweenRefreshes) {
	const EntityID crate = place(world, kItem, {50.0F, 50.0F});
	world.addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(5.0F, 5.0F)});
	refresh();
	refresh();
	ASSERT_TRUE(index.changedBoxes().empty());
	const auto standsAt = [&](glm::vec2 spot) {
		std::vector<const PlacedItemIndex::Entry*> found;
		index.query(world::Frame::at(kLanding), spot - glm::vec2{0.1F, 0.1F}, spot + glm::vec2{0.1F, 0.1F}, found);
		return !found.empty();
	};

	std::uint64_t revision = index.revision();
	world.getComponent<Packaged>(crate)->targetPosition = fromLanding(15.0F, 5.0F);
	index.setTarget(crate, kItem, fromLanding(15.0F, 5.0F), 0.0F, AssetRegistry::Get());
	EXPECT_GT(index.revision(), revision);
	EXPECT_FALSE(standsAt({5.0F, 5.0F}));
	EXPECT_TRUE(standsAt({15.0F, 5.0F}));
	refresh();
	EXPECT_TRUE(standsAt({15.0F, 5.0F}));
	EXPECT_EQ(index.changedBoxes().size(), 2U) << "where it was and where it is";

	revision = index.revision();
	world.getComponent<Packaged>(crate)->targetPosition.reset();
	index.takeOut(crate);
	EXPECT_GT(index.revision(), revision);
	EXPECT_FALSE(standsAt({15.0F, 5.0F}));
	refresh();
	EXPECT_EQ(index.changedBoxes().size(), 1U);
	EXPECT_EQ(index.size(), 0U);
	refresh();
	EXPECT_TRUE(index.changedBoxes().empty());
}

// A target the player gives a crate has room to use it, whatever the one before had: nothing may block it before the next
// refresh.
TEST_F(PlacedItemIndexTest, ATargetGivenInPlaceOfABlockedOneIsUsable) {
	const EntityID crate = place(world, kItem, {50.0F, 50.0F});
	world.addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(5.0F, 5.0F)});
	refresh();
	index.setUse(crate, true, UseState::Blocked, {}, false);
	index.setTarget(crate, kItem, fromLanding(15.0F, 5.0F), 0.0F, AssetRegistry::Get());
	EXPECT_EQ(index.find(crate)->use, UseState::Usable);
}

// A reload is seen by the refresh even when placement read the outlines after it first (a pointer move comes before
// the tick): the installed item is re-read at the def's new size without moving.
TEST_F(PlacedItemIndexTest, AReloadIsSeenWhateverReadTheOutlinesFirst) {
	const EntityID item = place(world, kItem, {10.0F, 20.0F});
	refresh();
	ASSERT_NEAR(landed(*index.find(item), index.find(item)->lower).x, 9.4F, kPlaceRoundingMeters);

	AssetRegistry::Get().clearDefinitions();
	registerItem(1.0F);
	EXPECT_NEAR(index.outlinesOf(kItem, AssetRegistry::Get()).collider.front().front().x, -1.0F, 1e-4F) << "the pointer's read";
	refresh();
	ASSERT_NE(index.find(item), nullptr);
	EXPECT_NEAR(landed(*index.find(item), index.find(item)->lower).x, 9.0F, kPlaceRoundingMeters) << "re-read at 2 m wide";
}

// A flat item (no collider, so no obstacle) with a use area is held with its use area in the world, turned with it; a
// box meeting only the use area finds it, and the refresh that added it names its box among the changed ones.
TEST_F(PlacedItemIndexTest, HoldsAFlatItemByItsUseArea) {
	AssetDefinition mat;
	mat.defName = "Test_PlacedItemMat";
	mat.assetType = assets::AssetType::Parts;
	assets::PartsAsset parts;
	parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.5F, 0.4F}, {0.5F, 0.4F}, {0.5F, 1.2F}, {-0.5F, 1.2F}}}}});
	mat.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
	AssetRegistry::Get().registerTestDefinition(mat);

	const EntityID entity = place(world, "Test_PlacedItemMat", {5.0F, 5.0F}, std::numbers::pi_v<float> * 0.5F);
	refresh();
	const PlacedItemIndex::Entry* entry = index.find(entity);
	ASSERT_NE(entry, nullptr);
	EXPECT_TRUE(entry->world.collider.empty());
	ASSERT_EQ(entry->world.useAreas.size(), 1U);
	EXPECT_NEAR(landed(*entry, entry->useLower).x, 3.8F, kPlaceRoundingMeters) << "a quarter turn puts the front area on the -x side";
	EXPECT_NEAR(landed(*entry, entry->useUpper).x, 4.6F, kPlaceRoundingMeters);
	EXPECT_FALSE(index.changedBoxes().empty());
	EXPECT_EQ(index.installedAt(fromLanding(5.0F, 5.0F)), entry);

	std::vector<const PlacedItemIndex::Entry*> found;
	index.query(world::Frame::at(kLanding), {4.0F, 5.0F}, {4.1F, 5.1F}, found);
	EXPECT_EQ(found.size(), 1U) << "a box in the use area alone";
	refresh();
	EXPECT_TRUE(index.changedBoxes().empty()) << "nothing moved";
}
