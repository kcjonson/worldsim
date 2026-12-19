#include "ColliderEntityIndex.h"

#include "World.h"
#include "components/AgentRadius.h"
#include "components/Appearance.h"
#include "components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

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
	EXPECT_EQ(changes.added.front().placed.point(changes.added.front().chunk), fromLanding(3.0F, 4.0F));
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
	EXPECT_EQ(changes.removed[0].placed.point(changes.removed[0].chunk), fromLanding(1.0F, 1.0F));
	EXPECT_EQ(changes.removed[1].entity, destroyed);
	ASSERT_EQ(changes.added.size(), 1U);
	EXPECT_EQ(changes.added[0].entity, moved);
	EXPECT_EQ(changes.added[0].placed.point(changes.added[0].chunk), fromLanding(2.0F, 1.0F));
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
