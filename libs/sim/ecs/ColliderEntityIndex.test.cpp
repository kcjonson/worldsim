#include "ColliderEntityIndex.h"

#include "World.h"
#include "components/AgentRadius.h"
#include "components/Appearance.h"
#include "components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>
#include <ecs/LandingPoints.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

using namespace ecs;
using assets::AssetDefinition;
using assets::AssetRegistry;
using assets::CollisionShapeType;

namespace {

	constexpr const char* kSolid = "Test_ColliderEntitySolid";
	constexpr const char* kOpen = "Test_ColliderEntityOpen";
	constexpr const char* kAged = "Test_ColliderEntityAged";

	class ColliderEntityIndexTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			AssetDefinition solid;
			solid.defName = kSolid;
			solid.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.5F, 0.5F}});
			AssetRegistry::Get().registerTestDefinition(solid);
			AssetDefinition open;
			open.defName = kOpen;
			AssetRegistry::Get().registerTestDefinition(open);
			AssetDefinition aged;
			aged.defName	= kAged;
			aged.ageClasses = {{.name = "young"}, {.name = "old"}};
			aged.setCollision(0, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.1F, 0.1F}});
			aged.setCollision(1, {.type = CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
			AssetRegistry::Get().registerTestDefinition(aged);
		}
		void TearDown() override { AssetRegistry::Get().clearDefinitions(); }

		static EntityID place(World& world, const char* defName, glm::vec2 at) {
			const EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, kLanding + at);
			world.addComponent<Rotation>(entity, Rotation{0.0F});
			world.addComponent<Appearance>(entity, Appearance{defName});
			return entity;
		}
	};

} // namespace

// Only an entity whose def has a collider is held: not one without, and not a mover whatever its def.
TEST_F(ColliderEntityIndexTest, HoldsEntitiesWithAColliderAndNoMover) {
	World		   world;
	const EntityID solid = place(world, kSolid, {3.0F, 4.0F});
	place(world, kOpen, {5.0F, 4.0F});
	const EntityID mover = place(world, kSolid, {7.0F, 4.0F});
	world.addComponent<AgentRadius>(mover, AgentRadius{});

	ColliderEntityIndex				   index;
	const ColliderEntityIndex::Changes changes = index.refresh(world, AssetRegistry::Get());
	ASSERT_EQ(changes.added.size(), 1U);
	EXPECT_TRUE(changes.removed.empty());
	EXPECT_EQ(changes.added.front().entity, solid);
	EXPECT_EQ(changes.added.front().placed.defName, kSolid);
	EXPECT_EQ(changes.added.front().point, fromLanding(3.0F, 4.0F));
	EXPECT_EQ(index.size(), 1U);
	EXPECT_EQ(index.find(mover), nullptr);

	std::vector<const ColliderEntityIndex::Entry*> found;
	index.queryBox(fromLanding(2.0F, 3.0F), {2.0F, 2.0F}, found);
	ASSERT_EQ(found.size(), 1U);
	EXPECT_EQ(found.front()->entity, solid);
	found.clear();
	index.queryBox(fromLanding(4.0F, 3.0F), {5.0F, 2.0F}, found);
	EXPECT_TRUE(found.empty());
}

// A refresh with nothing changed reports nothing; a move is the old entry out and the new one in; a
// destroyed entity is its entry out.
TEST_F(ColliderEntityIndexTest, DiffsMovesAndRemovals) {
	World				world;
	const EntityID		moved = place(world, kSolid, {1.0F, 1.0F});
	const EntityID		destroyed = place(world, kSolid, {9.0F, 9.0F});
	ColliderEntityIndex index;
	static_cast<void>(index.refresh(world, AssetRegistry::Get()));

	ColliderEntityIndex::Changes changes = index.refresh(world, AssetRegistry::Get());
	EXPECT_TRUE(changes.added.empty());
	EXPECT_TRUE(changes.removed.empty());

	ecs::setPosition(world, moved, fromLanding(2.0F, 1.0F));
	world.destroyEntity(destroyed);
	changes = index.refresh(world, AssetRegistry::Get());
	ASSERT_EQ(changes.removed.size(), 2U);
	EXPECT_EQ(changes.removed[0].entity, moved);
	EXPECT_EQ(changes.removed[0].point, fromLanding(1.0F, 1.0F));
	EXPECT_EQ(changes.removed[1].entity, destroyed);
	ASSERT_EQ(changes.added.size(), 1U);
	EXPECT_EQ(changes.added[0].entity, moved);
	EXPECT_EQ(changes.added[0].point, fromLanding(2.0F, 1.0F));
	EXPECT_EQ(index.size(), 1U);
}

