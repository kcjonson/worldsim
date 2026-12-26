#include "WornByChoice.h"

#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/Goods.h>
#include <ecs/UniqueItems.h>
#include <ecs/components/Colonist.h>
#include <outfits/ClothingConditions.h>
#include <outfits/ColonyOutfits.h>

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim::test {

	class WornByChoiceTest : public ::testing::Test {
	  protected:
		using Slot = assets::ClothingSlot;

		void SetUp() override {
			define("Robe", {Slot::Tops, Slot::Bottoms});
			define("Pack", {});
			assets::AssetDefinition axe;
			axe.defName = "Axe";
			axe.toolType = "Axe";
			axe.itemProperties = assets::ItemProperties{};
			registry.registerTestDefinition(std::move(axe));
			ecs::setUpColonyOutfits(world, conditions);
			ana = colonist("Ana");
			bo = colonist("Bo");
		}
		void TearDown() override {
			for (ecs::Goods& each : goods) {
				ecs::spend(world, std::move(each));
			}
			registry.clear();
		}

		void define(const char* defName, std::vector<Slot> wornIn) {
			auto garment = std::make_shared<assets::GarmentDef>();
			garment->wornIn = std::move(wornIn);
			assets::AssetDefinition definition;
			definition.defName = defName;
			definition.itemProperties = assets::ItemProperties{};
			definition.garment = std::move(garment);
			registry.registerTestDefinition(std::move(definition));
		}

		ecs::EntityID colonist(const char* name) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Colonist>(entity, ecs::Colonist{name});
			ecs::joinColony(world, entity);
			return entity;
		}

		ecs::EntityID make(const char* defName) { return goods.emplace_back(ecs::makeGoods(world, defName, 1)).uniqueItems().front(); }

		std::optional<ChoiceSlot> choiceFor(ecs::EntityID item) {
			return wornByChoice(world, registry, item, [this](ecs::EntityID garment, ecs::EntityID wearer) {
				chooseWearer(world, registry, garment, wearer);
			});
		}
		/// Who the choice shows.
		std::string shown(ecs::EntityID item) {
			const std::optional<ChoiceSlot> choice = choiceFor(item);
			for (const ChoiceSlot::Option& option : choice->options) {
				if (option.value == choice->value) {
					return option.label;
				}
			}
			return "none of them";
		}
		void pick(ecs::EntityID item, const std::string& name) {
			const std::optional<ChoiceSlot> choice = choiceFor(item);
			for (const ChoiceSlot::Option& option : choice->options) {
				if (option.label == name) {
					choice->onChoose(option.value);
					return;
				}
			}
			ADD_FAILURE() << "no " << name;
		}

		outfits::ColonyOutfits& colony() { return *ecs::colonyOutfits(world); }

		assets::AssetRegistry&			  registry = assets::AssetRegistry::Get();
		const outfits::ClothingConditions conditions;
		ecs::World						  world;
		std::vector<ecs::Goods>			  goods;
		ecs::EntityID					  ana = ecs::kInvalidEntity;
		ecs::EntityID					  bo = ecs::kInvalidEntity;
	};

	TEST_F(WornByChoiceTest, OffersNobodyAndTheColonyForAGarmentAlone) {
		world.addComponent<ecs::Colonist>(world.createEntity(), ecs::Colonist{"Cy"}); // no member of the colony
		const std::optional<ChoiceSlot> choice = choiceFor(make("Robe"));
		ASSERT_TRUE(choice.has_value());
		EXPECT_EQ(choice->label, "Worn by");
		std::vector<std::string> names;
		for (const ChoiceSlot::Option& option : choice->options) {
			names.push_back(option.label);
		}
		EXPECT_EQ(names, (std::vector<std::string>{"Nobody", "Ana", "Bo"}));
		EXPECT_FALSE(choiceFor(make("Axe")).has_value());
		EXPECT_FALSE(choiceFor(make("Pack")).has_value()) << "it goes in no slot";
		EXPECT_FALSE(choiceFor(ecs::kInvalidEntity).has_value()) << "a pile of counted goods";
	}

	TEST_F(WornByChoiceTest, PickingSomebodyTellsThemAndNobodyEndsIt) {
		const ecs::EntityID robe = make("Robe");
		EXPECT_EQ(shown(robe), "Nobody");
		pick(robe, "Ana");
		EXPECT_EQ(shown(robe), "Ana");
		ASSERT_EQ(colony().clothingOf(ana).told.size(), 1U);
		EXPECT_EQ(colony().clothingOf(ana).told.front().slots, (std::vector<Slot>{Slot::Tops, Slot::Bottoms}));

		pick(robe, "Bo");
		EXPECT_EQ(shown(robe), "Bo");
		EXPECT_TRUE(colony().clothingOf(ana).told.empty());

		pick(robe, "Nobody");
		EXPECT_EQ(shown(robe), "Nobody");
		EXPECT_TRUE(colony().clothingOf(bo).told.empty());

		pick(robe, "Ana");
		colony().setSlot(ana, Slot::Bottoms, std::nullopt);
		EXPECT_EQ(shown(robe), "Nobody") << "set back to Auto on the Equipped tab";
	}

	// The panel can be a frame behind the world.
	TEST_F(WornByChoiceTest, PickingOneWhoHasLeftOrAGarmentThatIsGoneDoesNothing) {
		const ecs::EntityID				robe = make("Robe");
		const std::optional<ChoiceSlot> before = choiceFor(robe);
		ecs::leaveColony(world, bo);
		before->onChoose(before->options.back().value);
		EXPECT_EQ(shown(robe), "Nobody");
		ecs::spend(world, std::move(goods.back()));
		goods.pop_back();
		before->onChoose(before->options[1].value);
		EXPECT_TRUE(colony().clothingOf(ana).told.empty());
	}

} // namespace world_sim::test
