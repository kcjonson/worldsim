// The hair and beards of the shipped human (skeleton-figures.md, sections 4.5, 4.6, and 5.8): what each style hangs
// on the head, what a helmet leaves of it, the fall down the back, and each style's size at every detail level.

#include "assets/figure/FigureHead.h"

#include "assets/DetailLevels.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureGarments.h"
#include "assets/figure/FigureMesh.h"
#include "assets/figure/FigureOrder.h"
#include "assets/figure/MeasuredGarments.test.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>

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

		[[nodiscard]] static FigureHead
		head(const FigureBody& body, float density, const HeadHelmet* helmet = nullptr, float steepCheats = 1.0F) {
			return describeHead({
				.figure = *human->figure,
				.body = body,
				.expression = *human->figure->face.expression("content"),
				.strength = steepCheats,
				.steepCheats = steepCheats,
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
			const auto sameAs = [&](cedar::Color other) {
				return std::abs(color.r - other.r) < 1.0e-3F && std::abs(color.g - other.g) < 1.0e-3F && std::abs(color.b - other.b) < 1.0e-3F;
			};
			return sameAs(kMarkedHair) || sameAs(shaded(kMarkedHair, human->figure->shade));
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

	/// Girth and muscle at the ends of their ranges.
	constexpr std::array<std::pair<float, float>, 4> kBodyEnds{{{0.0F, 0.0F}, {1.0F, 0.0F}, {0.0F, 1.0F}, {1.0F, 1.0F}}};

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

// Section 5.17: at eye level the rims of the head and of a mass behind it cover any strip between them thinner than both.
TEST_F(FigureHeadTest, AtEyeLevelHairBesideTheHeadShowsPastTheRimsAndABeardIsItsBandAlone) {
	const float rims = 1.5F * human->view.outlineHalfWidthMeters();
	for (const char* style : {"Bob", "Long"}) {
		const FigureHead seen = head(person(style, Beard::None), 96.0F, nullptr, 0.0F);
		const auto		 mass = std::ranges::find_if(seen.lumps, [](const HeadLump& lump) { return lump.hair; });
		ASSERT_NE(mass, seen.lumps.end());
		EXPECT_GT(mass->radii.x - seen.radii.x, rims) << style;
	}
	const auto underChin = [](const FigureHead& seen) {
		return std::ranges::any_of(seen.lumps, [](const HeadLump& lump) { return lump.behind; });
	};
	EXPECT_TRUE(underChin(head(person("Short", Beard::Full), 96.0F)));
	EXPECT_FALSE(underChin(head(person("Short", Beard::Full), 96.0F, nullptr, 0.0F)));
}

// Section 5.6: an ear is whole or not there, and is past the head's outline, under both rims, where it changes sides.
TEST_F(FigureHeadTest, AnEarIsNeverSeeThroughAndComesRoundUnderTheRims) {
	constexpr float	 kDegrees = std::numbers::pi_v<float> / 180.0F;
	const FigureBody body = person("Bald", Beard::None);
	const auto		 clearOf = [](cedar::Color color, cedar::Color other) {
		  return color.a > 0.0F && color.a < 1.0F && color.r == other.r && color.g == other.g && color.b == other.b;
	};
	// The ways a head is tilted: level, by each posture, and lying.
	std::vector<std::pair<const char*, const PostureDef*>> tilts{{"walk", nullptr}, {"sleep", nullptr}, {"stand", nullptr}};
	for (const PostureDef& posture : human->figure->postures) {
		tilts.emplace_back("stand", &posture);
	}
	for (const Viewpoint viewpoint : {Viewpoint::Game, Viewpoint::Front}) {
		for (const auto& [clip, posture] : tilts) {
			std::string clear;
			for (int turn = 0; turn < 360; turn += 24) {
				const FigureMesh built = buildFigureMesh({
					.figure = *human->figure,
					.body = body,
					.outfit = {},
					.clip = *human->figure->clip(clip),
					.phase = static_cast<float>(turn / 24 % 8) / 8.0F,
					.turnRadians = static_cast<float>(turn) * kDegrees,
					.posture = posture,
					.level = detailLevelFor(human->figure->detailLevels, 24.0F),
					.viewpoint = viewpoint,
					.view = human->view,
				});
				ASSERT_TRUE(built.error.empty()) << built.error;
				if (std::ranges::any_of(built.mesh.colors, [&](cedar::Color color) {
						return clearOf(color, body.parameters.skin) || clearOf(color, human->view.outlineColor);
					})) {
					clear += " " + std::to_string(turn);
				}
			}
			EXPECT_EQ(clear, "") << clip << ", " << (posture != nullptr ? posture->name : "no posture");
		}

		const ViewProjection projection = viewProjection(viewpoint, human->view);
		const FigureHead	 described = head(body, 96.0F, nullptr, projection.steepCheats);
		int					 changes = 0;
		for (const HeadLump& ear : described.lumps) {
			if (!ear.rooted) {
				continue;
			}
			bool before = false;
			for (int tenth = 0; tenth <= 3600; ++tenth) {
				const float		turn = (45.0F + static_cast<float>(tenth) / 10.0F) * kDegrees;
				const glm::vec3 left{std::cos(turn), std::sin(turn), 0.0F};
				const glm::vec3 front{-std::sin(turn), std::cos(turn), 0.0F};
				const Ellipsoid volume{.radii = described.radii, .axes = {left, front, glm::vec3{0.0F, 0.0F, 1.0F}}};
				const bool toward = glm::dot(ear.direction, seenNormal(volume, projection)) >= 0.0F;
				if (tenth > 0 && toward != before) {
					++changes;
					const std::vector<glm::vec2> edge = outlineOf(volume, 360, projection);
					for (const glm::vec2 point : outlineOutside(volume, ear.direction, ear.radii, 30, projection)) {
						const auto distance = [&](glm::vec2 other) { return glm::distance(point, other); };
						const auto nearest = std::ranges::min_element(edge, {}, distance);
						const float within = glm::length(point) >= glm::length(*nearest) ? 0.0F : distance(*nearest);
						EXPECT_LT(within, 0.5F * human->view.outlineHalfWidthMeters())
							<< "at " << 45 + tenth / 10 << ", " << within << " m within the head";
					}
				}
				before = toward;
			}
		}
		EXPECT_EQ(changes, 4) << "each ear goes behind the head and comes back";
	}
}

TEST_F(FigureHeadTest, AHelmetHidesTheHairItCovers) {
	const std::vector<FigureWorn>	guard = human->wearing("Guard");
	HumanFigure						measured = *human;
	const test_support::TempFolder	folder{"figure-head-measured"};
	addMeasuredGarments(measured, folder.path());
	const std::vector<FigureWorn>	helmeted = {measured.worn("MeasuredHelmet")};
	const std::optional<HeadHelmet> worn = helmetOf(*human->figure, helmeted, 96.0F, *human->figure->clip("stand"));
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

// The hair lies on the back and a pack is worn over it: from behind the pack is painted after the fall, and from the
// front, where the pack is the furthest thing from the viewer, before it.
TEST_F(FigureHeadTest, APackIsWornOverTheFall) {
	const std::vector<FigureWorn> traveller = human->wearing("Traveller");
	const auto					  packed = std::ranges::find_if(traveller, [](const FigureWorn& worn) { return !worn.garment->packs.empty(); });
	ASSERT_NE(packed, traveller.end());
	const cedar::Color pack = packed->colors[packed->garment->packs.front().color];
	const auto		   firstOf = [](const FigureMesh& built, const auto& matches) {
		for (size_t vertex = 0; vertex < built.mesh.colors.size(); ++vertex) {
			if (matches(built.mesh.colors[vertex])) {
				return vertex;
			}
		}
		return built.mesh.colors.size();
	};
	const auto isPack = [&](cedar::Color color) {
		return std::abs(color.r - pack.r) < 1.0e-3F && std::abs(color.g - pack.g) < 1.0e-3F && std::abs(color.b - pack.b) < 1.0e-3F;
	};
	const FigureBody longHair = person("Long", Beard::None);
	for (const float turn : {120.0F, 150.0F, 180.0F, 210.0F, 240.0F}) {
		const FigureMesh built = build(longHair, traveller, turn, 48.0F);
		ASSERT_LT(firstOf(built, isPack), built.mesh.colors.size());
		EXPECT_LT(firstOf(built, isHair), firstOf(built, isPack)) << turn;
	}
	for (const float turn : {0.0F, 30.0F, 60.0F, 300.0F, 330.0F}) {
		const FigureMesh built = build(longHair, traveller, turn, 48.0F);
		EXPECT_LT(firstOf(built, isPack), firstOf(built, isHair)) << turn;
	}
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
	EXPECT_TRUE(after(4, 5)) << "a pack is worn over the hair";
	EXPECT_TRUE(parts[5].trunk) << "an arm takes one side of the fall and the trunk together";
	EXPECT_FALSE(after(2, 5) || after(5, 2));

	for (OrderPart& part : parts) {
		part.after.clear();
	}
	orderHairFall(parts, 5, 1, hangs, packs, false);
	EXPECT_TRUE(after(0, 5) && after(1, 5) && after(3, 5));
	EXPECT_TRUE(after(5, 4)) << "the pack is behind the hair when he faces the viewer";
	EXPECT_FALSE(after(2, 5) || after(5, 2));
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

// A cover reaches the edge of the head he is seen by: no scalp shows between its last quads and the rim.
TEST_F(FigureHeadTest, ACoverReachesTheSeenEdgeOfTheHead) {
	for (const HairStyleDef& style : human->figure->hair.styles) {
		const FigureBody body = person(style.name, Beard::None);
		if (!style.edge.has_value()) {
			continue;
		}
		const FigureMesh built = build(body, {}, 0.0F, 96.0F);
		const auto		 isSkin = [&](cedar::Color color) {
			  const cedar::Color skin = human->figure->body.base.skin;
			  return std::abs(color.r - skin.r) < 1.0e-3F && std::abs(color.g - skin.g) < 1.0e-3F && std::abs(color.b - skin.b) < 1.0e-3F;
		};
		float top = std::numeric_limits<float>::max();
		for (size_t vertex = 0; vertex < built.mesh.vertices.size(); ++vertex) {
			if (isSkin(built.mesh.colors[vertex])) {
				top = std::min(top, built.mesh.vertices[vertex].y);
			}
		}
		// A step to the side of a middle part's line, down from the rim.
		for (const float below : {0.02F, 0.025F, 0.03F}) {
			const glm::vec2 point{0.02F, top + below};
			cedar::Color	painted;
			for (size_t index = 0; index + 2 < built.mesh.indices.size(); index += 3) {
				const auto corner = [&](size_t which) {
					const cedar::Vec2 vertex = built.mesh.vertices[built.mesh.indices[index + which]];
					return glm::vec2{vertex.x, vertex.y};
				};
				const auto side = [&](glm::vec2 from, glm::vec2 to) {
					return (to.x - from.x) * (point.y - from.y) - (to.y - from.y) * (point.x - from.x);
				};
				const float first = side(corner(0), corner(1));
				const float second = side(corner(1), corner(2));
				const float third = side(corner(2), corner(0));
				const bool	within = (first >= 0.0F && second >= 0.0F && third >= 0.0F) || (first <= 0.0F && second <= 0.0F && third <= 0.0F);
				if (within && built.mesh.colors[built.mesh.indices[index]].a >= 1.0F) {
					painted = built.mesh.colors[built.mesh.indices[index]];
				}
			}
			EXPECT_FALSE(isSkin(painted)) << style.name << ", " << below << " m under the top of the head";
		}
	}
}

// Section 5.8: a fall has explicit rules against the trunk, the arms, and a pack, and none of them may chase another
// round: every style with a fall, in every outfit on the ends of the body, standing, walking, at a surface, asleep, and
// seated, in every posture standing and at a surface, and in each mood's walk. A mood's walk moves its phase with the
// turn, so every eighth of the cycle is met at six turns.
TEST_F(FigureHeadTest, AFallMakesNoOrderLoopInAnyOutfitAtAnyTurn) {
	struct Posed {
		const char*		  clip;
		int				  frames;
		const PostureDef* posture = nullptr;
	};
	std::vector<Posed> poses{{"stand", 1}, {"walk", 8}, {"workAtSurface", 1}, {"sleep", 1}, {"sit", 1}};
	for (const PostureDef& posture : human->figure->postures) {
		poses.push_back({"stand", 1, &posture});
		poses.push_back({"workAtSurface", 1, &posture});
		if (!posture.walk.empty()) {
			poses.push_back({posture.walk.c_str(), 2, &posture});
		}
	}
	const uint8_t level = detailLevelFor(human->figure->detailLevels, 24.0F);
	for (const HairStyleDef& style : human->figure->hair.styles) {
		if (!style.fall.has_value()) {
			continue;
		}
		ASSERT_LE(style.fall->lod, 24.0F) << "the fall is built at the level this test orders";
		for (const OutfitDef& outfit : human->figure->outfits) {
			const std::vector<FigureWorn> worn = human->wearing(outfit.name);
			for (const auto& [girth, muscle] : kBodyEnds) {
				BodyParameters parameters = human->built(girth, muscle).parameters;
				parameters.hairStyle = style.name;
				const FigureBody body = resolveBody(*human->figure, parameters);
				for (const Posed& posed : poses) {
					int loops = 0;
					for (int turn = 0; turn < 24; ++turn) {
						for (int frame = 0; frame < posed.frames; ++frame) {
							loops += figureOrderLoops({
								.figure = *human->figure,
								.body = body,
								.outfit = worn,
								.clip = *human->figure->clip(posed.clip),
								.phase = static_cast<float>((frame * 8 / posed.frames + (posed.frames > 1 ? turn : 0)) % 8) / 8.0F,
								.turnRadians = static_cast<float>(turn) * 15.0F * std::numbers::pi_v<float> / 180.0F,
								.pins = {.restTop = 0.34F, .handSurface = 0.85F},
								.posture = posed.posture,
								.level = level,
								.view = human->view,
							});
						}
					}
					EXPECT_EQ(loops, 0) << style.name << " in " << outfit.name << ", girth " << girth << ", muscle " << muscle << ", " << posed.clip
										<< ", " << (posed.posture != nullptr ? posed.posture->name : "no posture");
				}
			}
		}
	}
}

// Section 5.17: seen at eye level no part is over another by its height, so the order leans on the rules more. Of what is
// worn only a hang and a pack are parts, and of a style only its fall, so one outfit and one style with none stand for
// the rest; under a fall, which stands off what the back wears, every outfit is met. The postures are met on the
// leanest and the largest build.
TEST_F(FigureHeadTest, TheFrontViewMakesNoOrderLoopInAnyOutfitClipAndPostureAtAnyTurn) {
	const uint8_t level = detailLevelFor(human->figure->detailLevels, 24.0F);
	std::vector<const HairStyleDef*> styles;
	bool							 bare = false;
	for (const HairStyleDef& style : human->figure->hair.styles) {
		if (style.fall.has_value() || !bare) {
			styles.push_back(&style);
		}
		bare = bare || !style.fall.has_value();
	}
	std::vector<const OutfitDef*> ordered;
	bool						  plain = false;
	for (const OutfitDef& outfit : human->figure->outfits) {
		const bool adds = std::ranges::any_of(human->wearing(outfit.name), [](const FigureWorn& worn) {
			return !worn.garment->hangs.empty() || !worn.garment->packs.empty();
		});
		if (adds || !plain) {
			ordered.push_back(&outfit);
		}
		plain = plain || !adds;
	}
	std::vector<const PostureDef*> postures{nullptr};
	for (const PostureDef& posture : human->figure->postures) {
		postures.push_back(&posture);
	}
	for (const HairStyleDef* style : styles) {
		for (const OutfitDef& outfit : human->figure->outfits) {
			if (!style->fall.has_value() && std::ranges::find(ordered, &outfit) == ordered.end()) {
				continue;
			}
			const std::vector<FigureWorn> worn = human->wearing(outfit.name);
			for (const auto& [girth, muscle] : kBodyEnds) {
				BodyParameters parameters = human->built(girth, muscle).parameters;
				parameters.hairStyle = style->name;
				const FigureBody body = resolveBody(*human->figure, parameters);
				for (const ClipDef& clip : human->figure->clips) {
					const bool moodWalk = std::ranges::any_of(human->figure->postures, [&](const PostureDef& mood) { return mood.walk == clip.name; });
					const int  frames = clip.name == "walk" ? 4 : moodWalk ? 2 : 1;
					for (const PostureDef* posture : postures) {
						// A posture is not laid over a lying clip.
						if (posture != nullptr && (clip.lying || girth != muscle || std::ranges::find(ordered, &outfit) == ordered.end())) {
							continue;
						}
						// A mood's walk is played whole: its posture lays nothing over it. Its phase moves with the turn, so every
						// eighth of the cycle is met at six turns.
						if (moodWalk && posture != nullptr) {
							continue;
						}
						std::string looped;
						for (int turn = 0; turn < 360; turn += 15) {
							for (int frame = 0; frame < frames; ++frame) {
								const int loops = figureOrderLoops({
									.figure = *human->figure,
									.body = body,
									.outfit = worn,
									.clip = clip,
									.phase = static_cast<float>((frame * 8 / frames + (moodWalk ? turn / 15 : 0)) % 8) / 8.0F,
									.turnRadians = static_cast<float>(turn) * std::numbers::pi_v<float> / 180.0F,
									.pins = {.restTop = 0.34F, .handSurface = 0.85F},
									.posture = posture,
									.level = level,
									.viewpoint = Viewpoint::Front,
									.view = human->view,
								});
								if (loops > 0) {
									looped += " " + std::to_string(turn);
								}
							}
						}
						EXPECT_EQ(looped, "") << style->name << " in " << outfit.name << ", girth " << girth << ", muscle " << muscle
											  << ", " << clip.name << ", " << (posture != nullptr ? posture->name : "no posture");
					}
				}
			}
		}
	}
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
					ASSERT_TRUE(built.error.empty()) << style.name << ": " << built.error;
					most = std::max(most, built.mesh.vertices.size());
				}
			}
			EXPECT_LT(most, 65535U) << style.name << " at " << density;
			std::cout << " " << density << "=" << most;
		}
		std::cout << "\n";
	}
	// The most a head can cost, on the most a body can: the crest with a full beard on the heavy and brawny body, in
	// every outfit, standing and seated.
	BodyParameters parameters = human->built(1.0F, 1.0F).parameters;
	parameters.hairStyle = "Crest";
	parameters.beard = Beard::Full;
	const FigureBody heaviest = resolveBody(*human->figure, parameters);
	size_t			 most = 0;
	std::string		 where;
	for (const OutfitDef& outfit : human->figure->outfits) {
		const std::vector<FigureWorn> worn = human->wearing(outfit.name);
		for (const float density : human->figure->detailLevels) {
			for (const char* clip : {"stand", "sit"}) {
				for (int turn = 0; turn < 360; turn += 30) {
					const FigureMesh built = buildFigureMesh({
						.figure = *human->figure,
						.body = heaviest,
						.outfit = worn,
						.clip = *human->figure->clip(clip),
						.turnRadians = static_cast<float>(turn) * std::numbers::pi_v<float> / 180.0F,
						.pins = {.restTop = 0.34F},
						.level = detailLevelFor(human->figure->detailLevels, density),
						.view = human->view,
					});
					ASSERT_TRUE(built.error.empty()) << outfit.name << ": " << built.error;
					if (built.mesh.vertices.size() > most) {
						most = built.mesh.vertices.size();
						where = outfit.name + ", " + clip + " at " + std::to_string(turn);
					}
				}
			}
		}
	}
	EXPECT_LT(most, 65535U) << where;
	std::cout << "[ hair     ] the heaviest body with a crest and a full beard: " << most << " (" << where << ")\n";
}

// Each expression of the shipped face is a face of its own at the level its features are drawn, and the mesh of a
// figure in a posture carries that posture's face.
TEST_F(FigureHeadTest, EveryExpressionIsAFaceOfItsOwn) {
	const FigureBody body = person("Bun", Beard::None);
	const auto		 painted = [&](const ExpressionDef& expression) {
		  const FigureHead described = describeHead({
			  .figure = *human->figure,
			  .body = body,
			  .expression = expression,
			  .strength = 1.0F,
			  .headAxes = {glm::vec3{1.0F, 0.0F, 0.0F}, glm::vec3{0.0F, 1.0F, 0.0F}, glm::vec3{0.0F, 0.0F, 1.0F}},
			  .outlineColor = human->view.outlineColor,
			  .pixelsPerMeter = 96.0F,
		  });
		  std::vector<float> numbers;
		  for (const HeadPaint& paint : described.paint) {
			  numbers.push_back(static_cast<float>(paint.kind));
			  numbers.push_back(paint.width);
			  numbers.push_back(paint.color.a);
			  for (const glm::vec3 direction : paint.directions) {
				  numbers.insert(numbers.end(), {direction.x, direction.y, direction.z});
			  }
		  }
		  return numbers;
	};
	const std::vector<ExpressionDef>& expressions = human->figure->face.expressions;
	ASSERT_EQ(expressions.size(), 6U);
	// Where an open eye is an iris dot and no line is drawn yet, an eye that is a line has a mark too: no face
	// loses its eyes between the two levels.
	const auto paintsAt = [&](const ExpressionDef& expression, float density) {
		return describeHead({
								.figure = *human->figure,
								.body = body,
								.expression = expression,
								.strength = 1.0F,
								.headAxes = {glm::vec3{1.0F, 0.0F, 0.0F}, glm::vec3{0.0F, 1.0F, 0.0F}, glm::vec3{0.0F, 0.0F, 1.0F}},
								.outlineColor = human->view.outlineColor,
								.pixelsPerMeter = density,
							})
			.paint.size();
	};
	for (const ExpressionDef& expression : expressions) {
		EXPECT_EQ(paintsAt(expression, 24.0F), paintsAt(*human->figure->face.expression("content"), 24.0F)) << expression.name;
		EXPECT_GT(paintsAt(expression, 24.0F), paintsAt(expression, 8.0F)) << expression.name;
	}
	for (size_t first = 0; first < expressions.size(); ++first) {
		EXPECT_FALSE(painted(expressions[first]).empty());
		for (size_t second = first + 1; second < expressions.size(); ++second) {
			EXPECT_NE(painted(expressions[first]), painted(expressions[second])) << expressions[first].name << " and " << expressions[second].name;
		}
	}

	const auto posed = [&](const PostureDef* posture, const char* clip) {
		return buildFigureMesh({
			.figure = *human->figure,
			.body = body,
			.outfit = human->settler,
			.clip = *human->figure->clip(clip),
			.posture = posture,
			.level = detailLevelFor(human->figure->detailLevels, 96.0F),
			.view = human->view,
		});
	};
	const FigureMesh plain = posed(nullptr, "stand");
	for (const PostureDef& posture : human->figure->postures) {
		const FigureMesh held = posed(&posture, "stand");
		EXPECT_TRUE(held.error.empty()) << posture.name;
		EXPECT_EQ(held.orderLoops, 0) << posture.name;
		EXPECT_NE(held.mesh.vertices, plain.mesh.vertices) << posture.name;
	}
	// The sleep clip's own face, and its pose, whatever posture he held when he lay down.
	const FigureMesh asleep = posed(nullptr, "sleep");
	EXPECT_EQ(posed(human->figure->posture("upset"), "sleep").mesh.vertices, asleep.mesh.vertices);
}
