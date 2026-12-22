// The hair and beards of the shipped human (skeleton-figures.md, sections 4.5, 4.6, and 5.8): what each style hangs
// on the head, what a helmet leaves of it, the fall down the back, and each style's size at every detail level.

#include "assets/figure/FigureHead.h"

#include "assets/DetailLevels.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureGarments.h"
#include "assets/figure/FigureMesh.h"
#include "assets/figure/FigureOrder.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>

using namespace assets;

namespace {

	// No garment, skin, or line is this colour, so a vertex of it is hair.
	constexpr cedar::Color kMarkedHair{1.0F, 0.0F, 1.0F, 1.0F};

	class FigureHeadTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() { human = new HumanFigure(loadHumanFigure()); }
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override { ASSERT_NE(human->figure, nullptr); }

		[[nodiscard]] static FigureBody person(const std::string& style, Beard beard) {
			BodyParameters parameters = human->figure->body.base;
			parameters.hairStyle = style;
			parameters.hairColor = kMarkedHair;
			parameters.beard = beard;
			return resolveBody(*human->figure, parameters);
		}

		[[nodiscard]] static FigureHead head(const FigureBody& body, float density, const HeadHelmet* helmet = nullptr) {
			return describeHead({
				.figure = *human->figure,
				.body = body,
				.expression = *human->figure->face.expression("content"),
				.strength = 1.0F,
				.headAxes = {glm::vec3{1.0F, 0.0F, 0.0F}, glm::vec3{0.0F, 1.0F, 0.0F}, glm::vec3{0.0F, 0.0F, 1.0F}},
				.outlineColor = human->view.outlineColor,
				.pixelsPerMeter = density,
				.helmet = helmet,
			});
		}

		[[nodiscard]] static FigureMesh build(const FigureBody& body, const std::vector<FigureWorn>& outfit, float turnDegrees, float density) {
			return buildFigureMesh({
				.figure = *human->figure,
				.body = body,
				.outfit = outfit,
				.clip = *human->figure->clip("stand"),
				.turnRadians = turnDegrees * std::numbers::pi_v<float> / 180.0F,
				.level = detailLevelFor(human->figure->detailLevels, density),
				.view = human->view,
			});
		}

		/// The hair's colour or its shaded tone; the brows, a darker mix of it, are not counted.
		[[nodiscard]] static bool isHair(cedar::Color color) {
			const auto is = [&](cedar::Color other) {
				return std::abs(color.r - other.r) < 1.0e-3F && std::abs(color.g - other.g) < 1.0e-3F && std::abs(color.b - other.b) < 1.0e-3F;
			};
			return is(kMarkedHair) || is(shaded(kMarkedHair, human->figure->shade));
		}

		[[nodiscard]] static size_t hairVertices(const FigureMesh& built) {
			return static_cast<size_t>(std::ranges::count_if(built.mesh.colors, isHair));
		}

		/// The lowest hair on the screen (y grows down it); the top of the screen when there is none.
		[[nodiscard]] static float lowestHair(const FigureMesh& built) {
			float lowest = -std::numeric_limits<float>::max();
			for (size_t vertex = 0; vertex < built.mesh.vertices.size(); ++vertex) {
				if (isHair(built.mesh.colors[vertex])) {
					lowest = std::max(lowest, built.mesh.vertices[vertex].y);
				}
			}
			return lowest;
		}

		[[nodiscard]] static size_t hairLumps(const FigureHead& described) {
			return static_cast<size_t>(std::ranges::count_if(described.lumps, [](const HeadLump& lump) { return lump.hair; }));
		}

		static HumanFigure* human;
	};

	HumanFigure* FigureHeadTest::human = nullptr;

} // namespace

TEST_F(FigureHeadTest, AStyleHangsItsMassesFromTheLevelTheirLodNames) {
	EXPECT_EQ(hairLumps(head(person("Bald", Beard::None), 96.0F)), 0U);
	EXPECT_EQ(hairLumps(head(person("Bun", Beard::None), 96.0F)), 1U);
	EXPECT_EQ(hairLumps(head(person("Crest", Beard::None), 96.0F)), 4U);
	EXPECT_EQ(hairLumps(head(person("Crest", Beard::None), 8.0F)), 0U) << "a mass with lod 24 is not drawn at 8";
	const FigureHead bob = head(person("Bob", Beard::None), 24.0F);
	ASSERT_EQ(hairLumps(bob), 1U);
	const auto mass = std::ranges::find_if(bob.lumps, [](const HeadLump& lump) { return lump.hair; });
	EXPECT_TRUE(mass->blend) << "the bob's mass runs into the hair on the skull";
	EXPECT_LT(mass->direction.y, 0.0F) << "and hangs behind the head";
}

