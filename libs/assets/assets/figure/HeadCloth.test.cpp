// Garments drawn on the head (garment-slots.md, section 6): where a drawing's marks are, what a hat covers and what
// that leaves of the hair, and what is painted.

#include "assets/figure/HeadCloth.h"

#include "assets/DetailLevels.h"
#include "assets/PartsAsset.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureHead.h"
#include "assets/figure/FigureMesh.h"
#include "assets/figure/GarmentDrawings.test.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vector_relational.hpp>
#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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
				putOn(outfit, human->worn(name));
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
			return describeHead({
				.figure = *human->figure,
				.body = body,
				.expression = *human->figure->face.expression("content"),
				.strength = 1.0F,
				.headAxes = {glm::vec3{1.0F, 0.0F, 0.0F}, glm::vec3{0.0F, 1.0F, 0.0F}, glm::vec3{0.0F, 0.0F, 1.0F}},
				.outlineColor = human->view.outlineColor,
				.pixelsPerMeter = 96.0F,
				.cloth = cloth,
			});
		}

		/// One more garment on the head, from its drawings.
		[[nodiscard]] static FigureWorn hat(const char* name, const char* wornIn, const std::string& slot, const std::vector<TestDrawing>& drawings) {
			test_support::TempFolder folder{"head-cloth-hat"};
			ValidationReport		 report;
			const std::string		 element = std::string("<garment fits=\"Human\" wornIn=\"") + wornIn +
										   "\" materialGroup=\"cloth\"><color name=\"main\"/><slot name=\"head\" " + slot + "/></garment>";
			const auto loaded = loadTestGarment(folder.path(), {.name = name, .main = "#2255CC", .garment = element, .drawings = drawings}, report);
			EXPECT_TRUE(report.issues.empty()) << report.issues.front().message;
			human->garments[name] = cutForHim(*human, *loaded);
			human->mains[name] = *parseRgbHexColor("#2255CC");
			return human->worn(name);
		}

		static std::string nameOf(const FigureWorn& worn) {
			return std::ranges::find_if(human->garments, [&](const auto& garment) { return garment.second.get() == worn.garment; })->first;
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

	/// `built` without its see-through shading (the crescent on bare skin, a blush), which is over the colours looked for.
	FigureMesh opaque(FigureMesh built) {
		std::vector<uint16_t> kept;
		for (size_t corner = 0; corner + 2 < built.mesh.indices.size(); corner += 3) {
			if (built.mesh.colors[built.mesh.indices[corner]].a >= 1.0F) {
				kept.insert(kept.end(), built.mesh.indices.begin() + corner, built.mesh.indices.begin() + corner + 3);
			}
		}
		built.mesh.indices = std::move(kept);
		return built;
	}

	/// `built` with only the triangles that come within `reach` of `point`, which is quicker to look at many times.
	FigureMesh nearTo(FigureMesh built, glm::vec2 point, float reach) {
		std::vector<uint16_t> kept;
		for (size_t corner = 0; corner + 2 < built.mesh.indices.size(); corner += 3) {
			glm::vec2 low{std::numeric_limits<float>::max()};
			glm::vec2 high{std::numeric_limits<float>::lowest()};
			for (size_t which = 0; which < 3; ++which) {
				const cedar::Vec2 vertex = built.mesh.vertices[built.mesh.indices[corner + which]];
				low = glm::min(low, glm::vec2{vertex.x, vertex.y});
				high = glm::max(high, glm::vec2{vertex.x, vertex.y});
			}
			if (glm::all(glm::lessThan(low, point + reach)) && glm::all(glm::greaterThan(high, point - reach))) {
				kept.insert(kept.end(), built.mesh.indices.begin() + corner, built.mesh.indices.begin() + corner + 3);
			}
		}
		built.mesh.indices = std::move(kept);
		return built;
	}

	/// The points of a level edge on either side's drawing, from past one seam to past the other.
	std::string levelEdge(float elevation, bool backward) {
		std::string points;
		for (int step = 0; step <= 20; ++step) {
			const float		bearing = glm::radians(static_cast<float>(backward ? 100 - 10 * step : 10 * step - 100));
			const float		up = glm::radians(elevation);
			const float		reach = glm::degrees(std::acos(std::cos(bearing) * std::cos(up))) / 0.9F;
			const glm::vec2 out = glm::normalize(glm::vec2{std::sin(bearing) * std::cos(up), -std::sin(up)});
			points += std::to_string(100.0F + reach * out.x) + "," + std::to_string(100.0F + reach * out.y) + " ";
		}
		return points;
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
			const HeadPlace back = headPlaceAt(headDirectionAt({.side = side, .at = at}, 0.0F));
			EXPECT_EQ(back.side, side);
			EXPECT_LT(glm::distance(back.at, at), 0.01F);
		}
	}
}

