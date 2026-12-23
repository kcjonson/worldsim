// Garments drawn on the head (garment-slots.md, section 6): where a drawing's marks are, what a hat covers and what
// that leaves of the hair, and what is painted.

#include "assets/figure/HeadCloth.h"

#include "assets/DetailLevels.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureHead.h"
#include "assets/figure/FigureMesh.h"
#include "assets/figure/GarmentDrawings.test.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <vector>

using namespace assets;

namespace {

	constexpr std::array<const char*, 7> kStyles = {"Bald", "Crop", "Short", "Bun", "Bob", "Long", "Crest"};

	class HeadClothTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() {
			human = new HumanFigure(loadHumanFigure());
			test_support::TempFolder folder{"head-cloth"};
			addTestGarments(*human, folder.path());
		}
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override { ASSERT_NE(human->figure, nullptr); }

		[[nodiscard]] static std::vector<FigureWorn> wearing(std::initializer_list<const char*> names) {
			std::vector<FigureWorn> outfit;
			for (const char* name : names) {
				putOn(outfit, wornGarment(*human->garments.at(name), {.garment = name, .colors = {}}));
			}
			return outfit;
		}

		[[nodiscard]] static FigureBody person(const char* style, Beard beard = Beard::None) {
			BodyParameters parameters = human->figure->body.base;
			parameters.hairStyle = style;
			parameters.beard = beard;
			return resolveBody(*human->figure, parameters);
		}

		[[nodiscard]] static uint8_t levelOf(float density) { return detailLevelFor(human->figure->detailLevels, density); }

		[[nodiscard]] static FigureMeshArgs
		argsOf(const FigureBody& body, const std::vector<FigureWorn>& outfit, const char* clip, float turnDegrees, float density) {
			return {
				.figure = *human->figure,
				.body = body,
				.outfit = outfit,
				.clip = *human->figure->clip(clip),
				.phase = 0.25F,
				.turnRadians = glm::radians(turnDegrees),
				.level = levelOf(density),
				.view = human->view,
			};
		}

		/// The head of somebody looking at the viewer, in what of `outfit` is on it.
		[[nodiscard]] static FigureHead headIn(const std::vector<FigureWorn>& outfit, const FigureBody& body) {
			const std::vector<HeadClothLayer> cloth = dressHead(outfit, levelOf(96.0F), *human->figure->clip("stand"));
			const HeadCover					  cover(cloth, headTip(human->figure->face, 1.0F));
			return describeHead({
				.figure = *human->figure,
				.body = body,
				.expression = *human->figure->face.expression("content"),
				.strength = 1.0F,
				.headAxes = {glm::vec3{1.0F, 0.0F, 0.0F}, glm::vec3{0.0F, 1.0F, 0.0F}, glm::vec3{0.0F, 0.0F, 1.0F}},
				.outlineColor = human->view.outlineColor,
				.pixelsPerMeter = 96.0F,
				.cover = &cover,
			});
		}

		static HumanFigure* human;
	};

	HumanFigure* HeadClothTest::human = nullptr;

	size_t hairMasses(const FigureHead& head) {
		return static_cast<size_t>(std::ranges::count_if(head.lumps, [](const HeadLump& lump) { return lump.hair; }));
	}

	size_t ears(const FigureHead& head) {
		return static_cast<size_t>(std::ranges::count_if(head.lumps, [](const HeadLump& lump) { return !lump.hair && std::abs(lump.direction.x) > 0.9F; }));
	}

	bool same(cedar::Color first, cedar::Color second) {
		return std::abs(first.r - second.r) + std::abs(first.g - second.g) + std::abs(first.b - second.b) < 4.0e-3F;
	}

	/// `color` full, or under the head's crescent: a fifth of the way to a dark brown.
	bool isTone(cedar::Color seen, cedar::Color color) {
		return same(seen, color) ||
			   same(seen, {0.8F * color.r + 0.2F * 0.102F, 0.8F * color.g + 0.2F * 0.059F, 0.8F * color.b + 0.2F * 0.031F, 1.0F});
	}

	void expectNear(glm::vec3 found, glm::vec3 wanted, const char* what) {
		EXPECT_LT(glm::distance(found, wanted), 1.0e-3F) << what << ": " << found.x << ", " << found.y << ", " << found.z;
	}

} // namespace

