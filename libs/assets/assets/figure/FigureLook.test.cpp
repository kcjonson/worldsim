// What a garment is made of when nothing says, and what it is drawn in when that is nothing.

#include "assets/figure/FigureLook.h"

#include "assets/AssetRegistry.h"

#include <cedar/utils/Log.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace assets {

	namespace {

		class FigureLookTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				write("Cape", R"(<label>Cape</label><assetType>garment</assetType><category>Clothing</category>
					<item><stackSize>1</stackSize><mass>1</mass></item>
					<garment fits="Human" kind="cape" places="neck" layer="Over" materialGroup="cloth"><color name="main"/>
					<piece bone="torso" from="0" to="1" standOff="0.01"/></garment>)");
				write("BagOfRags", "<assetType>simple</assetType><item/><placement><groups><group>cloth</group></groups></placement>");
				registry.clear();
				const std::filesystem::path world = test_support::repoRoot() / "assets" / "world";
				for (const std::filesystem::path& folder : {world / "creatures" / "Human", world / "garments", world / "materials", mod.path()}) {
					registry.loadDefinitionsFromFolder(folder.string(), AssetChecks::Authoring);
				}
				ASSERT_NE(registry.getDefinition("Human")->figure, nullptr);
				ASSERT_NE(registry.getDefinition("Cape")->garment, nullptr);
			}
			void TearDown() override { registry.clear(); }

			void write(const std::string& name, const std::string& body) const {
				std::filesystem::create_directories(mod.path() / name);
				std::ofstream(mod.path() / name / (name + ".xml"))
					<< "<AssetDefinitions><AssetDef><defName>" << name << "</defName>" << body << "</AssetDef></AssetDefinitions>";
			}

			test_support::TempFolder mod{"figure-look"};
			AssetRegistry&			 registry = AssetRegistry::Get();
		};

	} // namespace

	TEST_F(FigureLookTest, AGarmentIsUsuallyMadeOfTheWardrobesFirstElseTheFirstMaterialOfItsGroup) {
		EXPECT_EQ(usualMaterial(registry, "Shirt"), "RustLinen") << "the wardrobe's";
		EXPECT_EQ(usualMaterial(registry, "Cape"), "BlueDenim") << "no row, and rags have no colour";
		EXPECT_EQ(usualMaterial(registry, "BlueDenim"), "") << "no garment";
	}

	TEST_F(FigureLookTest, AGarmentOfNoMaterialIsAColourNoClothHasAndLoggedOnce) {
		std::vector<std::string> lines;
		cedar::Logger::setSink(
			[](void* context, const cedar::LogRecord& record) {
				const std::string line = record.message;
				if (line.find("drawn magenta") != std::string::npos) {
					static_cast<std::vector<std::string>*>(context)->push_back(line);
				}
			},
			&lines
		);
		const cedar::Color lost = garmentColors(registry, "Cape", "").front();
		for (const char* material : {"", "Gone", "Gone", "BagOfRags"}) {
			EXPECT_EQ(garmentColors(registry, "Cape", material).front().toVec4(), lost.toVec4()) << material;
		}
		cedar::Logger::setSink(nullptr, nullptr);
		ASSERT_EQ(lines.size(), 3U) << "once for each";
		EXPECT_NE(lines[0].find("Cape is made of nothing"), std::string::npos) << lines[0];
		EXPECT_NE(lines[1].find("Cape is made of 'Gone'"), std::string::npos) << lines[1];

		for (const std::string& name : registry.getDefinitionNames()) {
			const AssetDefinition& item = *registry.getDefinition(name);
			if (item.itemProperties.has_value() && item.itemProperties->color.has_value()) {
				const cedar::Color cloth = item.itemProperties->color->value;
				EXPECT_GT(std::hypot(cloth.r - lost.r, cloth.g - lost.g, cloth.b - lost.b), 0.5F) << name;
			}
		}
	}

} // namespace assets