TEST_F(HeadClothTest, AHatCoversWhatItsDrawingDoes) {
	struct Case {
		const char* garment;
		bool		forehead, eye, besideEar, ear, crown, nape;
	};
	const ClipDef& stand = *human->figure->clip("stand");
	for (const Case& each : {Case{"SlotHelmet", true, false, true, true, true, true}, Case{"SlotMask", true, false, true, true, true, false}, Case{"Headband", true, false, false, false, false, false}}) {
		for (size_t level = 0; level < human->figure->detailLevels.size(); ++level) {
			const std::vector<FigureWorn>	  outfit = wearing({each.garment});
			const std::vector<HeadClothLayer> cloth = dressHead(outfit, static_cast<uint8_t>(level), stand);
			ASSERT_EQ(cloth.size(), 1U);
			EXPECT_FALSE(cloth.front().cut->sides[0].lines.empty()) << each.garment << " has an edge to outline, a headband too";
			const auto covered = [&](SlotSide side, glm::vec2 at) { return underHeadCloth(cloth, headDirectionAt({.side = side, .at = at}, 0.0F)); };
			EXPECT_EQ(covered(SlotSide::Front, {100.0F, 48.0F}), each.forehead) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Front, {75.0F, 98.0F}), each.eye) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Front, {4.0F, 104.0F}), each.besideEar) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Back, {4.0F, 104.0F}), each.besideEar) << each.garment << " " << level;
			EXPECT_EQ(underHeadCloth(cloth, headDirection(90.0F, -4.0F)), each.ear) << each.garment << " " << level;
			EXPECT_EQ(underHeadCloth(cloth, headDirection(-90.0F, -4.0F)), each.ear) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Back, {100.0F, 30.0F}), each.crown) << each.garment << " " << level;
			EXPECT_EQ(covered(SlotSide::Back, {100.0F, 133.0F}), each.nape) << each.garment << " " << level;
		}
	}
	EXPECT_FALSE(underHeadCloth({}, {0.0F, 0.0F, 1.0F}));
}

// An ear is on the seam, and one drawing alone covers half of it.
TEST_F(HeadClothTest, AnEarGoesWhenBothDrawingsCoverIt) {
	const std::string all = "<path data-color=\"main\" d=\"M0,0 H200 V200 H0 Z\"/>";
	const TestDrawing front{"head-front.svg", kHeadSize, all};
	const TestDrawing back{"head-back.svg", kHeadSize, all};
	const FigureBody  crop = person("Crop");
	EXPECT_EQ(ears(headIn({hat("veil", "Face", "sides=\"back\"", {back})}, crop)), 2U);
	EXPECT_EQ(ears(headIn({hat("mask", "Face", "sides=\"front\"", {front})}, crop)), 2U);
	EXPECT_EQ(ears(headIn({hat("sack", "Face", "", {front, back})}, crop)), 0U);
}

// The outline of an edge that goes on round the head has no gap where one drawing ends and the other begins.
TEST_F(HeadClothTest, TheTwoSidesLinesMeetAtTheSeam) {
	for (const std::shared_ptr<const ClothCut>& cut : human->garments.at("Headband")->slots.front().cuts) {
		std::array<std::vector<glm::vec2>, 2> ends;
		for (size_t side = 0; side < 2; ++side) {
			for (const ClothLine& line : cut->sides[side].lines) {
				for (glm::vec2 end : {line.points.front().at, line.points.back().at}) {
					EXPECT_NEAR(glm::distance(end, glm::vec2{100.0F}), 100.0F, 0.01F);
					ends[side].push_back(side == 0 ? end : glm::vec2{200.0F - end.x, end.y});
				}
			}
		}
		ASSERT_EQ(ends[0].size(), 4U);
		ASSERT_EQ(ends[1].size(), 4U);
		for (const glm::vec2 end : ends[0]) {
			EXPECT_TRUE(std::ranges::any_of(ends[1], [&](glm::vec2 other) { return glm::distance(end, other) < 0.5F; })) << end.x << ", " << end.y;
		}
	}
}

