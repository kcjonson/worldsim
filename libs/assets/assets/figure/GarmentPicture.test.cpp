// A garment by itself: whole, from the front, nobody in it, and cheap enough to lie on the ground by the dozen.

#include "assets/figure/GarmentPicture.h"

#include "assets/figure/Figure.test.h"
#include "assets/figure/GarmentDrawings.test.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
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
		EXPECT_LE(picture("Shirt", defaultLevel()).mesh.indices.size() / 3, 150U);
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

} // namespace assets