TEST_F(HeadClothTest, EachMarkIsInItsDirection) {
	expectNear(headDirectionAt({.side = SlotSide::Front, .at = {100.0F, 100.0F}}, 0.0F), {0.0F, 1.0F, 0.0F}, "straight ahead");
	expectNear(headDirectionAt({.side = SlotSide::Back, .at = {100.0F, 100.0F}}, 0.0F), {0.0F, -1.0F, 0.0F}, "straight behind");
	expectNear(headDirectionAt({.side = SlotSide::Front, .at = {100.0F, 0.0F}}, 0.0F), {0.0F, 0.0F, 1.0F}, "the crown");
	// A front's right edge is the wearer's left, and so is a back's left one.
	expectNear(headDirectionAt({.side = SlotSide::Front, .at = {200.0F, 100.0F}}, 0.0F), {1.0F, 0.0F, 0.0F}, "the left ear");
	expectNear(headDirectionAt({.side = SlotSide::Back, .at = {0.0F, 100.0F}}, 0.0F), {1.0F, 0.0F, 0.0F}, "and on the back");
	expectNear(headDirectionAt({.side = SlotSide::Front, .at = {100.0F, 72.0F}}, 0.0F), headDirection(0.0F, 25.2F), "the brow");
	expectNear(headDirectionAt({.side = SlotSide::Front, .at = {100.0F, 72.0F}}, 0.3F), headDirection(0.0F, 25.2F + glm::degrees(0.3F)), "tipped up");
	expectNear(headDirectionAt({.side = SlotSide::Front, .at = {200.0F, 100.0F}}, 0.3F), {1.0F, 0.0F, 0.0F}, "the ears it turns about");
	// Past a circle a side runs on into the other.
	expectNear(headDirectionAt({.side = SlotSide::Front, .at = {210.0F, 100.0F}}, 0.2F), headDirectionAt({.side = SlotSide::Back, .at = {10.0F, 100.0F}}, 0.2F), "over the seam");
	for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
		for (int turn = 0; turn < 12; ++turn) {
			const float		angle = static_cast<float>(turn) * std::numbers::pi_v<float> / 6.0F;
			const glm::vec2 at = 100.0F + 70.0F * glm::vec2{std::cos(angle), std::sin(angle)};
			const HeadPlace back = headPlaceAt(headDirectionAt({.side = side, .at = at}, 0.4F), 0.4F);
			EXPECT_EQ(back.side, side);
			EXPECT_LT(glm::distance(back.at, at), 0.01F);
		}
	}
}

TEST_F(HeadClothTest, AHatCoversWhatItsDrawingDoes) {
	struct Case {
		const char* garment;
		bool		brow, eye, ear, crown, nape;
	};
	const ClipDef& stand = *human->figure->clip("stand");
	for (const Case& each : {Case{"SlotHelmet", true, false, true, true, true}, Case{"SlotCap", true, false, true, true, true}, Case{"Headband", true, false, false, false, false}}) {
		for (size_t level = 0; level < human->figure->detailLevels.size(); ++level) {
			const std::vector<FigureWorn>	  outfit = wearing({each.garment});
			const std::vector<HeadClothLayer> cloth = dressHead(outfit, static_cast<uint8_t>(level), stand);
			ASSERT_EQ(cloth.size(), 1U);
			EXPECT_FALSE(cloth.front().cut->sides[0].lines.empty()) << each.garment << " has an edge to outline, a headband too";
			const HeadCover cover(cloth, 0.4F);
			const auto		covered = [&](SlotSide side, glm::vec2 at) { return cover.covers(headDirectionAt({.side = side, .at = at}, 0.4F)); };
			EXPECT_EQ(covered(SlotSide::Front, {100.0F, 57.0F}), each.brow) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Front, {75.0F, 98.0F}), each.eye) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Front, {0.0F, 104.0F}), each.ear) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Back, {0.0F, 104.0F}), each.ear) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Back, {100.0F, 30.0F}), each.crown) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Back, {100.0F, 110.0F}), each.nape) << each.garment << " " << level;
		}
	}
	EXPECT_FALSE(HeadCover().covers({0.0F, 0.0F, 1.0F}));
}