TEST_F(HeadClothTest, WhatIsCoveredIsNotOnTheHeadAndTheRestIs) {
	const std::vector<FigureWorn> helmet = wearing({"SlotHelmet"});
	const std::vector<FigureWorn> mask = wearing({"SlotMask"});
	const std::vector<FigureWorn> band = wearing({"Headband"});
	const FigureBody			  bun = person("Bun", Beard::Full);
	const FigureHead			  bare = headIn({}, bun);
	ASSERT_EQ(hairMasses(bare), 1U);
	ASSERT_EQ(ears(bare), 2U);
	const auto beards = [](const FigureHead& head) { return std::ranges::count_if(head.lumps, [](const HeadLump& lump) { return lump.behind; }); };
	for (const std::vector<FigureWorn>& worn : {helmet, mask}) {
		const FigureHead under = headIn(worn, bun);
		EXPECT_EQ(hairMasses(under), 0U) << "a bun goes under it";
		EXPECT_EQ(ears(under), 0U);
		EXPECT_EQ(beards(under), beards(bare)) << "a beard stays clear";
	}
	const FigureHead banded = headIn(band, bun);
	EXPECT_EQ(hairMasses(banded), 1U) << "a bun stays over a headband";
	EXPECT_EQ(ears(banded), 2U);
	// The mask ends above where a bob grows.
	EXPECT_EQ(hairMasses(headIn(mask, person("Bob"))), 1U);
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
	for (const std::vector<FigureWorn>& worn : {helmet, mask, band}) {
		EXPECT_NEAR(lowest(fall(worn)), lowest(fall({})), 0.03F) << "long hair comes out below";
	}
}

// Layer by layer, and what is worn asleep.
TEST_F(HeadClothTest, AHelmetIsOutsideTheMaskUnderItAndComesOffASleeper) {
	const std::vector<FigureWorn> outfit = wearing({"SlotMask", "SlotHelmet"});
	const auto					  cloth = dressHead(outfit, levelOf(48.0F), *human->figure->clip("stand"));
	ASSERT_EQ(cloth.size(), 2U);
	EXPECT_EQ(nameOf(*cloth[0].worn), "SlotMask");
	EXPECT_GE(cloth[1].loose, cloth[0].loose + kLayerClearance);
	const auto hidden = [](const HeadClothLayer& layer) {
		return std::ranges::any_of(layer.covered, [](const auto& side) { return std::ranges::any_of(side, [](auto cell) { return cell != 0; }); });
	};
	EXPECT_TRUE(hidden(cloth[0])) << "the mask isn't drawn where the helmet hides it";
	EXPECT_FALSE(hidden(cloth[1]));

	const auto asleep = dressHead(outfit, levelOf(48.0F), *human->figure->clip("sleep"));
	ASSERT_EQ(asleep.size(), 1U);
	EXPECT_EQ(nameOf(*asleep.front().worn), "SlotMask");
	EXPECT_FALSE(hidden(asleep.front()));
}