TEST_F(FigureHeadTest, AHelmetHidesTheHairItCovers) {
	const std::vector<FigureWorn>	guard = human->wearing("Guard");
	const std::optional<HeadHelmet> worn = helmetOf(*human->figure, guard, 96.0F);
	ASSERT_TRUE(worn.has_value());
	const HeadHelmet& helmet = *worn;
	// The crest stands on the crown, all of it above the helmet's edge; the long style's mass hangs below the edge.
	EXPECT_EQ(hairLumps(head(person("Crest", Beard::None), 96.0F, &helmet)), 0U);
	EXPECT_EQ(hairLumps(head(person("Bun", Beard::None), 96.0F, &helmet)), 0U);
	const FigureHead longHair = head(person("Long", Beard::None), 96.0F, &helmet);
	EXPECT_FALSE(std::ranges::any_of(longHair.lumps, [](const HeadLump& lump) { return lump.blend; })) << "nothing blends into a helmet";

	// In the mesh: from behind, a Guard with a crest shows no hair and one with long hair shows its fall below the rim.
	EXPECT_EQ(hairVertices(build(person("Crest", Beard::None), guard, 180.0F, 48.0F)), 0U);
	EXPECT_GT(hairVertices(build(person("Long", Beard::None), guard, 180.0F, 48.0F)), 0U);
	EXPECT_GT(hairVertices(build(person("Crest", Beard::None), human->settler, 180.0F, 48.0F)), 0U);
}

TEST_F(FigureHeadTest, LongHairFallsDownTheBackFromTheLevelItsLodNames) {
	const FigureBody longHair = person("Long", Beard::None);
	const FigureBody bob = person("Bob", Beard::None);
	const HairStyleDef* style = human->figure->hair.style("Long");
	ASSERT_TRUE(style != nullptr && style->fall.has_value());
	// From behind the fall hangs below anything the bob has: most of its length, which the view draws at its height
	// ratio.
	const float drawn = style->fall->length * human->view.heightRatio;
	const float fallen = lowestHair(build(longHair, human->settler, 180.0F, 48.0F)) - lowestHair(build(bob, human->settler, 180.0F, 48.0F));
	EXPECT_GT(fallen, 0.6F * drawn);
	// Facing the viewer the body is over it.
	EXPECT_LT(lowestHair(build(longHair, human->settler, 0.0F, 48.0F)) - lowestHair(build(bob, human->settler, 0.0F, 48.0F)), 0.3F * drawn);
	// Below its lod the fall is not built at all.
	EXPECT_LT(lowestHair(build(longHair, human->settler, 180.0F, 8.0F)) - lowestHair(build(bob, human->settler, 180.0F, 8.0F)), 0.3F * drawn);
}

TEST_F(FigureHeadTest, TheFallIsOverTheBackFromBehindAndUnderTheBodyFromTheFront) {
	// torso, neck, an arm part, a hang, a pack, the fall.
	std::vector<OrderPart> parts(6);
	parts[0].torso = true;
	parts[0].trunk = true;
	parts[2].arm = true;
	parts[3].trunk = true;
	parts[4].trunk = true;
	const std::array<size_t, 1> hangs{3};
	const std::array<size_t, 1> packs{4};
	const auto					after = [&](size_t part, size_t other) { return std::ranges::find(parts[part].after, other) != parts[part].after.end(); };

	orderHairFall(parts, 5, 1, hangs, packs, true);
	EXPECT_TRUE(after(5, 0) && after(5, 1) && after(5, 3));
	EXPECT_FALSE(after(5, 4)) << "a pack is left to its spheres";
	EXPECT_FALSE(after(2, 5));

	for (OrderPart& part : parts) {
		part.after.clear();
	}
	orderHairFall(parts, 5, 1, hangs, packs, false);
	EXPECT_TRUE(after(0, 5) && after(1, 5) && after(2, 5) && after(3, 5));
	EXPECT_FALSE(after(4, 5));
	EXPECT_TRUE(parts[5].after.empty());
}

