// What a garment is made of when nothing says, and what it is drawn in, and logged, when that is nothing.

#include "assets/figure/FigureLook.h"

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/RecipeRegistry.h"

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
				load();
				ASSERT_NE(registry.getDefinition("Human")->figure, nullptr);
				ASSERT_NE(registry.getDefinition("Cape")->garment, nullptr);
			}
			void TearDown() override { registry.clear(); }

			void load() {
				registry.clear();
				const std::filesystem::path world = test_support::repoRoot() / "assets" / "world";
				for (const std::filesystem::path& folder : {world / "creatures" / "Human", world / "garments", world / "materials", mod.path()}) {
					registry.loadDefinitionsFromFolder(folder.string(), AssetChecks::Authoring);
				}
			}

			/// The log's lines that say "drawn magenta" while `run` runs.
			template <typename Run>
			static std::vector<std::string> magentaLines(const Run& run) {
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
				run();
				cedar::Logger::setSink(nullptr, nullptr);
				return lines;
			}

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

	TEST_F(FigureLookTest, AGarmentOfNoMaterialIsAColourNoClothHasAndLoggedOnceALoad) {
		cedar::Color lost;
		const auto	 drawAll = [&] {
			  lost = garmentColors(registry, "Cape", "").front();
			  for (const char* material : {"", "Gone", "Gone", "BagOfRags"}) {
				  EXPECT_EQ(garmentColors(registry, "Cape", material).front().toVec4(), lost.toVec4()) << material;
			  }
		};
		const std::vector<std::string> lines = magentaLines(drawAll);
		ASSERT_EQ(lines.size(), 3U) << "once for each";
		EXPECT_NE(lines[0].find("Cape is made of nothing"), std::string::npos) << lines[0];
		EXPECT_NE(lines[1].find("Cape is made of 'Gone'"), std::string::npos) << lines[1];
		load();
		EXPECT_EQ(magentaLines(drawAll), lines) << "still broken after a reload";

		for (const std::string& name : registry.getDefinitionNames()) {
			const AssetDefinition& item = *registry.getDefinition(name);
			if (item.itemProperties.has_value() && item.itemProperties->color.has_value()) {
				const cedar::Color cloth = item.itemProperties->color->value;
				EXPECT_GT(std::hypot(cloth.r - lost.r, cloth.g - lost.g, cloth.b - lost.b), 0.5F) << name;
			}
		}
	}

	// Two shirts of one cloth share a mesh, another cloth has its own, and one of nothing said is the usual cloth's.
	TEST_F(FigureLookTest, AGarmentByItselfIsATemplateForEachMaterial) {
		ASSERT_TRUE(loadShippedViewConfig());
		const uint32_t rust = registry.garmentTemplate("Shirt", "RustLinen");
		const uint32_t denim = registry.garmentTemplate("Shirt", "BlueDenim");
		EXPECT_NE(rust, denim);
		EXPECT_EQ(registry.garmentTemplate("Shirt", "BlueDenim"), denim);
		EXPECT_EQ(registry.garmentTemplate("Shirt", ""), rust);
		EXPECT_EQ(registry.templateId("Shirt", {}), rust);

		const auto holds = [&](uint32_t id, const char* material) {
			const cedar::TessellatedMesh* mesh = registry.getTemplate(id);
			const cedar::Color			  main = garmentColors(registry, "Shirt", material).front();
			return mesh != nullptr && std::ranges::any_of(mesh->colors, [&](const cedar::Color& color) {
				return std::hypot(color.r - main.r, color.g - main.g, color.b - main.b) < 0.01F;
			});
		};
		EXPECT_TRUE(holds(denim, "BlueDenim"));
		EXPECT_FALSE(holds(denim, "RustLinen"));
		EXPECT_EQ(registry.getDefinition("Shirt")->detailLevels, registry.getDefinition("Human")->figure->detailLevels);
		EXPECT_NE(registry.getSilhouette(denim), nullptr) << "for its outline and its hit area";
	}

	// A craft has no material to give, so a mod whose recipe makes a garment is told when the recipe loads.
	TEST_F(FigureLookTest, ARecipeThatMakesAGarmentLoadsWithAWarning) {
		const test_support::TempFolder recipes{"figure-look-recipes"};
		const auto					   recipe = [&](const std::string& name, const std::string& output) {
			std::ofstream(recipes.path() / (name + ".xml")) << "<RecipeDef><defName>" << name << "</defName><outputs><output thing=\"" << output
															<< "\"/></outputs><workAmount>1</workAmount></RecipeDef>";
		};
		recipe("SewCape", "Cape");
		recipe("WeaveDenim", "BlueDenim");
		const std::vector<std::string> lines =
			magentaLines([&] { EXPECT_TRUE(RecipeRegistry::Get().loadRecipesFromFolder(recipes.path())); });
		ASSERT_EQ(lines.size(), 1U);
		EXPECT_NE(lines[0].find("\"SewCape\"> makes the garment Cape"), std::string::npos) << lines[0];
		RecipeRegistry::Get().clear();
	}

} // namespace assets