// Wherever a drawing has cloth well inside its edges and the head faces the viewer there, cloth is what is seen: no
// hair, ear, or face through it, whatever the hair, the heading, the pose, and the shape of the head. Where the mask is
// under a helmet it is seen in the helmet's opening alone.
TEST_F(HeadClothTest, NothingShowsThroughAHat) {
	constexpr float					 kInside = 9.0F;
	constexpr std::array<glm::vec3, 3> kShapes = {glm::vec3{1.0F}, glm::vec3{0.87F, 0.98F, 1.12F}, glm::vec3{1.1F, 1.0F, 0.93F}};
	struct Wear {
		std::vector<FigureWorn> outfit;
		const char*				clip;
	};
	const std::vector<Wear> wears = {
		{wearing({"SlotHelmet"}), "stand"},
		{wearing({"SlotMask"}), "trudge"},
		{wearing({"SlotMask", "SlotHelmet"}), "bounce"},
		{wearing({"SlotMask"}), "sleep"},
	};
	struct Spot {
		HeadPlace			  place;
		const HeadClothLayer* seen; ///< the outermost cloth there
	};
	const ViewProjection view = gameProjection(human->view);
	const glm::vec3		 ray = glm::normalize(viewRay(view));
	for (const Wear& wear : wears) {
		// Each is cut on a grid of its own, and 96 on 48's. What 96 has of its own is the mask's ribs, so there it is the hair
		// that stands off the head, from the front and from behind.
		for (const float density : {8.0F, 24.0F, 48.0F, 96.0F}) {
			const std::vector<HeadClothLayer> cloth = dressHead(wear.outfit, levelOf(density), *human->figure->clip(wear.clip));
			ASSERT_FALSE(cloth.empty());
			const auto clothRound = [&](const HeadClothLayer& layer, const HeadPlace& place) {
				size_t covered = 0;
				for (int look = 0; look < 9; ++look) {
					const glm::vec2 by{kInside * static_cast<float>(look % 3 - 1), kInside * static_cast<float>(look / 3 - 1)};
					covered += underHeadCloth(std::span(&layer, 1), headDirectionAt({.side = place.side, .at = place.at + by}, 0.0F)) ? 1U : 0U;
				}
				return covered;
			};
			std::vector<Spot> spots;
			for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
				for (int spot = 0; spot < 256; ++spot) {
					// Off the grid's lines, on which a point is in no triangle.
					const HeadPlace place{.side = side, .at = {12.0F * static_cast<float>(spot % 16) + 10.3F, 12.0F * static_cast<float>(spot / 16) + 8.9F}};
					if (glm::distance(place.at, glm::vec2{100.0F}) > 97.0F) {
						continue;
					}
					const size_t	round = clothRound(cloth.back(), place);
					if (round == 9) {
						spots.push_back({.place = place, .seen = &cloth.back()});
					} else if (round == 0 && clothRound(cloth.front(), place) == 9) {
						spots.push_back({.place = place, .seen = &cloth.front()});
					}
				}
			}
			size_t looked = 0;
			for (size_t style = 0; style < kStyles.size(); ++style) {
				const std::string_view hair = kStyles[style];
				const bool			   finest = density == 96.0F;
				if (finest && hair != "Bun" && hair != "Bob" && hair != "Crest") {
					continue;
				}
				const FigureBody plain = person(kStyles[style], style % 2 == 0 ? Beard::Full : Beard::None);
				for (int turn = static_cast<int>(style % 2); turn < 8; turn += finest ? 4 : 2) {
					FigureBody body = plain;
					body.headRadii *= kShapes[(style + static_cast<size_t>(turn / 2)) % kShapes.size()];
					const float			 degrees = static_cast<float>(turn * 45) + 5.0F * static_cast<float>(style);
					const FigureMeshArgs args = argsOf(body, wear.outfit, wear.clip, degrees, density);
					const FigurePose	 pose = poseOf(args);
					const FigureMesh	 built = nearTo(buildFigureMesh(args), projectToView(pose.joints[kHeadJoint], view), 0.25F);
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
						) << nameOf(*seen->worn)
						  << " over " << kStyles[style] << ", " << wear.clip << " at " << degrees << ", " << density << " at " << place.at.x << ", " << place.at.y << ": "
						  << top->r << ", " << top->g << ", " << top->b;
					}
				}
			}
			EXPECT_GT(looked, density == 96.0F ? 200U : 1000U) << wear.clip << " at " << density;
		}
	}
}

