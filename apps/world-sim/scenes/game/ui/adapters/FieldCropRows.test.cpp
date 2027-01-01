#include "FieldCropRows.h"

#include <assets/AssetRegistry.h>
#include <construction/ConstructionPoints.test.h>
#include <ecs/ColonyMembership.h>
#include <ecs/FieldSeed.test.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/World.h>
#include <ecs/components/Knowledge.h>
#include <ecs/components/Memory.h>
#include <ecs/systems/StripSystem.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim::test {

	using ecs::test::kLanding;

	class FieldCropRowsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			crop = ecs::test::defineCrop();
			const auto added = store.add(construction::test::landingFrame(), {{0, 0}, {10'000, 0}, {10'000, 8000}, {0, 8000}}, 0);
			ASSERT_EQ(added.refusal, "");
			id = added.id;
			world.registerSystem<ecs::StripSystem>().setFields(&store, &worked);
		}
		void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

		/// Another plant that can be grown.
		std::uint32_t defineAnother(const char* defName, const char* label) {
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition plant = *registry.getDefinition(ecs::test::kCrop);
			plant.defName = defName;
			plant.label = label;
			registry.registerTestDefinition(std::move(plant));
			return registry.getDefNameId(defName);
		}

		ecs::EntityID whoHasSeen(std::uint32_t definition) {
			const ecs::EntityID somebody = world.createEntity();
			world.addComponent<ecs::Knowledge>(somebody).learn(definition);
			world.addComponent<ecs::Memory>(somebody, ecs::Memory{});
			return somebody;
		}

		ChoiceSlot choice() {
			return cropChoice(world, *store.get(id), [this](fields::FieldId field, std::uint32_t picked) {
				EXPECT_EQ(store.setCrop(field, picked), "");
			});
		}
		std::vector<std::string> offered() {
			std::vector<std::string> labels;
			for (const ChoiceSlot::Option& option : choice().options) {
				labels.push_back(option.label);
			}
			return labels;
		}
		std::optional<std::string> seed() { return seedText(world, *store.get(id)); }

		ecs::World			 world;
		fields::FieldStore	 store{fields::test::kRules};
		fields::WorkedGround worked;
		fields::FieldId		 id = fields::kInvalidField;
		std::uint32_t		 crop = 0;
	};

	// Without it the player is offered what nobody has met, or can't be rid of a choice.
	TEST_F(FieldCropRowsTest, OffersNoneAndEachPlantAColonistHasSeenThatCanBeGrown) {
		using Labels = std::vector<std::string>;
		const std::uint32_t another = defineAnother("Test_Another", "Another Crop");
		whoHasSeen(crop); // no colonist
		EXPECT_EQ(offered(), Labels{"None"});
		ecs::joinColony(world, whoHasSeen(crop));
		ecs::joinColony(world, whoHasSeen(crop));
		ecs::joinColony(world, whoHasSeen(assets::AssetRegistry::Get().getDefNameId(ecs::test::kSeed)));
		EXPECT_EQ(offered(), (Labels{"None", "Test Crop"}));
		ecs::joinColony(world, whoHasSeen(another));
		EXPECT_EQ(offered(), (Labels{"None", "Another Crop", "Test Crop"}));

		EXPECT_EQ(choice().value, "");
		choice().onChoose(ecs::test::kCrop);
		EXPECT_EQ(store.get(id)->crop, crop);
		EXPECT_EQ(choice().value, ecs::test::kCrop);
		choice().onChoose("");
		EXPECT_EQ(store.get(id)->crop, 0U);
	}

	// Without it a field's crop shows as none once all who had seen it are gone.
	TEST_F(FieldCropRowsTest, AFieldsOwnCropIsAlwaysListed) {
		ASSERT_EQ(store.setCrop(id, crop), "");
		EXPECT_EQ(offered(), (std::vector<std::string>{"None", "Test Crop"}));
	}

	// Without it nothing tells the player why a field with a crop isn't tilled.
	TEST_F(FieldCropRowsTest, SaysHowMuchOfTheFieldTheSeedInStorageCovers) {
		EXPECT_EQ(seed(), std::nullopt) << "no crop";
		ASSERT_EQ(store.setCrop(id, crop), "");
		EXPECT_EQ(seed(), "No known source");
		const ecs::EntityID somebody = whoHasSeen(crop);
		ecs::joinColony(world, somebody);
		const auto& registry = assets::AssetRegistry::Get();
		world.getComponent<ecs::Memory>(somebody)->rememberWorldEntity(
			kLanding + glm::vec2{20.0F, 0.0F}, crop, registry.getCapabilityMask(crop)
		);
		EXPECT_EQ(seed(), "none in storage");
		const ecs::EntityID container = ecs::test::seedStoreAt(world, kLanding, 11);
		EXPECT_EQ(seed(), "covers about 22 of 80 m\xC2\xB2");
		const auto second = store.add(construction::test::landingFrame(), {{0, 9000}, {10'000, 9000}, {10'000, 13'060}, {0, 13'060}}, 0);
		ASSERT_EQ(second.refusal, "");
		ASSERT_EQ(store.setCrop(second.id, crop), "");
		EXPECT_EQ(seedText(world, *store.get(second.id)), "covers about 0 of 40 m\xC2\xB2");
		ecs::test::setSeedIn(world, container, 50);
		EXPECT_EQ(seed(), "covers about 80 of 80 m\xC2\xB2");
		EXPECT_EQ(seedText(world, *store.get(second.id)), "covers about 20 of 40 m\xC2\xB2");
		ecs::test::setSeedIn(world, container, 1000);
		EXPECT_EQ(seed(), "covers about 80 of 80 m\xC2\xB2");
		EXPECT_EQ(seedText(world, *store.get(second.id)), "covers about 40 of 40 m\xC2\xB2") << "40.6, both rounded down";
	}

} // namespace world_sim::test
