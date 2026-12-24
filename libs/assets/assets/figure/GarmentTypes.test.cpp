// The tree of garment types (GarmentTypes.h): the shipped garments', and one that grows by what a mod loads.

#include "assets/figure/GarmentTypes.h"

#include "assets/AssetRegistry.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace assets;

namespace {

	class GarmentTypesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			registry.clear();
			registry.loadDefinitionsFromFolder((test_support::repoRoot() / "assets" / "world" / "garments").string(), AssetChecks::Authoring);
		}
		void TearDown() override { registry.clear(); }

		void write(const std::string& defName, const std::string& label, const std::string& worn) {
			const std::filesystem::path folder = mod.path() / defName;
			std::filesystem::create_directories(folder);
			std::ofstream(folder / (defName + ".xml"))
				<< "<AssetDefinitions><AssetDef><defName>" << defName << "</defName><label>" << label
				<< "</label><assetType>garment</assetType><category>Clothing</category><item><stackSize>1</stackSize><mass>1</mass></item>"
				   "<garment fits=\"Human\" materialGroup=\"cloth\" "
				<< worn << "><color name=\"main\"/><plate bone=\"torso\" from=\"0\" to=\"1\" standOff=\"0.01\"/></garment></AssetDef></AssetDefinitions>";
		}

		/// A branch as "Name(children)", a garment as "Label=DefName".
		static std::string written(const GarmentType& type) {
			if (!type.garment.empty()) {
				EXPECT_TRUE(type.children.empty()) << type.name;
				return type.name + "=" + type.garment;
			}
			std::string children;
			for (const GarmentType& child : type.children) {
				children += (children.empty() ? "" : ", ") + written(child);
			}
			return type.name + "(" + children + ")";
		}

		std::string treeOf(ClothingSlot slot) { return written(garmentTypes(registry, slot)); }

		test_support::TempFolder mod{"garment-types"};
		AssetRegistry&			 registry = AssetRegistry::Get();
	};

	TEST_F(GarmentTypesTest, EachShippedGarmentIsInTheTreeOfItsSlot) {
		EXPECT_EQ(treeOf(ClothingSlot::Underwear), "All underwear(Underclothes=Underclothes)");
		EXPECT_EQ(treeOf(ClothingSlot::Tops), "All tops(Shirts(Shirt=Shirt))");
		EXPECT_EQ(treeOf(ClothingSlot::Bottoms), "All bottoms(Trousers=Trousers)");
		EXPECT_EQ(treeOf(ClothingSlot::Footwear), "All footwear(Boots=Boots, Shoes=Shoes)");
		EXPECT_EQ(treeOf(ClothingSlot::Midlayer), "All midlayers(Armour(Breastplate=Breastplate))");
		EXPECT_EQ(treeOf(ClothingSlot::Outerwear), "All outerwear(Coats(Long Coat=LongCoat), Jackets(Padded Jacket=PaddedJacket))");
		EXPECT_EQ(treeOf(ClothingSlot::Head), "All headwear(Helmets(Helmet=Helmet))");
		// None ships for these, and a pack is no clothing.
		EXPECT_EQ(treeOf(ClothingSlot::Belt), "All belts()");
		EXPECT_EQ(treeOf(ClothingSlot::Hands), "All handwear()");
		EXPECT_EQ(treeOf(ClothingSlot::Neck), "All neckwear()");
		EXPECT_EQ(treeOf(ClothingSlot::Face), "All facewear()");
		EXPECT_EQ(treeOf(ClothingSlot::Eyes), "All eyewear()");
	}

	TEST_F(GarmentTypesTest, AModsGarmentIsUnderTheBranchesItNames) {
		write("RedCoat", "Red Bulletproof Coat", "wornIn=\"Outerwear\" type=\"Coats/Bulletproof Coats\"");
		write("OtherLongCoat", "Long Coat", "wornIn=\"Outerwear\" type=\"Coats\"");
		write("Anorak", "Anorak", "wornIn=\"Outerwear\"");
		write("Dress", "Dress", "wornIn=\"Tops Bottoms\" type=\"Dresses\"");
		registry.loadDefinitionsFromFolder(mod.path().string(), AssetChecks::Authoring);
		EXPECT_EQ(
			treeOf(ClothingSlot::Outerwear),
			"All outerwear(Coats(Bulletproof Coats(Red Bulletproof Coat=RedCoat), Long Coat=LongCoat, Long Coat=OtherLongCoat), "
			"Jackets(Padded Jacket=PaddedJacket), Anorak=Anorak)"
		);
		EXPECT_EQ(treeOf(ClothingSlot::Tops), "All tops(Dresses(Dress=Dress), Shirts(Shirt=Shirt))");
		EXPECT_EQ(treeOf(ClothingSlot::Bottoms), "All bottoms(Dresses(Dress=Dress), Trousers=Trousers)");
	}

} // namespace