// Where a hat isn't what is seen, the head is as it is without one: its hair is in a narrow gap between two pieces of
// cloth, and under the edge of one that stands well off it.
TEST_F(HeadClothTest, WhatShowsInAnOpeningIsTheHeadAsItWas) {
	const std::string band = "<path data-color=\"main\" d=\"M" + levelEdge(35.0F, false) + "L" + levelEdge(15.0F, true) + "Z\"/>";
	const std::string cap = "<path data-color=\"main\" d=\"M-9,-9 H209 L" + levelEdge(45.0F, true) + "Z\"/>";
	const FigureWorn  gapped = hat("band", "Face", "loose=\"0.004\"", {{"head-front.svg", kHeadSize, band}, {"head-back.svg", kHeadSize, band}});
	const FigureWorn  over = hat("cap", "Head", "loose=\"0.004\"", {{"head-front.svg", kHeadSize, cap}, {"head-back.svg", kHeadSize, cap}});
	const FigureWorn  hood = hat("hood", "Head", "loose=\"0.04\"",
								 {{"head-front.svg", kHeadSize, "<path data-color=\"main\" d=\"M0,0 H200 V200 H150 V40 H50 V200 H0 Z\"/>"},
								  {"head-back.svg", kHeadSize, "<path data-color=\"main\" d=\"M0,0 H200 V200 H0 Z\"/>"}});
	const ViewProjection view = gameProjection(human->view);
	const glm::vec3		 ray = glm::normalize(viewRay(view));
	const auto			 lookedAt = [&](const HeadPlace& place, bool isHood) {
		if (isHood) {
			const bool open = place.at.x > 50.0F && place.at.x < 150.0F && place.at.y > 40.0F;
			return place.side == SlotSide::Front && place.at.x > 35.0F && place.at.x < 165.0F && place.at.y > 20.0F && !open;
		}
		const float elevation = glm::degrees(std::asin(headDirectionAt(place, 0.0F).z));
		return elevation > 35.0F && elevation < 45.0F;
	};
	for (const bool isHood : {false, true}) {
		const std::vector<FigureWorn> outfit = isHood ? std::vector<FigureWorn>{hood} : std::vector<FigureWorn>{gapped, over};
		for (const char* style : {"Crop", "Bob"}) {
			const FigureBody body = person(style);
			// At 48 the two edges' lines fill the gap.
			for (const float density : {24.0F, 96.0F}) {
				size_t hair = 0;
				for (int turn = density > 24.0F ? 1 : 0; turn < 8; turn += 2) {
					const float			 degrees = static_cast<float>(turn) * 45.0F + 3.0F;
					const FigureMeshArgs args = argsOf(body, outfit, "stand", degrees, density);
					const FigurePose	 pose = poseOf(args);
					const FigureMesh	 dressed = buildFigureMesh(args);
					const FigureMesh	 bare = buildFigureMesh(argsOf(body, {}, "stand", degrees, density));
					const Ellipsoid		 skull{.centre = pose.joints[kHeadJoint], .radii = body.headRadii, .axes = pose.headAxes};
					for (int spot = 0; spot < 2 * 50 * 50; ++spot) {
						const HeadPlace place{
							.side = spot % 2 == 0 ? SlotSide::Front : SlotSide::Back,
							.at = {4.0F * static_cast<float>(spot / 2 % 50) + 2.3F, 4.0F * static_cast<float>(spot / 100) + 1.9F}
						};
						if (glm::distance(place.at, glm::vec2{100.0F}) > 99.0F || !lookedAt(place, isHood)) {
							continue;
						}
						const glm::vec3 direction = headDirectionAt(place, headTip(human->figure->face, pose.strength));
						const glm::vec3 out = pose.headAxes[0] * direction.x + pose.headAxes[1] * direction.y + pose.headAxes[2] * direction.z;
						if (glm::dot(out, ray) < 0.3F) {
							continue;
						}
						const glm::vec2					  point = projectToView(surfacePoint(skull, direction), view);
						const std::optional<cedar::Color> top = topColorAt(dressed, point);
						ASSERT_TRUE(top.has_value());
						if (same(*top, human->view.outlineColor) || isTone(*top, outfit.front().colors.front())) {
							continue;
						}
						const std::optional<cedar::Color> was = topColorAt(bare, point);
						EXPECT_TRUE(was.has_value() && same(*top, *was)) << (isHood ? "hood over " : "gap over ") << style << " at " << degrees << ", " << density << " at " << place.at.x << ", "
													  << place.at.y << ": " << top->r << ", " << top->g << ", " << top->b;
						hair += isTone(*top, body.parameters.skin) ? 0U : 1U;
					}
				}
				EXPECT_GT(hair, 0U) << (isHood ? "hood over " : "gap over ") << style << " at " << density;
			}
		}
	}
}