// A change of def, scale, or age class where the entity stands is its old entry out and its new one
// in; a def that loses its collider is its entry out alone.
TEST_F(ColliderEntityIndexTest, DefScaleAndAgeChangesReplaceTheEntry) {
	World		   world;
	const EntityID entity = place(world, kSolid, {1.0F, 1.0F});
	ColliderEntityIndex index;
	static_cast<void>(index.refresh(world, AssetRegistry::Get()));

	const auto expectReplaced = [&](const char* what) {
		const ColliderEntityIndex::Changes changes = index.refresh(world, AssetRegistry::Get());
		ASSERT_EQ(changes.removed.size(), 1U) << what;
		ASSERT_EQ(changes.added.size(), 1U) << what;
		EXPECT_EQ(changes.removed.front().entity, entity) << what;
		EXPECT_EQ(changes.added.front().entity, entity) << what;
	};
	world.getComponent<Appearance>(entity)->scale = 2.0F;
	expectReplaced("scale");
	EXPECT_EQ(index.find(entity)->placed.scale, 2.0F);
	world.getComponent<Appearance>(entity)->defName = kAged;
	expectReplaced("def");
	world.getComponent<Appearance>(entity)->traits.ageClass = 1;
	expectReplaced("age class");
	EXPECT_EQ(index.find(entity)->placed.traits.ageClass, 1U);

	world.getComponent<Appearance>(entity)->defName = kOpen;
	const ColliderEntityIndex::Changes changes = index.refresh(world, AssetRegistry::Get());
	EXPECT_EQ(changes.removed.size(), 1U);
	EXPECT_TRUE(changes.added.empty());
	EXPECT_EQ(index.find(entity), nullptr);
}

// queryBox reads only the chunks its box touches, and finds what a walk of every entry finds, in entity order: boxes
// across chunk corners and edges, entries on and a hair past the chunk lines, and entries a hundred kilometres off.
TEST_F(ColliderEntityIndexTest, QueryBoxFindsWhatAWalkOfEveryEntryFinds) {
	World			  world;
	const float		  chunk = world::kChunkWorldSize;
	std::vector<float> lines{-chunk - 0.3F, -0.5F, -0.001F, 0.0F, 0.001F, 0.5F, chunk - 0.001F, chunk, chunk + 0.4F};
	for (const float x : lines) {
		for (const float y : lines) {
			place(world, kSolid, {x, y});
		}
	}
	for (int far = 0; far < 50; ++far) {
		place(world, kSolid, {-14600.0F + static_cast<float>(far) * 50.0F, 107880.0F});
	}
	ColliderEntityIndex index;
	static_cast<void>(index.refresh(world, AssetRegistry::Get()));

	const auto walked = [&index](world::WorldPoint low, glm::vec2 size) {
		std::vector<const ColliderEntityIndex::Entry*> found;
		for (const auto& [entity, entry] : index.all()) {
			const glm::vec2 at = world::offset(low, entry.point);
			if (at.x >= 0.0F && at.x <= size.x && at.y >= 0.0F && at.y <= size.y) {
				found.push_back(&entry);
			}
		}
		return found;
	};
	std::size_t nonEmpty = 0;
	for (const float x : lines) {
		for (const float y : lines) {
			for (const glm::vec2 size : {glm::vec2{0.0F}, glm::vec2{0.002F}, glm::vec2{1.0F, 0.6F}, glm::vec2{chunk + 1.0F}}) {
				const world::WorldPoint low = fromLanding(x - 0.5F * size.x, y - 0.5F * size.y);
				std::vector<const ColliderEntityIndex::Entry*> found{nullptr};
				index.queryBox(low, size, found);
				const std::vector<const ColliderEntityIndex::Entry*> expected = walked(low, size);
				ASSERT_EQ(found.front(), nullptr) << "appended after what out held";
				found.erase(found.begin());
				EXPECT_EQ(found, expected) << "box at " << x << ", " << y << " size " << size.x;
				nonEmpty += expected.empty() ? 0 : 1;
			}
		}
	}
	EXPECT_GT(nonEmpty, 100U);
	std::vector<const ColliderEntityIndex::Entry*> farOff;
	index.queryBox(fromLanding(-14700.0F, 107800.0F), {3000.0F, 200.0F}, farOff);
	EXPECT_EQ(farOff.size(), 50U);
}

