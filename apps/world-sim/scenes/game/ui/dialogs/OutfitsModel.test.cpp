// What the Outfits screen shows of the colony's outfits, and what each thing the player does there writes.

#include "OutfitsModel.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyClothing.h>
#include <ecs/World.h>
#include <outfits/ClothingConditions.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim::test {

	class OutfitsModelTest : public ::testing::Test {
	  protected:
		using Slot = assets::ClothingSlot;
		using Names = std::vector<std::string>;

		void SetUp() override {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.clear();
			for (const char* folder : {"garments", "materials"}) {
				registry.loadDefinitionsFromFolder(
					(test_support::repoRoot() / "assets" / "world" / folder).string(), assets::AssetChecks::Authoring
				);
			}
			ASSERT_NE(registry.getDefinition("LongCoat"), nullptr);
			ecs::setUpColonyOutfits(world, conditions);
			(void)model.refresh(world);
		}
		void TearDown() override { assets::AssetRegistry::Get().clear(); }

		outfits::ColonyOutfits& colony() { return *ecs::colonyOutfits(world); }

		const OutfitsModel::Open& opened() {
			(void)model.refresh(world);
			EXPECT_TRUE(model.opened().has_value());
			static const OutfitsModel::Open none;
			return model.opened().has_value() ? *model.opened() : none;
		}
		/// The list after a refresh, the open one marked.
		Names names() {
			(void)model.refresh(world);
			Names all;
			for (const OutfitsModel::Row& row : model.rows()) {
				all.push_back((model.opened()->id == row.id ? "> " : "") + row.name);
			}
			return all;
		}
		std::string box(Slot slot) { return opened().slots[static_cast<std::size_t>(slot)].text; }
		void		tick(Slot slot, const std::optional<outfits::TypePath>& at, bool ticked = true) {
			   model.select(slot);
			   model.tick(at, ticked);
		}
		Names dummyWears() {
			Names all;
			for (const ecs::WornLooks::Garment& garment : opened().dummy.worn->garments) {
				EXPECT_FALSE(garment.material.empty()) << garment.defName;
				all.push_back(garment.defName);
			}
			return all;
		}

		const outfits::TypePath			  kAll{};
		const outfits::TypePath			  kBoots{.branches = {}, .garment = "Boots"};
		const outfits::TypePath			  kJackets{.branches = {"Jackets"}, .garment = {}};
		const outfits::ClothingConditions conditions{};
		ecs::World						  world;
		OutfitsModel					  model;
	};

	TEST_F(OutfitsModelTest, AnOutfitIsMadeNamedCopiedAndDeleted) {
		EXPECT_FALSE(model.opened().has_value());
		EXPECT_FALSE(model.refresh(world)) << "nothing has changed since";
		model.makeNew();
		EXPECT_EQ(names(), (Names{"> New outfit"}));
		model.rename("  Logging ");
		EXPECT_EQ(names(), (Names{"> Logging"}));
		tick(Slot::Footwear, kBoots);

		model.copy();
		EXPECT_EQ(names(), (Names{"Logging", "> Logging copy"}));
		EXPECT_EQ(box(Slot::Footwear), "Boots");
		model.rename("Hauling");
		tick(Slot::Footwear, kBoots, false);
		EXPECT_EQ(names(), (Names{"> Hauling", "Logging"})) << "by name";
		model.open(model.rows().back().id);
		EXPECT_EQ(box(Slot::Footwear), "Boots") << "the copy is an outfit of its own";

		model.open(model.rows().front().id);
		(void)opened();
		model.remove();
		EXPECT_EQ(names(), (Names{"> Logging"}));
		model.remove();
		EXPECT_EQ(names(), Names{});
		EXPECT_FALSE(model.opened().has_value());
	}

	TEST_F(OutfitsModelTest, TheNextOpensWhenOneIsDeletedWhoeverDidIt) {
		for (const char* name : {"Winter", "Combat", "Logging"}) {
			colony().createOutfit(name);
		}
		EXPECT_EQ(names(), (Names{"> Combat", "Logging", "Winter"}));
		model.open(model.rows()[1].id);
		EXPECT_EQ(names(), (Names{"Combat", "> Logging", "Winter"}));
		colony().deleteOutfit(model.opened()->id);
		EXPECT_EQ(names(), (Names{"Combat", "> Winter"}));
		model.remove();
		EXPECT_EQ(names(), (Names{"> Combat"})) << "the last, with none after it";
	}

	TEST_F(OutfitsModelTest, TwoOutfitsNeverHaveOneName) {
		colony().createOutfit("Winter");
		model.makeNew();
		model.makeNew();
		EXPECT_EQ(names(), (Names{"New outfit", "> New outfit 2", "Winter"}));
		EXPECT_FALSE(model.canRename("winter"));
		EXPECT_FALSE(model.canRename("  "));
		EXPECT_TRUE(model.canRename("new outfit 2")) << "its own";
		model.rename("winter");
		EXPECT_EQ(opened().name, "New outfit 2");

		model.rename(std::string(28, 'W'));
		model.copy();
		EXPECT_EQ(opened().name, std::string(23, 'W') + " copy") << "as long as a name may be";
		(void)opened();
		model.open(model.rows().back().id);
		model.copy();
		EXPECT_EQ(opened().name, std::string(21, 'W') + " copy 2");
	}

	// Nothing ticked is a box like any other; no box ticked is no say.
	TEST_F(OutfitsModelTest, ASlotSaysWhatIsTickedOrADash) {
		model.makeNew();
		EXPECT_EQ(box(Slot::Outerwear), "-");
		EXPECT_TRUE(opened().slots[static_cast<std::size_t>(Slot::Outerwear)].isEmpty);
		EXPECT_EQ(opened().sidebar.heading, "Tops");
		tick(Slot::Outerwear, kJackets);
		EXPECT_EQ(opened().sidebar.heading, "Outerwear");
		EXPECT_FALSE(opened().sidebar.types.empty());
		EXPECT_TRUE(opened().sidebar.choices.empty());
		tick(Slot::Outerwear, std::nullopt);
		EXPECT_EQ(box(Slot::Outerwear), "Jackets, Nothing");
		tick(Slot::Outerwear, kJackets, false);
		EXPECT_EQ(box(Slot::Outerwear), "Nothing");
		EXPECT_FALSE(opened().slots[static_cast<std::size_t>(Slot::Outerwear)].isEmpty);
		tick(Slot::Outerwear, std::nullopt, false);
		EXPECT_EQ(box(Slot::Outerwear), "-");
		EXPECT_EQ(box(Slot::Tops), "-");
	}

	TEST_F(OutfitsModelTest, TheDummyWearsOneOfWhatIsTickedInEachSlot) {
		model.makeNew();
		EXPECT_EQ(dummyWears(), Names{});
		tick(Slot::Outerwear, kAll);
		tick(Slot::Footwear, kBoots);
		tick(Slot::Tops, std::nullopt);
		EXPECT_EQ(dummyWears(), (Names{"Boots", "LongCoat"})) << "innermost first";
		tick(Slot::Outerwear, kAll, false);
		tick(Slot::Outerwear, kJackets);
		EXPECT_EQ(dummyWears(), (Names{"Boots", "PaddedJacket"}));
	}

	// One that goes in two slots is no example where the other slot asks for something else.
	TEST_F(OutfitsModelTest, TheDummyWearsNothingAnotherSlotRulesOut) {
		assets::AssetDefinition dress;
		dress.defName = "Dress";
		dress.label = "Dress";
		dress.itemProperties = assets::ItemProperties{};
		dress.itemProperties->stackSize = 1;
		auto garment = std::make_shared<assets::GarmentDef>();
		garment->wornIn = {Slot::Tops, Slot::Bottoms};
		garment->type = {"Dresses"};
		garment->materialGroup = "cloth";
		dress.garment = garment;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(dress));
		model = {}; // its types are read as it starts
		(void)model.refresh(world);
		model.makeNew();
		tick(Slot::Tops, kAll);
		EXPECT_EQ(dummyWears(), (Names{"Dress"}));
		tick(Slot::Bottoms, outfits::TypePath{.branches = {}, .garment = "Trousers"});
		EXPECT_EQ(dummyWears(), (Names{"Shirt", "Trousers"}));
	}

} // namespace world_sim::test
