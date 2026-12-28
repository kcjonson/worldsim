#include "KeptPlaces.h"

#include "ColonyMembership.h"
#include "EntityPosition.h"
#include "GoalTaskRegistry.h"
#include "LandingPoints.test.h"
#include "UniqueItems.h"
#include "World.h"
#include "WorldSource.h"
#include "components/Appearance.h"
#include "components/Memory.h"
#include "components/Owner.h"
#include "components/Task.h"
#include "components/UniqueItem.h"
#include "systems/MarkSystem.h"
#include "systems/VisionSystem.h"

#include <assets/AssetRegistry.h>

#include <glm/vec2.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ecs::test {

	namespace {

		class KeptPlacesTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();
				GoalTaskRegistry::Get().clear();
				bush = registry.registerSyntheticDefinition("Test_KeptBush", 1U);
				chest = registry.registerSyntheticDefinition("Test_KeptChest", Memory::kStorageBit);
				assets::AssetDefinition bed;
				bed.defName = "Test_KeptBed";
				bed.capabilities.sleepable = assets::SleepableCapability{};
				registry.registerTestDefinition(std::move(bed));

				colonist = addColonist({0.0F, 0.0F});
				fellow = addColonist({500.0F, 0.0F});
			}
			void TearDown() override {
				marks.registry().clear();
				GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

			EntityID addColonist(glm::vec2 at) {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, kLanding + at);
				world.addComponent<Memory>(entity, Memory{});
				world.addComponent<Task>(entity, Task{});
				joinColony(world, entity);
				return entity;
			}
			EntityID addThing(glm::vec2 at, const std::string& defName) {
				const EntityID entity = world.createEntity();
				setPosition(world, entity, kLanding + at);
				Appearance appearance;
				appearance.defName = defName;
				world.addComponent<Appearance>(entity, appearance);
				return entity;
			}
			PlaceKey remember(glm::vec2 at, std::uint32_t defNameId) {
				const std::uint16_t capabilities = assets::AssetRegistry::Get().getCapabilityMask(defNameId);
				world.getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + at, defNameId, capabilities);
				return placeKey(kLanding + at, defNameId);
			}

			// The first things he saw, far off, each what it is named for only if `isNeeded`; then a bush that is nothing to
			// anybody, and bushes until he is full.
			std::vector<std::pair<std::string, PlaceKey>> fill(bool isNeeded) {
				std::vector<std::pair<std::string, PlaceKey>> first;
				first.emplace_back("marked", remember({1000.0F, 0.0F}, bush));
				first.emplace_back("claimed by him", remember({1000.0F, 5.0F}, bush));
				const EntityID container = addThing({1000.0F, 10.0F}, "Test_KeptChest");
				first.emplace_back("claimed by another", remember({1000.0F, 10.0F}, chest));
				const EntityID bed = addThing({1000.0F, 15.0F}, "Test_KeptBed");
				first.emplace_back("his bed", remember({1000.0F, 15.0F}, assets::AssetRegistry::Get().getDefNameId("Test_KeptBed")));
				first.emplace_back("where his tool lies", remember({1000.0F, 20.0F}, bush));
				first.emplace_back("claimed by work put down", remember({1000.0F, 25.0F}, bush));
				unneeded = remember({1000.0F, 30.0F}, bush);
				if (isNeeded) {
					marks.registry().mark(assets::EntryHandle<assets::MarkEntry>{0}, bush, kLanding + glm::vec2(1000.0F, 0.0F), 0.0);
					EXPECT_TRUE(world.getComponent<Task>(colonist)->claims.push(Claim::use(first[1].second)));
					EXPECT_TRUE(world.getComponent<Task>(fellow)->claims.push(Claim::sourceQuantity(container, bush, 1)));
					SuspendedWork putDown;
					EXPECT_TRUE(putDown.claims.push(Claim::use(first[5].second)));
					world.getComponent<Task>(fellow)->load.push_back(putDown);
					setOwner(world, bed, colonist);
					const EntityID tool = world.createEntity();
					world.addComponent<UniqueItem>(tool, UniqueItem{});
					setOwner(world, tool, colonist);
					world.getComponent<Memory>(colonist)->rememberOwnTool(tool, first[4].second);
				}
				for (int more = 0; world.getComponent<Memory>(colonist)->worldEntityCount() < Memory::kMaxWorldEntities; ++more) {
					remember({2000.0F + static_cast<float>(more % 100), static_cast<float>(more / 100)}, bush);
				}
				return first;
			}

			void expectKept(const std::vector<std::pair<std::string, PlaceKey>>& first, bool isNeeded) {
				const Memory& memory = *world.getComponent<Memory>(colonist);
				EXPECT_EQ(memory.worldEntityCount(), Memory::kMaxWorldEntities);
				EXPECT_EQ(memory.getWorldEntity(unneeded), nullptr);
				for (const auto& [what, key] : first) {
					EXPECT_EQ(memory.getWorldEntity(key) != nullptr, isNeeded) << what;
				}
			}

			void dropNeeds() {
				marks.registry().clear();
				world.getComponent<Task>(colonist)->claims.clear();
				world.getComponent<Task>(fellow)->claims.clear();
				world.getComponent<Task>(fellow)->load.clear();
				std::vector<EntityID> owned;
				world.visitEach<Owner>([&](EntityID thing, const Owner&) {
					owned.push_back(thing);
					return true;
				});
				for (const EntityID thing : owned) {
					setOwner(world, thing, kInvalidEntity);
				}
			}

			World		  world;
			MarkSystem&	  marks = world.registerSystem<MarkSystem>();
			VisionSystem& vision = world.registerSystem<VisionSystem>();
			std::uint32_t bush = 0;
			std::uint32_t chest = 0;
			EntityID	  colonist = kInvalidEntity;
			EntityID	  fellow = kInvalidEntity;
			PlaceKey	  unneeded;
		};

	} // namespace

	TEST_F(KeptPlacesTest, SeeingMoreThanHeCanRememberTakesNoneOfThem) {
		for (const bool isNeeded : {true, false}) {
			SCOPED_TRACE(isNeeded ? "needed" : "not needed");
			world.getComponent<Memory>(colonist)->clear();
			const auto first = fill(isNeeded);
			for (int pile = 0; pile < 20; ++pile) {
				addThing({static_cast<float>(pile), isNeeded ? 3.0F : -3.0F}, "Test_KeptBush");
			}
			vision.rememberArea(colonist, kLanding, 25.0F);
			expectKept(first, isNeeded);
			dropNeeds();
		}
	}

	TEST_F(KeptPlacesTest, LearningOfAPileLaidDownBesideHimTakesNoneOfThem) {
		for (const bool isNeeded : {true, false}) {
			SCOPED_TRACE(isNeeded ? "needed" : "not needed");
			world.getComponent<Memory>(colonist)->clear();
			const auto first = fill(isNeeded);
			for (int pile = 0; pile < 20; ++pile) {
				rememberLandedPile(world, bush, kLanding + glm::vec2(static_cast<float>(pile), 1.0F), kLanding);
			}
			expectKept(first, isNeeded);
			dropNeeds();
		}
	}

	TEST_F(KeptPlacesTest, LearningWhereHisBedStandsTakesNoneOfThem) {
		const auto first = fill(true);
		Memory&	   memory = *world.getComponent<Memory>(colonist);
		const PlaceKey hisBed = first[3].second;
		memory.forgetWorldEntity(kLanding + glm::vec2(1000.0F, 15.0F), hisBed.defNameId);
		remember({-1000.0F, 0.0F}, bush);
		ASSERT_EQ(memory.worldEntityCount(), Memory::kMaxWorldEntities);
		EntityID bed = kInvalidEntity;
		world.visitEach<Owner>([&](EntityID thing, const Owner&) {
			bed = isBed(world, thing) ? thing : bed;
			return true;
		});
		rememberOwnBed(world, bed);
		expectKept(first, true);
	}

} // namespace ecs::test
