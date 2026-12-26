#pragma once

// The shipped wardrobe dresses everyone alike, so a test of the roll writes one of its own, of stand-in materials, over a
// copy of the Human: four starts by weight, several materials a garment, and outfits that name their own.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>
#include <utility>

namespace ecs::test {

	/// `assets` holds a copy of the Human in Human/. Writes the stand-ins beside it and the wardrobe into its def.
	inline void writeVariedWardrobe(const std::filesystem::path& assets) {
		for (const auto& [name, group] : {std::pair{"ClothA", "cloth"}, std::pair{"ClothB", "cloth"}, std::pair{"ClothC", "cloth"},
										  std::pair{"ClothD", "cloth"}, std::pair{"ClothE", "cloth"}, std::pair{"HideA", "leather"},
										  std::pair{"HideB", "leather"}}) {
			std::filesystem::create_directories(assets / name);
			std::ofstream(assets / name / (std::string(name) + ".xml"))
				<< "<AssetDefinitions><AssetDef><defName>" << name << "</defName><assetType>simple</assetType><item><color name=\"" << name
				<< "\">#808080</color></item><placement><groups><group>" << group << "</group></groups></placement></AssetDef></AssetDefinitions>";
		}

		const std::filesystem::path file = assets / "Human" / "Human.xml";
		std::stringstream			read;
		read << std::ifstream(file, std::ios::binary).rdbuf();
		std::string text = read.str();
		const auto	replace = [&](const std::string& from, const std::string& to) {
			 const size_t at = text.find(from);
			 ASSERT_NE(at, std::string::npos) << from;
			 text.replace(at, from.size(), to);
		};
		replace(R"(<wear garment="Shirt" material="MaterialOne"/>)", R"(<wear garment="Shirt" material="ClothC"/>)"); // Guard's
		replace(R"(<wear garment="Trousers" material="MaterialTwo"/>)", R"(<wear garment="Trousers" material="ClothE"/>)");
		replace(R"(<wear garment="Trousers" material="MaterialTwo"/>)", R"(<wear garment="Trousers" material="ClothD"/>)"); // Traveller's
		replace(R"(<wear garment="Shirt" material="MaterialOne"/>)", R"(<wear garment="Shirt" material="ClothC"/>)");

		const size_t end = text.find("</wardrobe>");
		const size_t start = text.rfind("<wardrobe>", end); // the outfits comment names it too
		ASSERT_TRUE(start != std::string::npos && end != std::string::npos);
		text.replace(start, end - start, R"(<wardrobe>
			<start outfit="Settler" weight="5"/>
			<start outfit="Coat" weight="2"/>
			<start outfit="Jacket" weight="2"/>
			<start outfit="Traveller" weight="1"/>
			<materials garment="Shirt" values="ClothA ClothB ClothC"/>
			<materials garment="Trousers" values="ClothD ClothE"/>
			<materials garment="LongCoat" values="ClothA ClothD"/>
			<materials garment="PaddedJacket" values="ClothB ClothE"/>
			<materials garment="Underclothes" values="ClothA"/>
			<materials garment="Shoes" values="HideA HideB"/>
			<materials garment="Boots" values="HideA HideB"/>
			<materials garment="Backpack" values="MaterialTwo"/>
			<materials garment="Breastplate" values="MaterialTwo"/>
			<materials garment="Helmet" values="MaterialTwo"/>
		)");
		std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
	}

} // namespace ecs::test
