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

#include <set>
#include <vector>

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
	index.queryNear(fromLanding(2.5F, 3.5F), 1.0F, found);
	ASSERT_EQ(found.size(), 1U);
	EXPECT_EQ(found.front()->entity, solid);
	found.clear();
	index.queryNear(fromLanding(6.0F, 4.0F), 2.0F, found);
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

// queryNear reads only the cells its circle reaches, and finds what a walk of every entry finds, in entity order: circles
// about entries near and far, and one that reaches no farther than the entry on its edge.
TEST_F(ColliderEntityIndexTest, QueryNearFindsWhatAWalkOfEveryEntryFinds) {
	World			   world;
	std::vector<float> lines{-512.3F, -0.5F, -0.001F, 0.0F, 0.001F, 0.5F, 511.999F, 512.0F, 512.4F};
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

	const auto walked = [&index](world::WorldPoint center, float meters) {
		std::vector<const ColliderEntityIndex::Entry*> found;
		for (const auto& [entity, entry] : index.all()) {
			if (world::distanceMeters(center, entry.point) <= meters) {
				found.push_back(&entry);
			}
		}
		return found;
	};
	const float edge = static_cast<float>(world::distanceMeters(kLanding, fromLanding(0.5F, 0.0F)));
	std::size_t nonEmpty = 0;
	for (const float x : lines) {
		for (const float y : lines) {
			for (const float meters : {0.0F, 0.002F, edge, 0.8F, 520.0F}) {
				const world::WorldPoint						   center = fromLanding(x, y);
				std::vector<const ColliderEntityIndex::Entry*> found{nullptr};
				index.queryNear(center, meters, found);
				const std::vector<const ColliderEntityIndex::Entry*> expected = walked(center, meters);
				ASSERT_EQ(found.front(), nullptr) << "appended after what out held";
				found.erase(found.begin());
				EXPECT_EQ(found, expected) << "about " << x << ", " << y << " to " << meters;
				nonEmpty += expected.empty() ? 0 : 1;
			}
		}
	}
	EXPECT_GT(nonEmpty, 100U);
	std::vector<const ColliderEntityIndex::Entry*> farOff;
	index.queryNear(fromLanding(-13400.0F, 107880.0F), 1500.0F, farOff);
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

// A circle across chunk borders finds the entries in every chunk it reaches, wherever on the planet: longitude 180 between
// them, or a pole near.
TEST_F(ColliderEntityIndexTest, QueryNearFindsTheEntriesOfEveryChunkItReaches) {
	for (const world::test::TestPlace& testPlace : world::test::kTestPlaces) {
		SCOPED_TRACE(testPlace.name);
		const world::WorldPoint inside = world::test::pointAt(testPlace);
		const world::WorldPoint corner = world::WorldGrid::active().outline(inside.chunk()).front();
		World					world;
		std::vector<EntityID>	placed;
		for (const glm::dvec2 meters : {glm::dvec2(-3.0, -3.0), glm::dvec2(3.0, -3.0), glm::dvec2(3.0, 3.0), glm::dvec2(-3.0, 3.0)}) {
			const EntityID entity = world.createEntity();
			ecs::setPosition(world, entity, corner + meters);
			world.addComponent<Rotation>(entity, Rotation{0.0F});
			world.addComponent<Appearance>(entity, Appearance{kSolid});
			placed.push_back(entity);
		}
		ColliderEntityIndex index;
		static_cast<void>(index.refresh(world, AssetRegistry::Get()));
		std::set<world::ChunkCoordinate> chunks;
		for (const auto& [entity, entry] : index.all()) {
			chunks.insert(entry.point.chunk());
		}
		ASSERT_GE(chunks.size(), 2U) << "test setup: the entries lie in more chunks than one";

		const auto near = [&index](world::WorldPoint center, float meters) {
			std::vector<const ColliderEntityIndex::Entry*> found;
			index.queryNear(center, meters, found);
			std::vector<EntityID> entities;
			for (const ColliderEntityIndex::Entry* entry : found) {
				entities.push_back(entry->entity);
			}
			return entities;
		};
		EXPECT_EQ(near(corner, 5.0F), placed) << "all four, in entity order";
		EXPECT_EQ(near(corner + glm::dvec2(-4.0, -4.0), 2.0F), std::vector{placed.front()});
	}
}