// A refresh that finds nothing changed reports nothing and moves no revision, with entities far off or near.
TEST_F(ColliderEntityIndexTest, RefreshWithNothingChangedMovesNoRevision) {
	World world;
	place(world, kSolid, {1.0F, 1.0F});
	place(world, kSolid, {-14600.0F, 107880.0F});
	ColliderEntityIndex index;
	static_cast<void>(index.refresh(world, AssetRegistry::Get()));
	const std::uint64_t revision = index.revision();
	const std::uint64_t partsRevision = index.partsRevision();
	for (int pass = 0; pass < 3; ++pass) {
		const ColliderEntityIndex::Changes changes = index.refresh(world, AssetRegistry::Get());
		EXPECT_TRUE(changes.added.empty());
		EXPECT_TRUE(changes.removed.empty());
	}
	EXPECT_EQ(index.revision(), revision);
	EXPECT_EQ(index.partsRevision(), partsRevision);
	EXPECT_EQ(index.size(), 2U);
}

// A box across the seam of a sheet that wraps finds the entries either side of it: in the last column and in the first.
TEST_F(ColliderEntityIndexTest, QueryBoxAcrossTheSeamFindsBothSides) {
	world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
	const world::WorldPoint middle = world::test::origin({world::Sheet::Main, 7, 3});
	const double			seam = -7.0 * static_cast<double>(world::kChunkWorldSize); // the west edge of column 0
	World					world;
	std::vector<EntityID>	placed;
	for (const double x : {-2.5, -0.3, 0.3, 2.0}) {
		const EntityID entity = world.createEntity();
		ecs::setPosition(world, entity, middle + glm::dvec2(seam + x, 1.0));
		world.addComponent<Rotation>(entity, Rotation{0.0F});
		world.addComponent<Appearance>(entity, Appearance{kSolid});
		placed.push_back(entity);
	}
	ColliderEntityIndex index;
	static_cast<void>(index.refresh(world, AssetRegistry::Get()));
	ASSERT_NE(index.find(placed.front())->point.chunk().column(), index.find(placed.back())->point.chunk().column())
		<< "test setup: the entries lie either side of the seam";

	std::vector<const ColliderEntityIndex::Entry*> found;
	index.queryBox(middle + glm::dvec2(seam - 5.0, -4.0), {10.0F, 10.0F}, found);
	std::vector<EntityID> entities;
	for (const ColliderEntityIndex::Entry* entry : found) {
		entities.push_back(entry->entity);
	}
	EXPECT_EQ(entities, placed) << "all four, in entity order";

	found.clear();
	index.queryBox(middle + glm::dvec2(seam - 3.0, -4.0), {2.0F, 10.0F}, found);
	ASSERT_EQ(found.size(), 1U) << "a box in the last column alone";
	EXPECT_EQ(found.front()->entity, placed.front());
}