// Where a hat's opening turns out of sight, what is past the head is an outline and no more: no dark patch from the skull to
// where the cloth would have been.
TEST_F(HeadClothTest, AnOpeningAtTheHeadsEdgeIsNotFilledIn) {
	const ViewProjection		  view = gameProjection(human->view);
	const std::vector<FigureWorn> helmet = wearing({"SlotHelmet"});
	const float					  loose = helmet.front().garment->slots.front().looseStart;
	const PostureDef&			  joyful = *human->figure->posture("joyful");
	size_t						  opened = 0;
	for (const char* style : {"Bald", "Bun", "Long"}) {
		for (const bool lookingUp : {false, true}) {
			const FigureBody body = person(style, lookingUp ? Beard::Full : Beard::None);
			for (const float density : {48.0F, 96.0F}) {
				const float rim = human->view.lineWidthMeters(human->view.outlineHalfWidthMeters(), density);
				for (const float degrees : {90.0F, 135.0F, 225.0F, 270.0F}) {
					FigureMeshArgs args = argsOf(body, helmet, lookingUp ? "bounce" : "stand", degrees, density);
					FigureMeshArgs bareArgs = argsOf(body, {}, lookingUp ? "bounce" : "stand", degrees, density);
					if (lookingUp) {
						args.posture = bareArgs.posture = &joyful;
					}
					const FigurePose			 pose = poseOf(args);
					const glm::vec2				 middle = projectToView(pose.joints[kHeadJoint], view);
					const FigureMesh			 built = nearTo(buildFigureMesh(args), middle, 0.25F);
					const FigureMesh			 bare = nearTo(buildFigureMesh(bareArgs), middle, 0.25F);
					const std::vector<glm::vec2> skull = outlineOf({.centre = pose.joints[kHeadJoint], .radii = body.headRadii, .axes = pose.headAxes}, 72, view);
					int							 darkRun = 0;
					int							 longest = 0;
					for (size_t step = 0; step < 2 * skull.size(); ++step) {
						const size_t	point = step % skull.size();
						const glm::vec2 along = skull[(point + 1) % skull.size()] - skull[(point + skull.size() - 1) % skull.size()];
						glm::vec2		out = glm::normalize(glm::vec2{along.y, -along.x});
						if (glm::dot(out, skull[point] - skull[(point + skull.size() / 2) % skull.size()]) < 0.0F) {
							out = -out;
						}
						const auto isDark = [&](const FigureMesh& mesh, float past) {
							const std::optional<cedar::Color> top = topColorAt(mesh, skull[point] + past * out);
							return top.has_value() && same(*top, human->view.outlineColor);
						};
						// Cloth is there out to its looseness, and an open head's own outline ends before the second.
						const float beyond = rim + 0.3F * loose;
						const bool	open = isDark(built, 0.4F * loose);
						opened += open ? 1U : 0U;
						darkRun = open && isDark(built, beyond) && !isDark(bare, beyond) ? darkRun + 1 : 0;
						longest = std::max(longest, darkRun);
					}
					// The points are about a rim apart. At an end of the opening the cloth's own outline comes round its corner.
					EXPECT_LT(longest, 3) << style << (lookingUp ? " looking up" : "") << " at " << degrees << ", " << density;
				}
			}
		}
	}
	EXPECT_GT(opened, 100U);
}

// In a helmet's opening is the face: its skin and its eyes, not cloth or a dark filling.
TEST_F(HeadClothTest, TheFaceShowsInAHelmetsOpening) {
	const ViewProjection view = gameProjection(human->view);
	const FigureBody	 body = person("Short");
	const FaceDef&		 face = human->figure->face;
	const auto			 lookAt = [&](const FigureMeshArgs& args, const FigureMesh& built, glm::vec2 at) {
		const FigurePose pose = poseOf(args);
		const glm::vec3	 direction = headDirectionAt({.side = SlotSide::Front, .at = at}, headTip(human->figure->face, pose.strength));
		return topColorAt(built, projectToView(surfacePoint({.centre = pose.joints[kHeadJoint], .radii = body.headRadii, .axes = pose.headAxes}, direction), view));
	};
	for (const std::vector<FigureWorn>& outfit : {wearing({"SlotHelmet"}), wearing({"SlotMask", "SlotHelmet"})}) {
		for (const float density : {24.0F, 48.0F, 96.0F}) {
			for (const float degrees : {0.0F, 45.0F, 315.0F}) {
				const FigureMeshArgs args = argsOf(body, outfit, "stand", degrees, density);
				const FigureMesh	 built = opaque(buildFigureMesh(args));
				const FigureMesh	 bare = opaque(buildFigureMesh(argsOf(body, {}, "stand", degrees, density)));
				int					 looked = 0;
				int					 skin = 0;
				int					 eyes = 0;
				int					 asBare = 0;
				// The two halves of the opening, a line's width in from its edges and from the nose guard's, below the mask's.
				for (const float half : {-1.0F, 1.0F}) {
					for (int spot = 0; spot < 49; ++spot) {
						const glm::vec2 at{100.0F + half * (15.3F + 3.1F * static_cast<float>(spot % 7)), 91.7F + 3.3F * static_cast<float>(spot / 7)};
						const std::optional<cedar::Color> top = lookAt(args, built, at);
						const std::optional<cedar::Color> was = lookAt(args, bare, at);
						ASSERT_TRUE(top.has_value() && was.has_value());
						++looked;
						skin += same(*top, body.parameters.skin) ? 1 : 0;
						eyes += same(*top, face.whiteColor) || same(*top, face.irisColor) ? 1 : 0;
						asBare += same(*top, *was) ? 1 : 0;
					}
				}
				EXPECT_GT(skin, looked / 8) << outfit.size() << " on the head at " << degrees << ", " << density;
				EXPECT_GT(eyes, looked / 8) << outfit.size() << " on the head at " << degrees << ", " << density;
				EXPECT_GT(asBare, looked * 3 / 4) << outfit.size() << " on the head at " << degrees << ", " << density;
			}
		}
	}
}