TEST_F(HeadClothTest, WhatIsCoveredIsNotOnTheHeadAndTheRestIs) {
	const std::vector<FigureWorn> helmet = wearing({"SlotHelmet"});
	const std::vector<FigureWorn> cap = wearing({"SlotCap"});
	const std::vector<FigureWorn> band = wearing({"Headband"});
	const FigureBody			  bun = person("Bun", Beard::Full);
	const FigureHead			  bare = headIn({}, bun);
	ASSERT_EQ(hairMasses(bare), 1U);
	ASSERT_EQ(ears(bare), 2U);
	const auto quads = [](const FigureHead& head) {
		size_t count = 0;
		for (const HeadPaint& paint : head.paint) {
			count += paint.kind == HeadPaintKind::Quads ? paint.directions.size() / 4 : 0;
		}
		return count;
	};
	const auto beards = [](const FigureHead& head) { return std::ranges::count_if(head.lumps, [](const HeadLump& lump) { return lump.behind; }); };
	for (const std::vector<FigureWorn>& hat : {helmet, cap}) {
		const FigureHead under = headIn(hat, bun);
		EXPECT_EQ(hairMasses(under), 0U) << "a bun goes under it";
		EXPECT_EQ(ears(under), 0U);
		EXPECT_LT(quads(under), quads(bare));
		EXPECT_EQ(beards(under), beards(bare)) << "a beard stays clear";
	}
	const FigureHead banded = headIn(band, bun);
	EXPECT_EQ(hairMasses(banded), 1U) << "a bun stays over a headband";
	EXPECT_EQ(ears(banded), 2U);
	// The cap ends over the nape. Tipped with the face it reaches past where a bob grows, which is no reason to lose it.
	EXPECT_EQ(hairMasses(headIn(cap, person("Bob"))), 1U);
	EXPECT_EQ(hairMasses(headIn(helmet, person("Bob"))), 0U);

	const auto fall = [](const std::vector<FigureWorn>& outfit) {
		const FigureBody body = person("Long");
		return buildFigureMesh(argsOf(body, outfit, "stand", 180.0F, 96.0F));
	};
	const cedar::Color hair = person("Long").parameters.hairColor;
	const auto		   lowest = [&](const FigureMesh& built) {
		float found = -std::numeric_limits<float>::max();
		for (size_t vertex = 0; vertex < built.mesh.vertices.size(); ++vertex) {
			if (same(built.mesh.colors[vertex], hair)) {
				found = std::max(found, built.mesh.vertices[vertex].y);
			}
		}
		return found;
	};
	for (const std::vector<FigureWorn>& hat : {helmet, cap, band}) {
		EXPECT_NEAR(lowest(fall(hat)), lowest(fall({})), 0.03F) << "long hair comes out below";
	}
}

// Layer by layer, and what is worn asleep.
TEST_F(HeadClothTest, AHelmetIsOutsideTheCapUnderItAndComesOffASleeper) {
	const std::vector<FigureWorn> outfit = wearing({"SlotCap", "SlotHelmet"});
	const auto					  cloth = dressHead(outfit, levelOf(48.0F), *human->figure->clip("stand"));
	ASSERT_EQ(cloth.size(), 2U);
	EXPECT_EQ(cloth[0].worn->garment->kind, "cap");
	EXPECT_GE(cloth[1].loose, cloth[0].loose + kLayerClearance);
	const auto hidden = [](const HeadClothLayer& layer) {
		return std::ranges::any_of(layer.covered, [](const auto& side) { return std::ranges::any_of(side, [](auto cell) { return cell != 0; }); });
	};
	EXPECT_TRUE(hidden(cloth[0])) << "the cap isn't drawn where the helmet hides it";
	EXPECT_FALSE(hidden(cloth[1]));

	const auto asleep = dressHead(outfit, levelOf(48.0F), *human->figure->clip("sleep"));
	ASSERT_EQ(asleep.size(), 1U);
	EXPECT_EQ(asleep.front().worn->garment->kind, "cap");
	EXPECT_FALSE(hidden(asleep.front()));
}