TEST_F(FigureHeadTest, ABeardIsPaintedOnTheJawAndAFullOneHangsUnderTheChin) {
	const BeardsDef& beards = human->figure->hair.beards;
	const auto		 behind = [](const FigureHead& described) {
		  return std::ranges::count_if(described.lumps, [](const HeadLump& lump) { return lump.behind; });
	};
	const auto painted = [](const FigureHead& described, cedar::Color color) {
		return std::ranges::any_of(described.paint, [&](const HeadPaint& paint) {
			return paint.kind == HeadPaintKind::Quads && std::abs(paint.color.r - color.r) < 1.0e-4F && std::abs(paint.color.g - color.g) < 1.0e-4F &&
				   std::abs(paint.color.b - color.b) < 1.0e-4F;
		});
	};
	const cedar::Color skin = human->figure->body.base.skin;
	const cedar::Color stubble{
		std::lerp(skin.r, kMarkedHair.r, beards.stubble.hairShare), std::lerp(skin.g, kMarkedHair.g, beards.stubble.hairShare),
		std::lerp(skin.b, kMarkedHair.b, beards.stubble.hairShare), 1.0F
	};
	const FigureHead shaven = head(person("Short", Beard::None), 96.0F);
	const FigureHead stubbled = head(person("Short", Beard::Stubble), 96.0F);
	const FigureHead full = head(person("Short", Beard::Full), 96.0F);
	EXPECT_FALSE(painted(shaven, stubble));
	EXPECT_TRUE(painted(stubbled, stubble)) << "stubble is the skin mixed toward the hair";
	EXPECT_TRUE(painted(full, kMarkedHair)) << "a full beard is the hair's colour";
	EXPECT_EQ(behind(shaven), 0);
	EXPECT_EQ(behind(stubbled), 0);
	EXPECT_EQ(static_cast<size_t>(behind(full)), beards.full.masses.size());
	// Each from the level its lod names.
	EXPECT_FALSE(painted(head(person("Short", Beard::Stubble), beards.stubble.lod * 0.5F), stubble));
	EXPECT_EQ(behind(head(person("Short", Beard::Full), beards.full.lod * 0.5F)), 0);
}

// A part lowers the cover's edge on the head's left and raises it on its right, so the two sides of the brow differ.
TEST_F(FigureHeadTest, APartedStylesEdgeIsLowerOnOneSide) {
	const HairStyleDef* style = human->figure->hair.style("Short");
	ASSERT_NE(style, nullptr);
	ASSERT_GT(style->partDrop, 0.0F);
	const auto lowestCover = [&](const FigureHead& described, bool left) {
		float lowest = 1.0F;
		for (const HeadPaint& paint : described.paint) {
			if (paint.kind != HeadPaintKind::Quads || !isHair(paint.color)) {
				continue;
			}
			for (const glm::vec3& direction : paint.directions) {
				// The front half of one side of the head, where the fringe rule has let go of the edge.
				if (direction.y > 0.0F && (direction.x > 0.0F) == left && std::abs(direction.x) > 0.5F) {
					lowest = std::min(lowest, direction.z);
				}
			}
		}
		return lowest;
	};
	const FigureHead parted = head(person("Short", Beard::None), 96.0F);
	EXPECT_NE(lowestCover(parted, true), lowestCover(parted, false));
	const FigureHead even = head(person("Bun", Beard::None), 96.0F);
	EXPECT_NEAR(lowestCover(even, true), lowestCover(even, false), 1.0e-4F);
}

// Section 5.13: every style with a full beard, standing and walking at twelve turns, fits one mesh at every level.
TEST_F(FigureHeadTest, EveryStyleFitsOneMeshAtEveryLevel) {
	for (const HairStyleDef& style : human->figure->hair.styles) {
		const FigureBody body = person(style.name, Beard::Full);
		std::cout << "[ hair     ] " << style.name << ":";
		for (const float density : human->figure->detailLevels) {
			size_t most = 0;
			for (const char* clip : {"stand", "walk"}) {
				for (int turn = 0; turn < 360; turn += 30) {
					const FigureMesh built = buildFigureMesh({
						.figure = *human->figure,
						.body = body,
						.outfit = human->settler,
						.clip = *human->figure->clip(clip),
						.phase = 0.25F,
						.turnRadians = static_cast<float>(turn) * std::numbers::pi_v<float> / 180.0F,
						.level = detailLevelFor(human->figure->detailLevels, density),
						.view = human->view,
					});
					most = std::max(most, built.mesh.vertices.size());
				}
			}
			EXPECT_LT(most, 65535U) << style.name << " at " << density;
			std::cout << " " << density << "=" << most;
		}
		std::cout << "\n";
	}
}