// At eye level a mass of hair behind the head is painted again past it, and never over a hat or its outline.
TEST_F(HeadClothTest, HairBehindTheHeadIsNotOverAHatAtEyeLevel) {
	const ViewProjection		  view = viewProjection(Viewpoint::Front, human->view);
	const glm::vec3				  ray = glm::normalize(viewRay(view));
	const std::vector<FigureWorn> mask = wearing({"SlotMask"});
	const FigureBody			  body = person("Bob");
	const float					  loose = mask.front().garment->slots.front().looseStart;
	for (const float density : {24.0F, 48.0F, 96.0F}) {
		const std::vector<HeadClothLayer> cloth = dressHead(mask, levelOf(density), *human->figure->clip("stand"));
		const float						  rim = human->view.lineWidthMeters(human->view.outlineHalfWidthMeters(), density);
		size_t							  hatSeen = 0;
		size_t							  edgeSeen = 0;
		size_t							  hairSeen = 0;
		// From behind, the bob is in front of the head and over the mask.
		for (const float degrees : {0.0F, 45.0F, 315.0F}) {
			FigureMeshArgs args = argsOf(body, mask, "stand", degrees, density);
			args.viewpoint = Viewpoint::Front;
			const FigurePose pose = poseOf(args);
			const FigureMesh built = buildFigureMesh(args);
			for (const cedar::Color& color : built.mesh.colors) {
				hairSeen += same(color, body.parameters.hairColor) ? 1U : 0U;
			}
			for (int spot = 0; spot < 2 * 48 * 48; ++spot) {
				const HeadPlace place{
					.side = spot % 2 == 0 ? SlotSide::Front : SlotSide::Back,
					.at = {4.0F * static_cast<float>(spot / 2 % 48) + 6.3F, 4.0F * static_cast<float>(spot / 96) + 4.9F}
				};
				const glm::vec3 direction = headDirectionAt(place, 0.0F);
				const auto		inside = [&](float margin) {
					bool all = glm::distance(place.at, glm::vec2{100.0F}) < 97.0F && underHeadCloth(cloth, direction);
					for (const glm::vec2 by : {glm::vec2{margin, 0.0F}, glm::vec2{-margin, 0.0F}, glm::vec2{0.0F, margin}, glm::vec2{0.0F, -margin}}) {
						all = all && underHeadCloth(cloth, headDirectionAt({.side = place.side, .at = place.at + by}, 0.0F));
					}
					return all;
				};
				const glm::vec3 tipped = headDirectionAt(place, headTip(human->figure->face, pose.strength));
				const glm::vec3 out = pose.headAxes[0] * tipped.x + pose.headAxes[1] * tipped.y + pose.headAxes[2] * tipped.z;
				const float		facing = glm::dot(out, ray);
				const Ellipsoid surface{.centre = pose.joints[kHeadJoint], .radii = body.headRadii + loose, .axes = pose.headAxes};
				if (inside(3.0F) && std::abs(facing) < 0.06F && human->figure->body.headRimLod <= density) {
					const glm::vec2 edge = projectToView(surfacePoint(surface, tipped), view);
					const std::optional<cedar::Color> top = topColorAt(built, edge + 0.5F * rim * glm::normalize(edge - projectToView(surface.centre, view)));
					++edgeSeen;
					ASSERT_TRUE(top.has_value());
					EXPECT_TRUE(same(*top, human->view.outlineColor))
						<< "the edge at " << degrees << ", " << density << ", " << place.at.x << ", " << place.at.y << ": " << top->r << ", " << top->g << ", " << top->b;
				}
				if (!inside(9.0F) || facing < 0.15F) {
					continue;
				}
				const std::optional<cedar::Color> top = topColorAt(built, projectToView(surfacePoint(surface, tipped), view));
				ASSERT_TRUE(top.has_value());
				++hatSeen;
				EXPECT_TRUE(same(*top, human->view.outlineColor) || std::ranges::any_of(mask.front().colors, [&](cedar::Color color) { return isTone(*top, color); }))
					<< "at " << degrees << ", " << density << ", " << place.at.x << ", " << place.at.y << ": " << top->r << ", " << top->g << ", " << top->b;
			}
		}
		EXPECT_GT(hatSeen, 200U) << density;
		EXPECT_GT(hairSeen, 0U) << density;
		if (human->figure->body.headRimLod <= density) {
			EXPECT_GT(edgeSeen, 20U) << density;
		}
	}
}