// Wherever a drawing has cloth well inside its edges and the head faces the viewer there, cloth is what is seen: no
// hair, ear, or face through it, whatever the hair, the heading, the pose, and the shape of the head. Where the cap is under a helmet it is
// seen in the helmet's opening alone.
TEST_F(HeadClothTest, NothingShowsThroughAHat) {
	constexpr float					 kInside = 9.0F;
	constexpr std::array<glm::vec3, 3> kShapes = {glm::vec3{1.0F}, glm::vec3{0.87F, 0.98F, 1.12F}, glm::vec3{1.1F, 1.0F, 0.93F}};
	struct Wear {
		std::vector<FigureWorn> outfit;
		const char*				clip;
	};
	const std::vector<Wear> wears = {
		{wearing({"SlotHelmet"}), "stand"},
		{wearing({"SlotCap"}), "trudge"},
		{wearing({"SlotCap", "SlotHelmet"}), "bounce"},
		{wearing({"SlotCap"}), "sleep"},
	};
	struct Spot {
		HeadPlace			  place;
		const HeadClothLayer* seen; ///< the outermost cloth there
	};
	const ViewProjection view = gameProjection(human->view);
	const glm::vec3		 ray = glm::normalize(viewRay(view));
	for (const Wear& wear : wears) {
		// 24 and 48 are cut on different grids, and 96 on 48's.
		for (const float density : {24.0F, 48.0F}) {
			const std::vector<HeadClothLayer> cloth = dressHead(wear.outfit, levelOf(density), *human->figure->clip(wear.clip));
			ASSERT_FALSE(cloth.empty());
			const auto clothRound = [&](const HeadCover& cover, const HeadPlace& place) {
				size_t covered = 0;
				for (int look = 0; look < 9; ++look) {
					const glm::vec2 by{kInside * static_cast<float>(look % 3 - 1), kInside * static_cast<float>(look / 3 - 1)};
					covered += cover.covers(headDirectionAt({.side = place.side, .at = place.at + by}, 0.0F)) ? 1U : 0U;
				}
				return covered;
			};
			const HeadCover	  outer(std::span(&cloth.back(), 1), 0.0F);
			const HeadCover	  inner(std::span(&cloth.front(), 1), 0.0F);
			std::vector<Spot> spots;
			for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
				for (int spot = 0; spot < 256; ++spot) {
					// Off the grid's lines, on which a point is in no triangle.
					const HeadPlace place{.side = side, .at = {12.0F * static_cast<float>(spot % 16) + 10.3F, 12.0F * static_cast<float>(spot / 16) + 8.9F}};
					if (glm::distance(place.at, glm::vec2{100.0F}) > 97.0F) {
						continue;
					}
					const size_t	round = clothRound(outer, place);
					if (round == 9) {
						spots.push_back({.place = place, .seen = &cloth.back()});
					} else if (round == 0 && clothRound(inner, place) == 9) {
						spots.push_back({.place = place, .seen = &cloth.front()});
					}
				}
			}
			size_t looked = 0;
			for (size_t style = 0; style < kStyles.size(); ++style) {
				const FigureBody plain = person(kStyles[style], style % 2 == 0 ? Beard::Full : Beard::None);
				for (int turn = static_cast<int>(style % 2); turn < 8; turn += 2) {
					FigureBody body = plain;
					body.headRadii *= kShapes[(style + static_cast<size_t>(turn / 2)) % kShapes.size()];
					const float			 degrees = static_cast<float>(turn * 45) + 5.0F * static_cast<float>(style);
					const FigureMeshArgs args = argsOf(body, wear.outfit, wear.clip, degrees, density);
					const FigurePose	 pose = poseOf(args);
					const FigureMesh	 built = buildFigureMesh(args);
					for (const auto& [place, seen] : spots) {
						const Ellipsoid surface{.centre = pose.joints[kHeadJoint], .radii = body.headRadii + seen->loose, .axes = pose.headAxes};
						const glm::vec3 direction = headDirectionAt(place, headTip(human->figure->face, pose.strength));
						const glm::vec3 out = pose.headAxes[0] * direction.x + pose.headAxes[1] * direction.y + pose.headAxes[2] * direction.z;
						if (glm::dot(out, ray) < 0.5F) {
							continue;
						}
						const std::optional<cedar::Color> top = topColorAt(built, projectToView(surfacePoint(surface, direction), view));
						ASSERT_TRUE(top.has_value());
						++looked;
						EXPECT_TRUE(
							same(*top, human->view.outlineColor) || std::ranges::any_of(seen->worn->colors, [&](cedar::Color color) { return isTone(*top, color); })
						) << seen->worn->garment->kind
						  << " over " << kStyles[style] << ", " << wear.clip << " at " << degrees << ", " << density << " at " << place.at.x << ", " << place.at.y << ": "
						  << top->r << ", " << top->g << ", " << top->b;
					}
				}
			}
			EXPECT_GT(looked, 1000U) << wear.clip << " at " << density;
		}
	}
}

// Far off a hat is a few shapes: a cap and a helmet together are under a hundred triangles, where a bare head's hair is
// about ten. And at every level all three are one mesh, under the limit.
TEST_F(HeadClothTest, AHatFarOffIsAFewShapes) {
	for (const char* style : {"Bun", "Long"}) {
		const FigureBody body = person(style);
		for (const std::vector<FigureWorn>& hat : {wearing({"Headband"}), wearing({"SlotCap"}), wearing({"SlotHelmet"}), wearing({"SlotCap", "SlotHelmet"})}) {
			for (const float density : human->figure->detailLevels) {
				size_t most = 0;
				size_t bare = 0;
				for (int turn = 0; turn < 8; ++turn) {
					const float		 degrees = static_cast<float>(turn) * 45.0F;
					const FigureMesh built = buildFigureMesh(argsOf(body, hat, "walk", degrees, density));
					EXPECT_TRUE(built.error.empty()) << built.error;
					EXPECT_EQ(built.orderLoops, 0);
					most = std::max(most, built.mesh.indices.size() / 3);
					bare = std::max(bare, buildFigureMesh(argsOf(body, {}, "walk", degrees, density)).mesh.indices.size() / 3);
				}
				if (density < 24.0F) {
					EXPECT_LT(most, bare + 100U) << hat.back().garment->kind << " over " << style << " at " << density;
				}
			}
		}
	}
}
