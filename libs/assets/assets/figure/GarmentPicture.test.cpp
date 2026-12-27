// A garment by itself: whole, from the front, nobody in it, cheap enough to lie on the ground by the dozen, and fitted to a
// box for a ui.

#include "assets/figure/GarmentPicture.h"

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureLook.h"
#include "assets/figure/GarmentDrawings.test.h"

#include <cedar/vector/MeshBounds.h>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace assets {

	namespace {

		class GarmentPictureTest : public ::testing::Test {
		  protected:
			static void SetUpTestSuite() {
				static test_support::TempFolder folder{"garment-picture"};
				human = new HumanFigure(loadHumanFigure());
				addTestGarments(*human, folder.path());
			}
			static void TearDownTestSuite() {
				delete human;
				human = nullptr;
			}
			void SetUp() override {
				ASSERT_NE(human->figure, nullptr);
				ASSERT_EQ(human->report.errorCount(), 0) << human->report.issues.front().message;
			}

			/// The level the default zoom draws.
			[[nodiscard]] static uint8_t defaultLevel() {
				const std::vector<float>& levels = human->figure->detailLevels;
				return static_cast<uint8_t>(std::ranges::find(levels, 24.0F) - levels.begin());
			}
			[[nodiscard]] static uint8_t finestLevel() { return static_cast<uint8_t>(human->figure->detailLevels.size() - 1); }

			[[nodiscard]] static FigureMesh picture(const std::string& garment, uint8_t level) {
				const FigureWorn worn = human->worn(garment);
				FigureMesh		 built;
				built.mesh = buildGarmentPicture(*worn.garment, worn.colors, *human->figure, level, human->view);
				return built;
			}

			/// The picture of a garment that is not one of testGarments, in the colour of its cloth.
			[[nodiscard]] static cedar::TessellatedMesh pictureOf(const TestGarment& garment, uint8_t level) {
				const test_support::TempFolder			folder{"garment-picture-odd"};
				ValidationReport						report;
				const std::shared_ptr<const GarmentDef> loaded = loadTestGarment(folder.path(), garment, report);
				if (loaded == nullptr) {
					ADD_FAILURE() << garment.name << ": " << (report.issues.empty() ? "" : report.issues.front().message);
					return {};
				}
				const std::shared_ptr<const GarmentDef> cut = cutForHim(*human, *loaded);
				const FigureWorn						worn = wornGarment(*cut, *parseRgbHexColor(garment.main));
				return buildGarmentPicture(*worn.garment, worn.colors, *human->figure, level, human->view);
			}

			static HumanFigure* human;
		};

		HumanFigure* GarmentPictureTest::human = nullptr;

		float brightness(const std::optional<cedar::Color>& color) { return color.has_value() ? color->r + color->g + color->b : -1.0F; }

		/// The highest point of a mesh whose distance from its middle line is within `from` and `to`.
		float highest(const cedar::TessellatedMesh& mesh, float from, float to) {
			float top = std::numeric_limits<float>::max();
			for (const cedar::Vec2& vertex : mesh.vertices) {
				if (std::abs(vertex.x) >= from && std::abs(vertex.x) <= to) {
					top = std::min(top, vertex.y);
				}
			}
			return top;
		}

	} // namespace

	// The proof drew a shirt in 1,223 triangles at the default zoom.
	TEST_F(GarmentPictureTest, EveryGarmentIsDrawnAndIsCheapAtTheDefaultZoom) {
		for (const auto& [name, garment] : human->garments) {
			for (uint8_t level = 0; level <= finestLevel(); ++level) {
				EXPECT_FALSE(picture(name, level).mesh.indices.empty()) << name << " at level " << int(level);
			}
			EXPECT_LE(picture(name, defaultLevel()).mesh.indices.size() / 3, 400U) << name;
		}
		EXPECT_LE(picture("Shirt", defaultLevel()).mesh.indices.size() / 3, 250U);
	}

	TEST_F(GarmentPictureTest, ItsMiddleIsTheOriginAndItIsTheSizeOfWhatItCovers) {
		for (const auto& [name, garment] : human->garments) {
			const cedar::TessellatedMesh mesh = picture(name, finestLevel()).mesh;
			const auto [left, right] = std::ranges::minmax(mesh.vertices, {}, &cedar::Vec2::x);
			const auto [top, bottom] = std::ranges::minmax(mesh.vertices, {}, &cedar::Vec2::y);
			EXPECT_NEAR(left.x + right.x, 0.0F, 1e-4F) << name;
			EXPECT_NEAR(top.y + bottom.y, 0.0F, 1e-4F) << name;
			EXPECT_GT(right.x - left.x, 0.1F) << name;
			EXPECT_LT(bottom.y - top.y, 1.6F) << name;
		}
	}

	// Under a closed front the back is never seen; between the fronts of an open coat, and in a helmet's face, it is,
	// much darker than the outside and never skin.
	TEST_F(GarmentPictureTest, TheInsideOfTheBackShowsThroughAnOpeningAndNoSkinDoes) {
		for (const uint8_t level : {defaultLevel(), finestLevel()}) {
			const float cloth = brightness(human->colorOf("OpenCoat", "main"));
			const float between = brightness(topColorAt(picture("OpenCoat", level), {0.0F, 0.013F}));
			EXPECT_GT(between, 0.0F) << "the back closes the opening";
			EXPECT_LT(between, 0.75F * cloth);

			const float shirt = brightness(human->colorOf("Shirt", "main"));
			EXPECT_GT(brightness(topColorAt(picture("Shirt", level), {0.05F, 0.05F})), 0.85F * shirt) << "a closed front";
			// Its collar is open at the throat, far enough under the outline to be clear of it.
			const FigureMesh drawn = picture("Shirt", level);
			const float		 throat = brightness(topColorAt(drawn, {0.0F, highest(drawn.mesh, 0.0F, 1.0F) + 0.06F}));
			EXPECT_GT(throat, 0.0F);
			EXPECT_LT(throat, 0.75F * shirt) << "the inside of the back, at level " << int(level);

			const float steel = brightness(human->colorOf("SlotHelmet", "main"));
			const float face = brightness(topColorAt(picture("SlotHelmet", level), {0.04F, 0.02F}));
			EXPECT_GT(face, 0.0F);
			EXPECT_LT(face, 0.75F * steel) << "an empty helmet";
		}
	}

	// With the arms held out, a sleeve hangs from its shoulder and never rises over the collar.
	TEST_F(GarmentPictureTest, NoShoulderStandsAboveTheCollar) {
		for (const char* name : {"Shirt", "LongCoat", "PaddedJacket", "TuxedoShirt", "TuxedoJacket", "OpenCoat"}) {
			const cedar::TessellatedMesh mesh = picture(name, finestLevel()).mesh;
			EXPECT_LT(highest(mesh, 0.0F, 0.1F), highest(mesh, 0.14F, 1.0F)) << name;
		}
	}

	// A tie is narrower than twice the way in from its side that a shoulder is set by.
	TEST_F(GarmentPictureTest, ATrunkOfANarrowStripIsDrawnAloneAndWithOneSleeve) {
		const TestDrawing strip{"body-front.svg", kBodySize, R"(<path data-color="main" d="M97,0 H103 V150 H97 Z"/>)"};
		const TestDrawing sleeve{"left-arm-front.svg", kArmSize, R"(<path data-color="main" d="M0,0 H100 V200 H0 Z"/>)"};
		const std::string garment = R"(<garment fits="Human" wornIn="Tops" materialGroup="cloth"><color name="main"/><slot name="body" loose="0.014"/>)";
		const TestGarment tie{"Tie", "#808080", garment + "</garment>", {strip}};
		const TestGarment oneSleeve{"OneSleeve", "#808080", garment + R"(<slot name="left-arm" loose="0.02"/></garment>)", {strip, sleeve}};
		for (uint8_t level = 0; level <= finestLevel(); ++level) {
			const cedar::TessellatedMesh alone = pictureOf(tie, level);
			ASSERT_FALSE(alone.indices.empty());
			const auto [left, right] = std::ranges::minmax(alone.vertices, {}, &cedar::Vec2::x);
			const float width = right.x - left.x;
			if (level == finestLevel()) {
				EXPECT_LT(width, 0.06F) << "narrow enough to be the case";
			}

			// The arm on the viewer's right, so the strip is the picture's left edge.
			const cedar::TessellatedMesh both = pictureOf(oneSleeve, level);
			ASSERT_FALSE(both.indices.empty());
			const auto [stripSide, armSide] = std::ranges::minmax(both.vertices, {}, &cedar::Vec2::x);
			EXPECT_GT(armSide.x - stripSide.x, 3.0F * width);
			float collar = std::numeric_limits<float>::max();
			float shoulder = std::numeric_limits<float>::max();
			for (const cedar::Vec2& vertex : both.vertices) {
				float& top = vertex.x < stripSide.x + width + 1e-4F ? collar : shoulder;
				top = std::min(top, vertex.y);
			}
			EXPECT_LE(collar, shoulder + 1e-4F) << "at level " << int(level);
		}
	}

	TEST_F(GarmentPictureTest, FittedToABoxItIsCutAtTheLevelNearestItsSizeThere) {
		AssetRegistry& registry = AssetRegistry::Get();
		registry.clear();
		ASSERT_TRUE(loadShippedViewConfig());
		const std::filesystem::path world = test_support::repoRoot() / "assets" / "world";
		for (const std::filesystem::path& folder : {world / "creatures" / "Human", world / "garments", world / "materials"}) {
			registry.loadDefinitionsFromFolder(folder.string(), AssetChecks::Authoring);
		}
		const uint32_t				 shirt = registry.garmentTemplate("Shirt", "MaterialTwo");
		const std::span<const float> levels = registry.detailLevels(shirt);
		const cedar::Rect			 size = cedar::computeBounds(*registry.getTemplate(shirt));

		struct Case {
			float pixelsPerMeter;
			float level;
		};
		for (const auto [pixelsPerMeter, level] : {Case{3.0F, 24.0F}, Case{30.0F, 24.0F}, Case{40.0F, 48.0F}, Case{1000.0F, 96.0F}}) {
			const auto					 index = static_cast<uint8_t>(std::ranges::find(levels, level) - levels.begin());
			const cedar::TessellatedMesh cut = *registry.buildTemplateLevel(shirt, index).mesh;
			for (const float pixelScale : {1.0F, 2.0F}) {
				// Twice as high as it needs, so it fits by its width.
				const float					 scale = pixelsPerMeter / pixelScale;
				const cedar::Rect			 box{10.0F, 20.0F, size.width * scale, size.height * scale * 2.0F};
				const cedar::TessellatedMesh fitted = fittedGarmentPicture(registry, "Shirt", "MaterialTwo", box, pixelScale);
				EXPECT_EQ(fitted.indices, cut.indices) << pixelsPerMeter << " at " << pixelScale;
				const cedar::Rect bounds = cedar::computeBounds(fitted);
				EXPECT_NEAR(bounds.x, box.x, 0.01F * box.width);
				EXPECT_NEAR(bounds.width, box.width, 0.01F * box.width);
				EXPECT_NEAR(bounds.y + bounds.height / 2.0F, box.y + box.height / 2.0F, 0.01F * box.height);
			}
		}

		const cedar::Rect box{0.0F, 0.0F, 20.0F, 20.0F};
		const auto		  holds = [&](const cedar::TessellatedMesh& mesh, const char* material) {
			   const cedar::Color main = garmentColors(registry, "Shirt", material).front();
			   return std::ranges::any_of(mesh.colors, [&](const cedar::Color& color) { return color.toVec4() == main.toVec4(); });
		};
		EXPECT_TRUE(holds(fittedGarmentPicture(registry, "Shirt", "MaterialTwo", box, 1.0F), "MaterialTwo"));
		EXPECT_TRUE(holds(fittedGarmentPicture(registry, "Shirt", "", box, 1.0F), "MaterialOne")) << "its usual one";
		EXPECT_TRUE(fittedGarmentPicture(registry, "MaterialOne", "", box, 1.0F).indices.empty()) << "no garment";
		registry.clear();
	}

} // namespace assets