// A bun coming round over a headband is one piece of hair, as on a bare head: no line where the head's edge goes under it.
TEST_F(HeadClothTest, ABunComingRoundIsWholeOverAHeadband) {
	const FigureBody body = person("Bun");
	for (const Viewpoint viewpoint : {Viewpoint::Game, Viewpoint::Front}) {
		const ViewProjection view = viewProjection(viewpoint, human->view);
		size_t				 hair = 0;
		for (const float degrees : {30.0F, 45.0F, 315.0F, 330.0F}) {
			const auto argsIn = [&](const std::vector<FigureWorn>& outfit) {
				FigureMeshArgs args = argsOf(body, outfit, "stand", degrees, 96.0F);
				args.viewpoint = viewpoint;
				return args;
			};
			const FigurePose pose = poseOf(argsIn({}));
			const Ellipsoid	 skull{.centre = pose.joints[kHeadJoint], .radii = body.headRadii, .axes = pose.headAxes};
			const glm::vec2	 middle = projectToView(skull.centre, view);
			const FigureMesh bare = nearTo(buildFigureMesh(argsIn({})), middle, 0.25F);
			const FigureMesh banded = nearTo(buildFigureMesh(argsIn(wearing({"Headband"}))), middle, 0.25F);
			for (const glm::vec2 at : outlineOf(skull, 48, view)) {
				// From the head's edge out past the band's outline.
				for (const float past : {0.0F, 0.004F, 0.014F}) {
					const glm::vec2 point = at + past * glm::normalize(at - middle);
					if (const auto top = topColorAt(bare, point); top.has_value() && isTone(*top, body.parameters.hairColor)) {
						++hair;
						const auto over = topColorAt(banded, point);
						EXPECT_TRUE(over.has_value() && isTone(*over, body.parameters.hairColor))
							<< (viewpoint == Viewpoint::Game ? "from above" : "from the front") << " at " << degrees << ", " << past
							<< " past the head at " << at.x - middle.x << ", " << at.y - middle.y;
					}
				}
			}
		}
		EXPECT_GT(hair, 40U);
	}
}

// Far off a hat is a few shapes: a mask and a helmet together are a hundred triangles at most, where a bare head's hair is
// about ten. And at every level all three are one mesh, under the limit.
TEST_F(HeadClothTest, AHatFarOffIsAFewShapes) {
	for (const char* style : {"Bun", "Long"}) {
		const FigureBody body = person(style);
		for (const std::vector<FigureWorn>& hat : {wearing({"Headband"}), wearing({"SlotMask"}), wearing({"SlotHelmet"}), wearing({"SlotMask", "SlotHelmet"})}) {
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
					EXPECT_LE(most, bare + 100U) << nameOf(hat.back()) << " over " << style << " at " << density;
				}
			}
		}
	}
}
