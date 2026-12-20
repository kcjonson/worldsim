// The one rule for a spawned harvestable and the list kept of them (SpawnedThings.h): marks, a site's scan, the order
// tools, and the panel all read it.

#include "SpawnedThings.h"

#include "EntityPosition.h"
#include "World.h"
#include "components/AgentRadius.h"
#include "components/Appearance.h"
#include "components/Packaged.h"
#include "components/ResourceStack.h"
#include "components/Transform.h"

#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>

#include <vector>
#include <ecs/LandingPoints.test.h>

using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr const char* kBush = "Flora_SpawnedThingsTestBush";
		constexpr const char* kPebble = "Misc_SpawnedThingsTestPebble";

		class SpawnedThingsTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				auto& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();
				assets::AssetDefinition bush;
				bush.defName = kBush;
				bush.capabilities.harvestable = assets::HarvestableCapability{};
				bush.capabilities.harvestable->yieldDefName = "Berry";
				registry.registerTestDefinition(std::move(bush));
				assets::AssetDefinition pebble;
				pebble.defName = kPebble;
				registry.registerTestDefinition(std::move(pebble));
			}

			void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

			EntityID spawn(const char* defName, glm::vec2 at) {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, kLanding + at);
				world.addComponent<Appearance>(entity, Appearance{defName});
				return entity;
			}

			[[nodiscard]] static PlaceKey placeOf(const char* defName, glm::vec2 at) {
				return placeKey(kLanding + at, assets::AssetRegistry::Get().getDefNameId(defName));
			}

			const SpawnedHarvestables& refreshed() {
				spawned.refresh(world, assets::AssetRegistry::Get());
				return spawned;
			}

			World				world;
			SpawnedHarvestables spawned;
		};
	} // namespace

	// A bush standing on the ground is one; a pile, a mover, or a crate of the same def is not (nothing cuts them), and
	// neither is a thing no harvest takes.
	TEST_F(SpawnedThingsTest, ABushIsOneAndAPileMoverCrateOrPebbleIsNot) {
		const glm::vec2 bushAt{1.0F, 1.0F};
		const EntityID	bush = spawn(kBush, bushAt);
		world.addComponent<ResourceStack>(spawn(kBush, {2.0F, 1.0F}), ResourceStack{2});
		world.addComponent<AgentRadius>(spawn(kBush, {3.0F, 1.0F}), AgentRadius{});
		world.addComponent<Packaged>(spawn(kBush, {4.0F, 1.0F}), Packaged{});
		const EntityID pebble = spawn(kPebble, {5.0F, 1.0F});

		const auto& registry = assets::AssetRegistry::Get();
		EXPECT_TRUE(isSpawnedHarvestable(world, bush, registry));
		EXPECT_FALSE(isSpawnedHarvestable(world, pebble, registry));
		EXPECT_TRUE(isSpawnedThing(world, pebble));

		const SpawnedHarvestables& list = refreshed();
		ASSERT_EQ(list.all().size(), 1U);
		EXPECT_EQ(list.all().front().entity, bush);
		EXPECT_TRUE(list.holds(placeOf(kBush, bushAt)));
		EXPECT_FALSE(list.holds(placeOf(kBush, {2.0F, 1.0F})));
		ASSERT_NE(list.find(placeOf(kBush, bushAt)), nullptr);
		EXPECT_EQ(list.find(placeOf(kBush, bushAt))->entity, bush);

		std::vector<const SpawnedHarvestables::Entry*> inBox;
		list.inBox(kLanding + glm::vec2(0.5F, 0.5F), glm::dvec2(1.0, 1.0), inBox);
		EXPECT_EQ(inBox.size(), 1U);
		inBox.clear();
		list.inBox(kLanding + glm::vec2(1.5F, 0.5F), glm::dvec2(1.0, 1.0), inBox);
		EXPECT_TRUE(inBox.empty());
	}

	// The list is read again only when the world changes under it: a spawn, a destroy, or a component the rule reads
	// coming or going. A frame with no change reads nothing.
	TEST_F(SpawnedThingsTest, TheListIsReadAgainOnlyWhenTheWorldChanges) {
		const glm::vec2 firstAt{1.0F, 1.0F};
		const EntityID	first = spawn(kBush, firstAt);
		const uint64_t	read = refreshed().version();
		EXPECT_EQ(refreshed().version(), read) << "nothing changed";

		const glm::vec2 secondAt{2.0F, 2.0F};
		spawn(kBush, secondAt);
		EXPECT_NE(refreshed().version(), read);
		EXPECT_TRUE(spawned.holds(placeOf(kBush, secondAt)));

		world.destroyEntity(first);
		EXPECT_FALSE(refreshed().holds(placeOf(kBush, firstAt)));

		const EntityID packed = spawn(kBush, {3.0F, 3.0F});
		EXPECT_TRUE(refreshed().holds(placeOf(kBush, {3.0F, 3.0F})));
		world.addComponent<Packaged>(packed, Packaged{});
		EXPECT_FALSE(refreshed().holds(placeOf(kBush, {3.0F, 3.0F}))) << "crated, it is no longer one";
	}

	// With things standing, a refresh reads nothing unless membership could change: a pile's stack or a turn changing reads
	// nothing, and a Location given to a drawn thing reads the list again.
	TEST_F(SpawnedThingsTest, OnlyAChangeOfMembershipReadsTheListAgain) {
		spawn(kBush, {1.0F, 1.0F});
		const EntityID pile = spawn(kPebble, {2.0F, 2.0F});
		world.addComponent<ResourceStack>(pile, ResourceStack{3});
		const EntityID turned = spawn(kBush, {3.0F, 3.0F});
		const uint64_t read = refreshed().version();
		EXPECT_EQ(refreshed().version(), read) << "nothing changed";

		world.addComponent<ResourceStack>(pile, ResourceStack{1});
		world.addComponent<Rotation>(turned, Rotation{1.0F});
		EXPECT_EQ(refreshed().version(), read) << "a stack or a turn changes no one's place in the list";

		const EntityID unplaced = world.createEntity();
		world.addComponent<Appearance>(unplaced, Appearance{kBush});
		const uint64_t beforeLocation = refreshed().version();
		EXPECT_EQ(refreshed().all().size(), 2U) << "with no Location it is not on the ground";
		setPosition(world, unplaced, kLanding + glm::vec2(4.0F, 4.0F));
		EXPECT_NE(refreshed().version(), beforeLocation);
		EXPECT_TRUE(spawned.holds(placeOf(kBush, {4.0F, 4.0F})));
	}

} // namespace ecs::test
