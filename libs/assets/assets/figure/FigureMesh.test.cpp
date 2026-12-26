// A figure's mesh: its part order over the walk, its size at every detail level, what each level's lod tags keep,
// and the outline and crown the game reads from it.

#include "assets/figure/FigureMesh.h"

#include "assets/ConvexFill.h"
#include "assets/DetailLevels.h"
#include "assets/PartsAsset.h"
#include "assets/ViewProjection.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureCover.h"
#include "assets/figure/FigurePose.h"
#include "assets/figure/FigureScratch.h"
#include "assets/figure/GarmentCut.h"
#include "assets/figure/GarmentDrawings.test.h"
#include "assets/figure/GarmentSlots.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace assets;

namespace {

	class FigureMeshTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() { human = new HumanFigure(loadHumanFigure()); }
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override { ASSERT_NE(human->figure, nullptr); }

		[[nodiscard]] static FigureMesh build(const char* clip, float phase, float turnDegrees, float density, bool outlineHulls = false) {
			return buildFigureMesh({
				.figure = *human->figure,
				.body = human->body,
				.outfit = human->settler,
				.clip = *human->figure->clip(clip),
				.phase = phase,
				.turnRadians = turnDegrees * std::numbers::pi_v<float> / 180.0F,
				.pins = {.handSurface = 0.9F},
				.level = detailLevelFor(human->figure->detailLevels, density),
				.outlineHulls = outlineHulls,
				.view = human->view,
			});
		}

		/// Walking with something in both arms.
		[[nodiscard]] static FigureMeshArgs carryingArgs(
			const FigureCarried* carried, float phase, float turnDegrees, const std::vector<FigureWorn>& outfit, const FigureBody* body = nullptr,
			const PostureDef* posture = nullptr, const char* clip = "carry"
		) {
			return {
				.figure = *human->figure,
				.body = body != nullptr ? *body : human->body,
				.outfit = outfit,
				.clip = *human->figure->clip(clip),
				.phase = phase,
				.turnRadians = turnDegrees * std::numbers::pi_v<float> / 180.0F,
				.carried = carried,
				.posture = posture,
				.level = detailLevelFor(human->figure->detailLevels, 4.0F),
				.view = human->view,
			};
		}

		[[nodiscard]] static FigureMesh
		carrying(const FigureCarried* carried, float phase, float turnDegrees, const std::vector<FigureWorn>& outfit) {
			return buildFigureMesh(carryingArgs(carried, phase, turnDegrees, outfit));
		}

		[[nodiscard]] static bool hasColor(const FigureMesh& built, const char* hex) { return hasColor(built, *parseRgbHexColor(hex)); }

		[[nodiscard]] static bool hasColor(const FigureMesh& built, cedar::Color color) {
			return std::ranges::any_of(built.mesh.colors, [&](const cedar::Color& vertex) {
				return std::abs(vertex.r - color.r) < 1.0e-4F && std::abs(vertex.g - color.g) < 1.0e-4F && std::abs(vertex.b - color.b) < 1.0e-4F;
			});
		}

		/// The Straw Bed's cover as its def gives it: the shipped blanket script over a mattress 0.82 m wide whose
		/// foot is 1.69 m from his head.
		[[nodiscard]] static UseCover blanketCover() {
			const std::filesystem::path scripts = test_support::repoRoot() / "assets" / "shared" / "scripts";
			UseCover					cover{
							   .scriptPath = "@shared/blanket.lua",
							   .script = scripts / "blanket.lua",
							   .preludeDir = scripts / "lib",
							   .outline = {{-0.41F, -0.18F}, {0.41F, -0.18F}, {0.41F, 1.69F}, {-0.41F, 1.69F}},
			   };
			cover.params.setString("color", "#6B7A56");
			cover.params.setString("hemColor", "#8A9670");
			cover.params.setString("hemWidth", "0.05");
			cover.params.setString("hemLod", "24");
			cover.params.setString("upTo", "0.62");
			cover.params.setString("hang", "0.14");
			return cover;
		}

		[[nodiscard]] static CoverSleeper asleep() {
			return coverSleeper(*human->figure, human->body, human->settler, *human->figure->clip("sleep"), {.restTop = 0.36F});
		}

		/// Every point a cloth's shapes hold, in order.
		[[nodiscard]] static std::vector<glm::vec3> pointsOf(const CoverCloth& cloth) {
			std::vector<glm::vec3> points;
			for (const CoverShape& shape : cloth.shapes) {
				points.insert(points.end(), shape.points.begin(), shape.points.end());
				for (const std::vector<glm::vec3>& ring : shape.rings) {
					points.insert(points.end(), ring.begin(), ring.end());
				}
			}
			return points;
		}

		static HumanFigure* human;
		size_t				count = 0; ///< what a test's helper last counted
	};

	HumanFigure* FigureMeshTest::human = nullptr;

} // namespace

TEST_F(FigureMeshTest, NoOrderLoopOverTheWalkAtAnyTurn) {
	int loops = 0;
	for (int turn = 0; turn < 24; ++turn) {
		for (int frame = 0; frame < 64; ++frame) {
			// The order does not depend on the level, so the cheapest one is built.
			loops += build("walk", static_cast<float>(frame) / 64.0F, static_cast<float>(turn) * 15.0F, 4.0F).orderLoops;
		}
	}
	EXPECT_EQ(loops, 0);
	for (const char* clip : {"stand", "work", "workAtSurface"}) {
		for (int turn = 0; turn < 24; ++turn) {
			EXPECT_EQ(build(clip, 0.3F, static_cast<float>(turn) * 15.0F, 4.0F).orderLoops, 0) << clip << " at " << turn * 15;
		}
	}
}

TEST_F(FigureMeshTest, EveryLevelFitsOneMeshAndGrowsWithItsDensity) {
	size_t previous = 0;
	for (const float density : human->figure->detailLevels) {
		for (const char* clip : {"stand", "walk", "workAtSurface", "sleep"}) {
			for (const float turn : {0.0F, 65.0F, 180.0F, 290.0F}) {
				const FigureMesh built = build(clip, 0.25F, turn, density);
				EXPECT_TRUE(built.error.empty()) << built.error;
				EXPECT_GT(built.mesh.vertices.size(), 0U);
				EXPECT_LT(built.mesh.vertices.size(), 65535U);
				EXPECT_EQ(built.mesh.colors.size(), built.mesh.vertices.size());
				EXPECT_EQ(built.mesh.indices.size() % 3, 0U);
			}
		}
		const size_t triangles = build("walk", 0.25F, 0.0F, density).mesh.indices.size() / 3;
		EXPECT_GT(triangles, previous) << density;
		previous = triangles;
	}
	EXPECT_FALSE(buildFigureMesh({
		.figure = *human->figure, .body = human->body, .outfit = {}, .clip = *human->figure->clip("stand"), .level = 7, .view = human->view
	}).error.empty());
}

// Section 3: from the front his height is drawn as it is, his feet on the ground, and his face on the front of his head.
TEST_F(FigureMeshTest, TheFrontViewDrawsHisHeightUnscaledAndHisFaceBeforeHim) {
	const auto front = [&](float turnDegrees) {
		return buildFigureMesh({
			.figure = *human->figure,
			.body = human->body,
			.outfit = human->settler,
			.clip = *human->figure->clip("stand"),
			.turnRadians = turnDegrees * std::numbers::pi_v<float> / 180.0F,
			.level = detailLevelFor(human->figure->detailLevels, 96.0F),
			.viewpoint = Viewpoint::Front,
			.view = human->view,
		});
	};
	const FigureMesh facing = front(0.0F);
	float			 top = 0.0F;
	float			 bottom = -10.0F;
	for (const auto& vertex : facing.mesh.vertices) {
		top = std::min(top, vertex.y);
		bottom = std::max(bottom, vertex.y);
	}
	EXPECT_NEAR(-top, human->body.parameters.height, 0.12F) << "hair and the outline aside";
	EXPECT_NEAR(bottom, 0.0F, 0.04F);

	const cedar::Color mouth = human->figure->face.mouthColor;
	const FigurePose   pose = poseFigure(
		*human->figure,
		human->body,
		*human->figure->clip("stand"),
		evaluateClip(*human->figure, *human->figure->clip("stand"), 0.0F, human->body.girth),
		{},
		0.0F,
		0.0F
	);
	const glm::vec2 head = projectToView(pose.joints[kHeadJoint], viewProjection(Viewpoint::Front, human->view));
	glm::vec2		middle{0.0F};
	int				count = 0;
	for (size_t index = 0; index < facing.mesh.vertices.size(); ++index) {
		if (facing.mesh.colors[index].r == mouth.r && facing.mesh.colors[index].g == mouth.g) {
			middle += glm::vec2{facing.mesh.vertices[index].x, facing.mesh.vertices[index].y};
			++count;
		}
	}
	ASSERT_GT(count, 0);
	middle /= static_cast<float>(count);
	EXPECT_NEAR(middle.x, head.x, 0.01F);
	EXPECT_GT(middle.y, head.y) << "the mouth is on the lower half of the head";
	EXPECT_LT(middle.y, head.y + 0.1F);
	EXPECT_FALSE(hasColor(front(180.0F), mouth));
}

// A node is drawn from the level its lod names: absent at the level below, present at it.
TEST_F(FigureMeshTest, ANodeAppearsAtTheLevelItsLodNames) {
	// The iris (lod 24), the shirt's button line in its trim colour (48), and the belt's buckle (48).
	EXPECT_FALSE(hasColor(build("stand", 0.0F, 0.0F, 8.0F), "#2B1A12"));
	EXPECT_TRUE(hasColor(build("stand", 0.0F, 0.0F, 24.0F), "#2B1A12"));
	EXPECT_FALSE(hasColor(build("stand", 0.0F, 0.0F, 24.0F), human->colorOf("Shirt", "trim")));
	EXPECT_TRUE(hasColor(build("stand", 0.0F, 0.0F, 48.0F), human->colorOf("Shirt", "trim")));
	EXPECT_FALSE(hasColor(build("stand", 0.0F, 0.0F, 24.0F), "#C9A44A"));
	EXPECT_TRUE(hasColor(build("stand", 0.0F, 0.0F, 48.0F), "#C9A44A"));
	// The belt is a piece with a lod of its own (24), and no part has a rim below 24, where its least width on the
	// screen would be most of the figure.
	EXPECT_FALSE(hasColor(build("stand", 0.0F, 180.0F, 8.0F), "#2B2119"));
	EXPECT_TRUE(hasColor(build("stand", 0.0F, 180.0F, 24.0F), "#2B2119"));
	// The rim is the view's part outline, the colour round a placed part and a wall.
	EXPECT_FALSE(hasColor(build("stand", 0.0F, 0.0F, 8.0F), human->view.outlineColor));
	EXPECT_TRUE(hasColor(build("stand", 0.0F, 0.0F, 24.0F), human->view.outlineColor));
	// Every level wears the whole outfit and has its hair.
	for (const float density : human->figure->detailLevels) {
		const FigureMesh built = build("stand", 0.0F, 0.0F, density);
		EXPECT_TRUE(hasColor(built, human->colorOf("Shirt", "main"))) << density;
		EXPECT_TRUE(hasColor(built, human->colorOf("Trousers", "main"))) << density;
		EXPECT_TRUE(hasColor(built, human->colorOf("Shoes", "main"))) << density;
		EXPECT_TRUE(hasColor(built, "#6B3D22")) << density;
	}
}

// Section 5.7: a rim reaches past its part by the view config's one line rule: a pixel at the 24 and 48 levels, where
// half the part outline is less, and that half at the 96 level, where it is more. A view that holds lines only from 48
// leaves the 24 level's rim as written.
TEST_F(FigureMeshTest, ARimReachesAPixelWhereTheViewHoldsALine) {
	// How far the rim's leftmost vertex lies past the leftmost vertex of anything else: the reach of the rim round
	// the arm, or a little more where the hull's corner is mitred there.
	const auto reach = [](const FigureMesh& built, const ViewConfig& view) {
		float rim = 1.0e9F;
		float fill = 1.0e9F;
		for (size_t vertex = 0; vertex < built.mesh.vertices.size(); ++vertex) {
			const cedar::Color& color = built.mesh.colors[vertex];
			const bool			rimmed = color.r == view.outlineColor.r && color.g == view.outlineColor.g && color.b == view.outlineColor.b;
			(rimmed ? rim : fill) = std::min(rimmed ? rim : fill, built.mesh.vertices[vertex].x);
		}
		return fill - rim;
	};
	const auto within = [](float value, float least) { return value >= least - 1.0e-4F && value <= least * 1.2F; };
	EXPECT_TRUE(within(reach(build("stand", 0.0F, 0.0F, 24.0F), human->view), 1.0F / 24.0F)) << reach(build("stand", 0.0F, 0.0F, 24.0F), human->view);
	EXPECT_TRUE(within(reach(build("stand", 0.0F, 0.0F, 48.0F), human->view), 1.0F / 48.0F)) << reach(build("stand", 0.0F, 0.0F, 48.0F), human->view);
	EXPECT_TRUE(within(reach(build("stand", 0.0F, 0.0F, 96.0F), human->view), human->view.outlineHalfWidthMeters()))
		<< reach(build("stand", 0.0F, 0.0F, 96.0F), human->view);

	ViewConfig heldCloser = human->view;
	heldCloser.outlineHeldFromPixelsPerMeter = 48.0F;
	const FigureMesh written = buildFigureMesh({
		.figure = *human->figure,
		.body = human->body,
		.outfit = human->settler,
		.clip = *human->figure->clip("stand"),
		.pins = {.handSurface = 0.9F},
		.level = detailLevelFor(human->figure->detailLevels, 24.0F),
		.view = heldCloser,
	});
	EXPECT_TRUE(within(reach(written, heldCloser), heldCloser.outlineHalfWidthMeters())) << reach(written, heldCloser);
}

TEST_F(FigureMeshTest, OutlineHullsAreTheReferenceLevelsWhateverIsDrawn) {
	const FigureMesh coarse = build("walk", 0.25F, 30.0F, 4.0F, true);
	const FigureMesh reference = build("walk", 0.25F, 30.0F, 24.0F, true);
	const FigureMesh fine = build("walk", 0.25F, 30.0F, 96.0F, true);
	ASSERT_FALSE(reference.outlineHulls.empty());
	EXPECT_EQ(coarse.outlineHulls, reference.outlineHulls);
	EXPECT_EQ(fine.outlineHulls, reference.outlineHulls);
	EXPECT_TRUE(build("walk", 0.25F, 30.0F, 24.0F).outlineHulls.empty());

	// The hulls cover the mesh: no vertex lies far outside their box.
	glm::vec2 low{1.0e9F};
	glm::vec2 high{-1.0e9F};
	for (const std::vector<glm::vec2>& hull : reference.outlineHulls) {
		for (const glm::vec2 point : hull) {
			low = glm::min(low, point);
			high = glm::max(high, point);
		}
	}
	for (const glm::vec2 vertex : fine.mesh.vertices) {
		EXPECT_GT(vertex.x, low.x - 0.02F);
		EXPECT_LT(vertex.x, high.x + 0.02F);
		EXPECT_GT(vertex.y, low.y - 0.02F);
		EXPECT_LT(vertex.y, high.y + 0.02F);
	}
}

// Each thread builds every mesh, from a different place in the list, so a build's scratch has held another's before it
// and others are building beside it.
TEST_F(FigureMeshTest, AMeshIsTheSameBuiltOnAnyThreadAmongOthers) {
	CoverScript		  script(blanketCover());
	const CoverSpread spread = script.spread(asleep(), 7);
	ASSERT_TRUE(spread.error.empty()) << spread.error;
	const FigureCarried						   crate{.halfWidth = 0.4F, .halfDepth = 0.2F, .halfHeight = 0.15F};
	// Two strips, one behind him and one before, so a sitter is cut among them.
	const float		 far = std::numeric_limits<float>::infinity();
	const FigureSeat seat{
		.strips = {
			{.layoutStrip = 0, .anchorLocalY = -0.3F, .minX = -far, .maxX = far, .proxies = {{.point = {0.0F, -0.3F, 0.5F}, .radius = 0.1F}}},
			{.layoutStrip = 1, .anchorLocalY = 0.1F, .minX = 0.0F, .maxX = far, .proxies = {{.point = {0.2F, 0.1F, 0.2F}, .radius = 0.1F}}},
		}
	};
	HumanFigure								   dressed = *human;
	test_support::TempFolder				   folder{"figure-mesh-threads"};
	addTestGarments(dressed, folder.path());
	const std::vector<std::vector<FigureWorn>> outfits = {
		human->settler, human->wearing("Traveller"), {dressed.worn("SlotDress"), dressed.worn("OpenCoat"), dressed.worn("SlotHelmet")}
	};
	std::vector<FigureMeshArgs> wanted;
	for (const float turn : {20.0F, 155.0F, 290.0F}) {
		for (const float density : {4.0F, 24.0F, 96.0F}) {
			for (const std::vector<FigureWorn>& outfit : outfits) {
				FigureMeshArgs args = carryingArgs(&crate, 0.3F, turn, outfit);
				args.level = detailLevelFor(human->figure->detailLevels, density);
				args.outlineHulls = density < 24.0F;
				wanted.push_back(args);
				wanted.push_back({
					.figure = *human->figure,
					.body = human->body,
					.outfit = outfit,
					.clip = *human->figure->clip("sleep"),
					.turnRadians = args.turnRadians,
					.pins = {.restTop = 0.36F},
					.cloth = &spread.cloth,
					.level = args.level,
					.outlineHulls = args.outlineHulls,
					.view = human->view,
				});
				wanted.push_back({
					.figure = *human->figure,
					.body = human->body,
					.outfit = outfit,
					.clip = *human->figure->clip("sit"),
					.turnRadians = args.turnRadians,
					.pins = {.restTop = 0.45F},
					.seat = &seat,
					.level = args.level,
					.outlineHulls = args.outlineHulls,
					.view = human->view,
				});
			}
		}
	}
	std::vector<FigureMesh> alone;
	for (const FigureMeshArgs& args : wanted) {
		alone.push_back(buildFigureMesh(args));
		ASSERT_TRUE(alone.back().error.empty()) << alone.back().error;
		// A skirt lies over his lap, so one turned to the viewer can be drawn wholly over the seat: one slice, after
		// both strips.
		const bool skirted = args.outfit.data() == outfits.back().data();
		ASSERT_EQ(alone.back().slices.size() > (skirted ? 0U : 1U), args.seat != nullptr);
		if (alone.back().slices.size() == 1) {
			EXPECT_TRUE(alone.back().slices.front().afterItem);
		}
	}

	constexpr size_t					 kThreads = 4;
	std::vector<std::vector<FigureMesh>> together(kThreads, std::vector<FigureMesh>(wanted.size()));
	{
		std::vector<std::jthread> threads;
		for (size_t thread = 0; thread < kThreads; ++thread) {
			threads.emplace_back([&, thread] {
				for (size_t step = 0; step < wanted.size(); ++step) {
					const size_t index = (step + thread * wanted.size() / kThreads) % wanted.size();
					together[thread][index] = buildFigureMesh(wanted[index]);
				}
			});
		}
	}
	const auto sameColors = [](const cedar::Color& first, const cedar::Color& second) {
		return first.r == second.r && first.g == second.g && first.b == second.b && first.a == second.a;
	};
	const auto sameSlice = [](const FigureSlice& first, const FigureSlice& second) {
		return first.sameKey(second) && first.firstIndex == second.firstIndex && first.indexCount == second.indexCount && first.frontY == second.frontY;
	};
	for (size_t thread = 0; thread < kThreads; ++thread) {
		for (size_t index = 0; index < wanted.size(); ++index) {
			const FigureMesh& mesh = together[thread][index];
			EXPECT_TRUE(mesh.mesh.vertices == alone[index].mesh.vertices) << "thread " << thread << " mesh " << index;
			EXPECT_TRUE(mesh.mesh.indices == alone[index].mesh.indices) << "thread " << thread << " mesh " << index;
			EXPECT_TRUE(std::ranges::equal(mesh.mesh.colors, alone[index].mesh.colors, sameColors)) << "thread " << thread << " mesh " << index;
			EXPECT_TRUE(mesh.outlineHulls == alone[index].outlineHulls) << "thread " << thread << " mesh " << index;
			EXPECT_TRUE(mesh.hullSlices == alone[index].hullSlices) << "thread " << thread << " mesh " << index;
			EXPECT_TRUE(std::ranges::equal(mesh.slices, alone[index].slices, sameSlice)) << "thread " << thread << " mesh " << index;
		}
	}
}

TEST(FigureScratchTest, ABuildStartsWhereTheLastOneDidHoweverMuchThatTook) {
	const auto firstOf = [](size_t takes) {
		const FigureScratch::Use build;
		void* const				 first = FigureScratch::take(64, 8);
		for (size_t take = 1; take < takes; ++take) {
			std::ranges::fill_n(static_cast<std::byte*>(FigureScratch::take(FigureScratch::kKeptBytes / 4, 8)), FigureScratch::kKeptBytes / 4, std::byte{1});
		}
		return first;
	};
	void* const first = firstOf(1);
	EXPECT_EQ(firstOf(12), first);
	EXPECT_EQ(firstOf(1), first);
}

TEST(FigureScratchTest, AStepOfABuildGivesBackWhatItTookAndNoMore) {
	const FigureScratch::Use build;
	int* const				 kept = static_cast<int*>(FigureScratch::take(sizeof(int), alignof(int)));
	*kept = 7;
	const auto step = [] {
		const FigureScratch::Use painting;
		void* const				 first = FigureScratch::take(FigureScratch::kKeptBytes / 2, 8);
		std::ranges::fill_n(static_cast<std::byte*>(first), FigureScratch::kKeptBytes / 2, std::byte{1});
		return first;
	};
	void* const first = step();
	EXPECT_EQ(step(), first);
	EXPECT_EQ(step(), first);
	EXPECT_EQ(*kept, 7);
}

TEST_F(FigureMeshTest, CrownIsTheTopOfTheHeadOnTheScreen) {
	const FigureMesh standing = build("stand", 0.0F, 0.0F, 96.0F);
	float			 top = 1.0e9F;
	for (const glm::vec2 vertex : standing.mesh.vertices) {
		top = std::min(top, vertex.y);
	}
	// Above it there is only the rim. The base human's 1.72 m is 0.6 m up the screen, and the back of the head and
	// the bun on it reach further.
	EXPECT_NEAR(standing.crown.y, top, 0.02F);
	EXPECT_LT(standing.crown.y, -1.72F * human->view.heightRatio);
	EXPECT_GT(standing.crown.y, -1.72F * human->view.heightRatio - 0.25F);
	// Lying, the head is at the origin, so the crown is near it.
	EXPECT_LT(std::abs(build("sleep", 0.0F, 65.0F, 96.0F).crown.y), 0.35F);
}

TEST_F(FigureMeshTest, TheBareBodyDrawsNoGarment) {
	const FigureMesh bare = buildFigureMesh({
		.figure = *human->figure, .body = human->body, .outfit = {}, .clip = *human->figure->clip("stand"), .level = 4, .view = human->view
	});
	EXPECT_TRUE(bare.error.empty());
	EXPECT_FALSE(hasColor(bare, human->colorOf("Shirt", "main")));
	EXPECT_TRUE(hasColor(bare, "#E3AB7C"));
}

// A bed's cover is its script's cloth drawn in the sleeper's mesh: over his legs and arms, which are not drawn under
// it, his head and shirt out of it, one clean order at every turn and for every sleeper's seed, and nothing of it on a
// sleeper whose bed has none or on a figure that does not lie.
TEST_F(FigureMeshTest, ACoverIsDrawnOverASleeperFromTheFootToHisChest) {
	const UseCover	   cover = blanketCover();
	const cedar::Color blanket = *parseRgbHexColor("#6B7A56");
	const cedar::Color hem = *parseRgbHexColor("#8A9670");
	const auto		   sleeper = [&](const char* clip, const CoverCloth* cloth, float turnDegrees, float density, bool outlineHulls = false) {
		return buildFigureMesh({
			.figure = *human->figure,
			.body = human->body,
			.outfit = human->settler,
			.clip = *human->figure->clip(clip),
			.turnRadians = turnDegrees * std::numbers::pi_v<float> / 180.0F,
			.pins = {.restTop = 0.36F},
			.cloth = cloth,
			.level = detailLevelFor(human->figure->detailLevels, density),
			.outlineHulls = outlineHulls,
			.view = human->view,
		});
	};
	const cedar::Color shoes = human->settler[2].colors[0];
	const cedar::Color shirt = human->settler[0].colors[0];
	ASSERT_TRUE(hasColor(sleeper("sleep", nullptr, 0.0F, 96.0F), shoes));
	for (const uint32_t seed : {1U, 2U, 3U}) {
		const CoverSpread spread = CoverScript(cover).spread(asleep(), seed);
		ASSERT_TRUE(spread.error.empty()) << spread.error;
		for (const float density : human->figure->detailLevels) {
			for (int turn = 0; turn < 24; ++turn) {
				const float		  degrees = static_cast<float>(turn) * 15.0F;
				const std::string where = "seed " + std::to_string(seed) + ", turn " + std::to_string(degrees) + " at " + std::to_string(density);
				const FigureMesh  covered = sleeper("sleep", &spread.cloth, degrees, density);
				ASSERT_TRUE(covered.error.empty());
				EXPECT_EQ(covered.orderLoops, 0) << where;
				EXPECT_TRUE(hasColor(covered, blanket)) << where;
				EXPECT_FALSE(hasColor(covered, shoes)) << "his feet are under it, " << where;
				EXPECT_TRUE(hasColor(covered, shirt)) << "his chest is out of it, " << where;
				EXPECT_EQ(hasColor(covered, hem), density >= 24.0F) << "the hem's band by its lod, " << where;
				// His hair is painted after the last of the cloth: the head is over the cover.
				const cedar::Color hair = human->body.parameters.hairColor;
				size_t			   lastCloth = 0;
				size_t			   lastHair = 0;
				for (size_t vertex = 0; vertex < covered.mesh.colors.size(); ++vertex) {
					const cedar::Color& color = covered.mesh.colors[vertex];
					const auto			is = [&](cedar::Color other) {
						 return std::abs(color.r - other.r) < 1.0e-4F && std::abs(color.g - other.g) < 1.0e-4F && std::abs(color.b - other.b) < 1.0e-4F;
					};
					lastCloth = is(blanket) ? vertex : lastCloth;
					lastHair = is(hair) ? vertex : lastHair;
				}
				EXPECT_GT(lastHair, lastCloth) << where;
			}
		}
	}
	const CoverSpread spread = CoverScript(cover).spread(asleep(), 1);
	EXPECT_FALSE(hasColor(sleeper("sleep", nullptr, 0.0F, 96.0F), blanket));
	EXPECT_FALSE(hasColor(sleeper("stand", &spread.cloth, 0.0F, 96.0F), blanket)) << "a cover is over a lying figure only";

	// The outline is his head and shoulders and the cloth lifted over him, not the cloth lying flat on the mattress,
	// which the mesh says it paints past:
	// at a quarter turn he lies across the screen, and the mattress's near edge is 0.41 m down it from his middle.
	const FigureMesh outlined = sleeper("sleep", &spread.cloth, 90.0F, 24.0F, true);
	ASSERT_FALSE(outlined.outlineHulls.empty());
	EXPECT_TRUE(outlined.paintsPastOutline);
	EXPECT_FALSE(sleeper("sleep", nullptr, 90.0F, 24.0F).paintsPastOutline);
	const float nearEdge = 0.41F - 0.36F * human->view.heightRatio;
	float		hullsLeft = 0.0F;
	float		hullsNear = std::numeric_limits<float>::lowest();
	for (const std::vector<glm::vec2>& hull : outlined.outlineHulls) {
		for (const glm::vec2 point : hull) {
			hullsLeft = std::min(hullsLeft, point.x);
			hullsNear = std::max(hullsNear, point.y);
		}
	}
	float meshNear = std::numeric_limits<float>::lowest();
	for (const auto& vertex : outlined.mesh.vertices) {
		meshNear = std::max(meshNear, vertex.y);
	}
	EXPECT_LT(outlined.minX, -1.68F) << "the cloth reaches the mattress's foot";
	EXPECT_GT(meshNear, nearEdge) << "and its near edge, and hangs down it";
	EXPECT_LT(hullsLeft, -1.2F) << "his outline has the cloth lifted over his legs";
	EXPECT_LT(hullsNear, meshNear - 0.03F) << "and not the cloth lying flat beside him and hanging down the side";
}

// The script's draws follow from its seed: one sleeper's cloth is the same however often it is spread, and another's
// is pulled up differently. One kept script serves every run, and a run leaves nothing for the next: a cloth is the
// same whatever was spread before it, and a script cannot keep a global or change a library. A script that fails
// gives its error and no cloth, and a script saved again is read again at the next run.
TEST_F(FigureMeshTest, ACoversClothIsOneShapeASeedAndAnotherForAnotherSeed) {
	const UseCover	   cover = blanketCover();
	const CoverSleeper sleeper = asleep();
	CoverScript		   script(cover);
	const CoverSpread  first = script.spread(sleeper, 7);
	const CoverSpread  other = script.spread(sleeper, 8);
	const CoverSpread  again = script.spread(sleeper, 7);
	ASSERT_TRUE(first.error.empty()) << first.error;
	ASSERT_TRUE(other.error.empty()) << other.error;
	ASSERT_FALSE(first.cloth.shapes.empty());
	EXPECT_EQ(pointsOf(first.cloth), pointsOf(again.cloth));
	EXPECT_EQ(first.cloth.hides, again.cloth.hides);
	EXPECT_NE(pointsOf(first.cloth), pointsOf(other.cloth));
	EXPECT_EQ(pointsOf(CoverScript(cover).spread(sleeper, 7).cloth), pointsOf(first.cloth)) << "a script readied afresh gives the same";

	// The frame the script is told of: his feet are along +y from his head, and he lies on the mattress's top.
	EXPECT_GT(sleeper.hips.y, sleeper.neck.y + 0.3F);
	EXPECT_NEAR(sleeper.head.x, 0.0F, 1e-3F);
	EXPECT_GT(sleeper.hips.z, 0.36F);

	// A script that tries every way to keep something: each run its sheet is as high as what it finds kept.
	const test_support::TempFolder temporary{"cover-script"};
	UseCover					   keeper = cover;
	keeper.script = temporary.path() / "keeper.lua";
	std::ofstream(keeper.script) << R"lua(
local found = (kept or 0) + (_G.kept or 0) + (lib.kept or 0) + (lib.num.kept or 0) + (math.kept or 0)
	+ (sleeper.kept or 0) + (params.kept or 0) + (cloth.kept or 0) + (string.kept or 0) + (math.pi ~= math.pi * 1 and 1 or 0)
local refused = 0
for _, attempt in ipairs({
	function() lib.kept = 1 end,
	function() lib.num.kept = 1 end,
	function() lib.num.clamp = function() return 0 end end,
	function() math.kept = 1 end,
	function() math.pi = 3 end,
	function() string.kept = 1 end,
	function() getmetatable("").__index.kept = 1 end,
	function() setmetatable(lib, {}) end,
	function() load("kept = 1")() end,
	function() setmetatable({}, { __gc = function() cloth:hide(1) end }) end,
	function() setmetatable({}, { __close = function() cloth:hide(1) end }) end,
}) do
	if not pcall(attempt) then
		refused = refused + 1
	end
end
kept = 1
_G.kept = 1
sleeper.kept, params.kept, cloth.kept = 1, 1, 1
rawset(lib, "kept", 1)
local height = found + refused + math.random()
cloth:flat({ points = { { x = 0, y = 0, z = height }, { x = 1, y = 0, z = height }, { x = 0, y = 1, z = height } }, color = Color.rgba(1, 1, 1, 1) })
)lua";
	CoverScript		  keeping(keeper);
	const CoverSpread one = keeping.spread(sleeper, 3);
	const CoverSpread two = keeping.spread(sleeper, 3);
	ASSERT_TRUE(one.error.empty()) << one.error;
	ASSERT_EQ(one.cloth.shapes.size(), 1U);
	EXPECT_EQ(pointsOf(one.cloth), pointsOf(two.cloth)) << "nothing the first run set reached the second";
	EXPECT_GE(one.cloth.shapes[0].points[0].z, 11.0F) << "each write to what every run shares was refused, and each finalizer";
	EXPECT_LT(one.cloth.shapes[0].points[0].z, 12.0F) << "and the first run found nothing kept";

	UseCover broken = cover;
	broken.script = temporary.path() / "broken.lua";
	std::ofstream(broken.script) << "cloth:flat({ points = {}, colour = 1 })";
	CoverScript		  breaking(broken);
	const CoverSpread failed = breaking.spread(sleeper, 7);
	EXPECT_NE(failed.error.find("unknown key 'colour' in cloth:flat"), std::string::npos) << failed.error;
	EXPECT_TRUE(failed.cloth.shapes.empty());
	// Saved again, with a time of its own whatever the file system's clock steps by.
	const auto save = [&](const char* source, int minutes) {
		std::ofstream(broken.script) << source;
		std::filesystem::last_write_time(broken.script, std::filesystem::last_write_time(broken.script) + std::chrono::minutes(minutes));
	};
	save("cloth:hide(1)", 1);
	const CoverSpread mended = breaking.spread(sleeper, 7);
	EXPECT_TRUE(mended.error.empty()) << mended.error;
	EXPECT_EQ(mended.cloth.hides.size(), 1U) << "the kept script reads the file as it is now";
	save("cloth:flat({", 2);
	EXPECT_FALSE(breaking.spread(sleeper, 7).error.empty()) << "a file that does not compile";
	save("cloth:hide(2)", 3);
	EXPECT_EQ(breaking.spread(sleeper, 7).cloth.hides, std::vector<size_t>{1}) << "and mended, it runs again";
	UseCover misspelt = cover;
	misspelt.params.setString("hemWidht", "0.05");
	EXPECT_NE(CoverScript(misspelt).spread(sleeper, 7).error.find("hemWidht is not read by blanket.lua"), std::string::npos);
}

// A run has a budget of instructions and of memory. A script that loops, catching the error or not, and one that
// holds more and more, each ends in a script error and no cloth, and the kept script runs the next file as ever.
TEST_F(FigureMeshTest, ACoverScriptPastItsBudgetIsAnErrorAndNoCloth) {
	const test_support::TempFolder temporary{"cover-budget"};
	UseCover					   cover = blanketCover();
	cover.script = temporary.path() / "runaway.lua";
	int		   saves = 0;
	const auto save = [&](const char* source) {
		std::ofstream(cover.script) << source;
		std::filesystem::last_write_time(cover.script, std::filesystem::last_write_time(cover.script) + std::chrono::minutes(++saves));
	};
	save("cloth:hide(1) while true do end");
	CoverScript		   script(cover);
	const CoverSleeper sleeper = asleep();
	const CoverSpread  looped = script.spread(sleeper, 1);
	EXPECT_NE(looped.error.find("ran past its budget"), std::string::npos) << looped.error;
	EXPECT_TRUE(looped.cloth.shapes.empty());
	EXPECT_TRUE(looped.cloth.hides.empty()) << "what it wrote before it ran away is not kept";

	save("while true do pcall(function() while true do end end) end");
	EXPECT_NE(script.spread(sleeper, 1).error.find("ran past its budget"), std::string::npos) << "catching the error does not buy another budget";

	save("local held = {} while true do held[#held + 1] = {} end");
	const CoverSpread hoarded = script.spread(sleeper, 1);
	EXPECT_NE(hoarded.error.find("held more than its budget"), std::string::npos) << hoarded.error;

	save("cloth:hide(2)");
	EXPECT_EQ(script.spread(sleeper, 1).cloth.hides, std::vector<size_t>{1}) << "the state runs on after a run that was ended";
	EXPECT_TRUE(CoverScript(blanketCover()).spread(sleeper, 1).error.empty()) << "the shipped blanket is far inside it";
}

// A lump smaller than the pixel and a half its lit tone is shifted by is still drawn: the shift is held to a share of
// the lump, and a lit tone that misses it leaves it all in its shaded one.
TEST_F(FigureMeshTest, ALumpTooSmallForItsTonesShiftIsStillDrawn) {
	const auto hairVertices = [&](float radius, float lod) {
		FigureDef figure = *human->figure;
		const auto bun = std::ranges::find(figure.hair.styles, figure.body.base.hairStyle, &HairStyleDef::name);
		ASSERT_NE(bun, figure.hair.styles.end());
		ASSERT_FALSE(bun->masses.empty());
		bun->masses[0].radii = glm::vec3{radius};
		bun->masses[0].lod = lod;
		const FigureMesh built = buildFigureMesh({
			.figure = figure,
			.body = human->body,
			.outfit = human->settler,
			.clip = *figure.clip("stand"),
			.turnRadians = std::numbers::pi_v<float>,
			.level = detailLevelFor(figure.detailLevels, 24.0F),
			.view = human->view,
		});
		const cedar::Color hair = human->body.parameters.hairColor;
		const cedar::Color shadedHair = shaded(hair, figure.shade);
		count = 0;
		for (const cedar::Color& color : built.mesh.colors) {
			const auto is = [&](cedar::Color other) {
				return std::abs(color.r - other.r) < 1.0e-4F && std::abs(color.g - other.g) < 1.0e-4F && std::abs(color.b - other.b) < 1.0e-4F;
			};
			count += is(hair) || is(shadedHair) ? 1 : 0;
		}
	};
	// A bun 3 cm across at 24 px/m, where its tone's shift is 6 cm; and the same head with the bun not drawn.
	hairVertices(0.015F, 24.0F);
	const size_t withBun = count;
	hairVertices(0.015F, 1000.0F);
	EXPECT_GT(withBun, count);
}

// The neck's top is inside the head, so the head is drawn over it however he lies: with his head up the screen (a bed
// at turn 90) the neck's skin was painted across his chin. At a point of the neck under his chin, his mouth is painted
// after the last skin laid there.
TEST_F(FigureMeshTest, ASleepersNeckIsNeverOverHisFace) {
	const cedar::Color mouth = human->figure->face.mouthColor;
	const cedar::Color skin = human->body.parameters.skin;
	const cedar::Color shadedSkin = shaded(skin, human->figure->shade);
	const auto		   same = [](const cedar::Color& first, const cedar::Color& second) {
		return std::abs(first.r - second.r) < 1.0e-4F && std::abs(first.g - second.g) < 1.0e-4F && std::abs(first.b - second.b) < 1.0e-4F;
	};
	const ClipDef& sleep = *human->figure->clip("sleep");
	for (int turn = 0; turn < 24; ++turn) {
		const float		 turnRadians = static_cast<float>(turn) * 15.0F * std::numbers::pi_v<float> / 180.0F;
		const FigurePose pose = poseFigure(*human->figure, human->body, sleep, evaluateClip(*human->figure, sleep, 0.0F, human->body.girth), {}, turnRadians);
		const glm::vec2 underChin =
			projectToView(glm::mix(pose.joints[kHeadJoint], pose.joints[kSpineTopJoint], 0.6F), gameProjection(human->view));
		const FigureMesh sleeper = buildFigureMesh({
			.figure = *human->figure,
			.body = human->body,
			.outfit = human->settler,
			.clip = sleep,
			.turnRadians = turnRadians,
			.level = detailLevelFor(human->figure->detailLevels, 96.0F),
			.view = human->view,
		});
		const cedar::TessellatedMesh& mesh = sleeper.mesh;
		size_t						  lastSkin = 0;
		size_t						  firstMouth = mesh.indices.size();
		for (size_t triangle = 0; triangle * 3 + 2 < mesh.indices.size(); ++triangle) {
			const uint16_t*	   corners = &mesh.indices[triangle * 3];
			const cedar::Color color = mesh.colors[corners[0]];
			if (same(color, mouth)) {
				firstMouth = std::min(firstMouth, triangle);
			}
			if (!same(color, skin) && !same(color, shadedSkin)) {
				continue;
			}
			const auto side = [&](size_t from, size_t to) {
				const glm::vec2 start{mesh.vertices[corners[from]].x, mesh.vertices[corners[from]].y};
				const glm::vec2 end{mesh.vertices[corners[to]].x, mesh.vertices[corners[to]].y};
				return (end.x - start.x) * (underChin.y - start.y) - (end.y - start.y) * (underChin.x - start.x);
			};
			const float first = side(0, 1);
			const float second = side(1, 2);
			const float third = side(2, 0);
			if ((first >= 0.0F && second >= 0.0F && third >= 0.0F) || (first <= 0.0F && second <= 0.0F && third <= 0.0F)) {
				lastSkin = triangle;
			}
		}
		ASSERT_LT(firstMouth, mesh.indices.size()) << "a mouth at turn " << turn * 15;
		EXPECT_LT(lastSkin, firstMouth) << "the neck over the face at turn " << turn * 15;
	}
}

// What he carries is a record of its own: his mesh holds none of it, says where it goes, and is cut in two about it.
TEST_F(FigureMeshTest, ACarriedThingCutsTheMeshInTwoAndIsNotInIt) {
	const FigureCarried pile{.halfWidth = 0.2F, .halfDepth = 0.1F, .halfHeight = 0.03F};
	const FigureCarried crate{.halfWidth = 0.45F, .halfDepth = 0.3F, .halfHeight = 0.25F};
	const FigureMesh	empty = carrying(nullptr, 0.3F, 0.0F, human->settler);
	EXPECT_FALSE(empty.carry.has_value());
	EXPECT_FALSE(build("walk", 0.3F, 0.0F, 4.0F).carry.has_value());
	for (const FigureCarried* carried : {&pile, &crate}) {
		for (int turn = 0; turn < 24; ++turn) {
			const FigureMesh built = carrying(carried, 0.3F, static_cast<float>(turn) * 15.0F, human->settler);
			ASSERT_TRUE(built.error.empty());
			ASSERT_TRUE(built.carry.has_value());
			const FigureCarry& carry = *built.carry;
			// The thing adds nothing to his mesh: it is the mesh of the same pose with empty arms, but for what the
			// order of his own parts hides.
			const FigureMesh bare = carrying(nullptr, 0.3F, static_cast<float>(turn) * 15.0F, human->settler);
			EXPECT_NEAR(static_cast<float>(built.mesh.vertices.size()), static_cast<float>(bare.mesh.vertices.size()), 8.0F);
			EXPECT_EQ(carry.indexCount % 3, 0U);
			ASSERT_LE(carry.indexCount, built.mesh.indices.size());
			for (const uint16_t index : built.mesh.indices) {
				ASSERT_LT(index, built.mesh.vertices.size()) << "at " << turn * 15;
			}
		}
	}
	// Before him as he faces the viewer, past him from behind, and to the side he faces from the side.
	const auto at = [&](const FigureCarried& carried, float turn) { return carrying(&carried, 0.3F, turn, human->settler).carry->point; };
	EXPECT_GT(at(pile, 0.0F).y, at(pile, 180.0F).y + 0.3F);
	EXPECT_GT(std::abs(at(pile, 90.0F).x), 0.15F);
	EXPECT_LT(at(pile, 90.0F).x * at(pile, 270.0F).x, 0.0F);
	EXPECT_NEAR(at(pile, 0.0F).x, 0.0F, 0.02F);
	// Facing the viewer all of him but his hands is under a log, and his hands too under a crate; from behind most
	// of him is over either.
	const auto under = [&](const FigureCarried& carried, float turn) {
		const FigureMesh built = carrying(&carried, 0.3F, turn, human->settler);
		return static_cast<float>(built.carry->indexCount) / static_cast<float>(built.mesh.indices.size());
	};
	EXPECT_GT(under(pile, 0.0F), 0.6F);
	EXPECT_LT(under(pile, 0.0F), under(crate, 0.0F));
	EXPECT_LT(under(pile, 180.0F), under(pile, 0.0F));
}

// His hands are over a thing they reach past and under a deeper one, and which it is turns where his hands are level
// with its far face: 1.85 of its half depth out from his chest, its middle being 0.85 out. An arm's reach decides
// it, so it is found here by halving and held to the arm.
TEST_F(FigureMeshTest, HandsAreOverACarriedThingTheyReachPastItsFarFace) {
	const auto over = [&](float halfDepth) {
		const FigureCarried thing{.halfWidth = 0.3F, .halfDepth = halfDepth, .halfHeight = 0.1F};
		return carrying(&thing, 0.0F, 0.0F, human->settler).carry->handsOver;
	};
	ASSERT_TRUE(over(0.02F));
	ASSERT_FALSE(over(0.6F));
	float shallow = 0.02F;
	float deep = 0.6F;
	while (deep - shallow > 0.0005F) {
		const float middle = (shallow + deep) / 2.0F;
		(over(middle) ? shallow : deep) = middle;
	}
	// The far face at the turn is where the hands are: out from the chest, and no further than an arm.
	EXPECT_GT(1.85F * deep, 0.1F);
	EXPECT_LT(1.85F * deep, 0.7F);
	// Either side of it the thing is the same thing but for the hands, which change runs of the mesh.
	const FigureCarried under{.halfWidth = 0.3F, .halfDepth = deep + 0.001F, .halfHeight = 0.1F};
	const FigureCarried past{.halfWidth = 0.3F, .halfDepth = shallow - 0.001F, .halfHeight = 0.1F};
	const FigureMesh	handsUnder = carrying(&under, 0.0F, 0.0F, human->settler);
	const FigureMesh	handsOver = carrying(&past, 0.0F, 0.0F, human->settler);
	EXPECT_FALSE(handsUnder.carry->handsOver);
	EXPECT_TRUE(handsOver.carry->handsOver);
	EXPECT_GT(handsUnder.carry->indexCount, handsOver.carry->indexCount);
	// Two people with one load agree unless their arms differ: the same body twice is the same answer.
	EXPECT_EQ(carrying(&under, 0.5F, 90.0F, human->settler).carry->handsOver, handsUnder.carry->handsOver);
}

// Carrying has no loop in the order, walking (carry) and standing (hold), at 24 turns: with the boxes of what is
// carried in the game (a full Wood pile, a Carcass, and the crate under its lowest and its tallest item), in every
// outfit (a pack, a long coat) on the base body, the lean, the heavy, the brawny, and with the Long style's fall of
// hair, and in every mood posture. The walk's phase moves with the turn, so every eighth of the cycle is met at three
// turns, and the cases are bounded: every outfit, body and box without a posture; every posture, outfit and box on
// the base body and with long hair; every posture, body and box in the first outfit.
TEST_F(FigureMeshTest, NoOrderLoopCarryingInAnyOutfit) {
	const std::vector<std::pair<const char*, FigureCarried>> boxes = {
		{"a Wood pile", {.halfWidth = 0.624F, .halfDepth = 0.26F, .halfHeight = 0.12F}},
		{"a Carcass", {.halfWidth = 0.7211F, .halfDepth = 0.25F, .halfHeight = 0.15F}},
		{"a crate under a low item", {.halfWidth = 0.48F, .halfDepth = 0.33F, .halfHeight = 0.1F}},
		{"a crate under a Shelf", {.halfWidth = 0.48F, .halfDepth = 0.33F, .halfHeight = 0.45F}},
	};
	BodyParameters longHaired = human->figure->body.base;
	longHaired.hairStyle = "Long";
	ASSERT_NE(human->figure->hair.style("Long"), nullptr);
	const std::vector<std::pair<const char*, FigureBody>> bodies = {
		{"base", human->body},
		{"long hair", resolveBody(*human->figure, longHaired)},
		{"lean", human->built(0.0F, 0.0F)},
		{"heavy", human->built(1.0F, 0.0F)},
		{"brawny", human->built(0.5F, 1.0F)},
	};
	const auto loops = [&](const FigureCarried& carried, const std::vector<FigureWorn>& worn, const FigureBody& body, const PostureDef* posture, int phases) {
		int count = 0;
		for (int turn = 0; turn < 24; ++turn) {
			const float degrees = static_cast<float>(turn) * 15.0F;
			for (int phase = 0; phase < phases; ++phase) {
				const float cycle = static_cast<float>((turn + 4 * phase) % 8) / 8.0F;
				count += figureOrderLoops(carryingArgs(&carried, cycle, degrees, worn, &body, posture));
			}
			count += figureOrderLoops(carryingArgs(&carried, 0.0F, degrees, worn, &body, posture, "hold"));
		}
		return count;
	};
	ASSERT_GE(human->figure->postures.size(), 5U);
	bool first = true;
	for (const OutfitDef& outfit : human->figure->outfits) {
		const std::vector<FigureWorn> worn = human->wearing(outfit.name);
		for (const auto& [box, carried] : boxes) {
			for (const auto& [name, body] : bodies) {
				EXPECT_EQ(loops(carried, worn, body, nullptr, 2), 0) << outfit.name << ", " << name << ", " << box;
			}
			for (const PostureDef& posture : human->figure->postures) {
				for (size_t body = 0; body < (first ? bodies.size() : 2U); ++body) {
					EXPECT_EQ(loops(carried, worn, bodies[body].second, &posture, 1), 0)
						<< outfit.name << ", " << bodies[body].first << ", " << posture.name << ", " << box;
				}
			}
		}
		first = false;
	}
}

// Garments drawn on slots (garment-slots.md, section 7): no order loop in any pose, one mesh at every level, and at 24
// the jacket over the shirt within the ceiling it was designed to.
TEST_F(FigureMeshTest, DrawnGarmentsAreOneMeshWithinTheirCeiling) {
	HumanFigure				 dressed = loadHumanFigure();
	test_support::TempFolder folder{"figure-mesh"};
	addTestGarments(dressed, folder.path());
	const std::vector<std::vector<const char*>> outfits = {
		{"TuxedoShirt", "Trousers", "Shoes", "TuxedoJacket"},
		{"StripedShirt", "SlotTrousers", "SlotGloves", "SlotBoots"},
		{"SlotDress"},
		{"SlotDress", "OpenCoat"},
		{"SlotDress", "LongCoat"},
		{"SlotSkirt", "LongCoat"},
		{"HeldSkirt", "SlotDress", "OpenCoat"},
	};
	// Three at once: a skirt worn as underwear goes under a dress and a coat.
	GarmentDef held = *dressed.garments.at("SlotSkirt");
	held.wornIn = {ClothingSlot::Underwear};
	dressed.garments["HeldSkirt"] = std::make_shared<const GarmentDef>(held);
	dressed.mains["HeldSkirt"] = dressed.mains.at("SlotSkirt");
	const auto meshOf = [&](const std::vector<FigureWorn>& worn, const char* clip, int turn, uint8_t level) {
		return buildFigureMesh({
			.figure = *dressed.figure,
			.body = dressed.body,
			.outfit = worn,
			.clip = *dressed.figure->clip(clip),
			.phase = static_cast<float>(turn % 8) / 8.0F,
			.turnRadians = static_cast<float>(turn) * std::numbers::pi_v<float> / 12.0F,
			.level = level,
			.view = dressed.view,
		});
	};
	for (const std::vector<const char*>& names : outfits) {
		std::vector<FigureWorn> worn;
		for (const char* name : names) {
			worn.push_back(dressed.worn(name));
		}
		for (const char* clip : {"walk", "work", "sit", "sleep"}) {
			for (int turn = 0; turn < 24; ++turn) {
				EXPECT_EQ(meshOf(worn, clip, turn, 0).orderLoops, 0) << names.front() << ", " << clip << " at " << turn * 15;
			}
		}
		const FigureCarried crate{.halfWidth = 0.48F, .halfDepth = 0.33F, .halfHeight = 0.25F};
		for (const char* clip : {"carry", "hold"}) {
			for (int turn = 0; turn < 24; ++turn) {
				const float phase = static_cast<float>(turn % 8) / 8.0F;
				EXPECT_EQ(figureOrderLoops(carryingArgs(&crate, phase, static_cast<float>(turn) * 15.0F, worn, &dressed.body, nullptr, clip)), 0) << names.front() << ", " << clip << " at " << turn * 15;
			}
		}
		for (size_t level = 0; level < dressed.figure->detailLevels.size(); ++level) {
			const FigureMesh built = meshOf(worn, "sit", 2, static_cast<uint8_t>(level));
			EXPECT_TRUE(built.error.empty()) << built.error;
			EXPECT_LT(built.mesh.vertices.size(), 65535U);
		}
	}
	for (const auto& [outfit, ceiling] : {std::pair{size_t{0}, 2200U}, std::pair{size_t{3}, 2600U}}) {
		std::vector<FigureWorn> worn;
		for (const char* name : outfits[outfit]) {
			worn.push_back(dressed.worn(name));
		}
		for (int turn = 0; turn < 24; ++turn) {
			const FigureMesh built = meshOf(worn, "walk", turn, detailLevelFor(dressed.figure->detailLevels, 24.0F));
			EXPECT_LE(built.mesh.indices.size() / 3, ceiling) << outfits[outfit].back() << " at " << turn * 15;
		}
	}
}

// Three layers from neck to foot, boots, gloves, and a hat, each drawing close under the most it is cut into and all of
// them the costliest kind, are one mesh at the finest level.
TEST_F(FigureMeshTest, TheFinestDrawingsInThreeLayersAreOneMesh) {
	HumanFigure				 dressed = loadHumanFigure();
	test_support::TempFolder folder{"figure-mesh-finest"};
	const auto				 finest = static_cast<uint8_t>(dressed.figure->detailLevels.size() - 1);
	const auto				 uprightBars = [](glm::vec2 size, int count) {
		const float apart = size.x / static_cast<float>(count);
		std::string bars;
		for (int bar = 0; bar < count; ++bar) {
			const float left = (static_cast<float>(bar) + 0.2F) * apart;
			bars += std::format("M{0},0 H{1} V{2} H{0} Z ", left, left + 0.4F * apart, size.y);
		}
		return R"(<path data-color="main" d=")" + bars + R"("/>)";
	};
	// With as many upright bars on each drawing as it is still cut with, 12 on the finest. Each try cuts them all again.
	constexpr int kTooManyBars = 14;
	const auto finestOf = [&](const std::string& name, const std::string& wornIn, const std::string& slots, const std::vector<std::string>& sides) {
		std::map<GarmentSlot, int> bars;
		while (true) {
			TestGarment garment{
				.name = name,
				.main = "#804040",
				.garment = R"(<garment fits="Human" wornIn=")" + wornIn + R"(" materialGroup="cloth"><color name="main"/>)" + slots + "</garment>",
				.drawings = {},
			};
			for (const std::string& side : sides) {
				const GarmentSlot slot = *slotNamed(side.substr(0, side.rfind('-')));
				const glm::vec2	  size = slotSize(slot);
				garment.drawings.push_back({
					side + ".svg",
					std::to_string(static_cast<int>(size.x)) + " " + std::to_string(static_cast<int>(size.y)),
					uprightBars(size, bars.try_emplace(slot, kTooManyBars).first->second),
				});
			}
			std::shared_ptr<const GarmentDef> cut = cutForHim(dressed, *loadTestGarment(folder.path(), garment, dressed.report));
			bool							  whole = true;
			for (const GarmentSlotDef& slot : cut->slots) {
				if (!slot.mirrorOf.has_value() && slot.cuts.empty()) {
					--bars.at(slot.slot);
					whole = false;
				}
			}
			if (whole) {
				for (const auto& [slot, count] : bars) {
					EXPECT_LT(count, kTooManyBars) << slotName(slot) << " may hold more";
				}
				return cut;
			}
		}
	};
	const std::shared_ptr<const GarmentDef> dress = finestOf(
		"Dress", "Tops Bottoms", R"(<slot name="body" loose="0.02"/><slot name="legs" loose="0.02 0.05"/><slot name="left-arm"/><slot name="right-arm" mirror="left-arm"/>)",
		{"body-front", "body-back", "legs-front", "legs-back", "left-arm-front", "left-arm-back"}
	);
	const std::shared_ptr<const GarmentDef> boots = finestOf(
		"Boots", "Footwear", R"(<slot name="left-leg"/><slot name="right-leg" mirror="left-leg"/><slot name="left-foot"/><slot name="right-foot" mirror="left-foot"/>)",
		{"left-leg-front", "left-leg-back", "left-foot-top", "left-foot-sole"}
	);
	const std::shared_ptr<const GarmentDef> gloves =
		finestOf("Gloves", "Hands", R"(<slot name="left-hand"/><slot name="right-hand" mirror="left-hand"/>)", {"left-hand-front", "left-hand-back"});
	const std::shared_ptr<const GarmentDef> hat = finestOf("Hat", "Head", "", {"head-front", "head-back"});
	const auto								wornIn = [](const GarmentDef& garment, ClothingSlot slot) {
		 GarmentDef moved = garment;
		 moved.wornIn = {slot};
		 return moved;
	};
	const GarmentDef under = wornIn(*dress, ClothingSlot::Underwear);
	const GarmentDef coat = wornIn(*dress, ClothingSlot::Outerwear);
	std::vector<FigureWorn> worn;
	for (const GarmentDef* garment : {&under, dress.get(), &coat, boots.get(), gloves.get(), hat.get()}) {
		for (const GarmentSlotDef& slot : garment->slots) {
			if (!slot.mirrorOf.has_value()) {
				EXPECT_GT(cornersOf(slot.cuts[finest]->sides[0]), kMostClothCorners * 4 / 5) << slotName(slot.slot) << " is no longer nearly too fine";
			}
		}
		putOn(worn, wornGarment(*garment, {0.5F, 0.25F, 0.25F, 1.0F}));
	}
	ASSERT_EQ(worn.size(), 6U);
	for (const auto& [weight, muscle] : {std::pair{0.0F, 0.0F}, std::pair{1.0F, 0.0F}, std::pair{1.0F, 1.0F}}) {
		const FigureBody body = dressed.built(weight, muscle);
		for (int turn = 0; turn < 8; ++turn) {
			const FigureMesh built = buildFigureMesh({
				.figure = *dressed.figure,
				.body = body,
				.outfit = worn,
				.clip = *dressed.figure->clip("trudge"),
				.phase = 0.0F,
				.turnRadians = static_cast<float>(turn) * std::numbers::pi_v<float> / 4.0F,
				.level = finest,
				.view = dressed.view,
			});
			ASSERT_TRUE(built.error.empty()) << built.error;
			EXPECT_EQ(built.level, finest) << "weight " << weight << ", muscle " << muscle << ", turn " << turn;
		}
	}
}

// Hanging cloth is painted in two goes: the side turned away behind the legs, the outermost first, and the near side over
// them. A closed skirt seen from above has no inside to paint.
TEST_F(FigureMeshTest, HangingClothIsBehindTheLegsAndOverThem) {
	HumanFigure				 dressed = loadHumanFigure();
	test_support::TempFolder folder{"figure-mesh-hanging"};
	addTestGarments(dressed, folder.path());
	const auto wearing = [&](std::initializer_list<const char*> names) {
		std::vector<FigureWorn> worn;
		for (const char* name : names) {
			worn.push_back(dressed.worn(name));
		}
		return worn;
	};
	const auto meshOf = [&](const std::vector<FigureWorn>& worn, const char* clip, float turnRadians, float density = 24.0F) {
		return buildFigureMesh({
			.figure = *dressed.figure,
			.body = dressed.body,
			.outfit = worn,
			.clip = *dressed.figure->clip(clip),
			.phase = 0.0F,
			.turnRadians = turnRadians,
			.level = detailLevelFor(dressed.figure->detailLevels, density),
			.view = dressed.view,
		});
	};
	/// A test garment with some of its drawings' text replaced.
	const auto redrawn = [&](const std::string& garment, const std::string& name, std::string_view from, std::string_view to) {
		const std::vector<TestGarment> all = testGarments();
		TestGarment					   changed = *std::ranges::find(all, garment, &TestGarment::name);
		changed.name = name;
		for (TestDrawing& drawing : changed.drawings) {
			if (const size_t at = drawing.shapes.find(from); at != std::string::npos) {
				drawing.shapes.replace(at, from.size(), to);
			}
		}
		dressed.garments[name] = cutForHim(dressed, *loadTestGarment(folder.path(), changed, dressed.report));
		dressed.mains[name] = dressed.mains.at(garment);
	};
	redrawn("SlotSkirt", "KneeSkirt", "V145", "V165");
	redrawn("SlotDress", "SlitDress", "M0,0 H200 V300 H0 Z", "M0,0 H200 V300 H110 V100 H90 V300 H0 Z");
	redrawn("OpenCoat", "OnePathCoat", R"(L0,240 Z"/><path d="M200,0)", "L0,240 Z M200,0");
	const float shade = dressed.figure->shade;
	/// The first and the last triangle in a colour; none in it is {the count, 0}.
	const auto runOf = [](const FigureMesh& built, cedar::Color color) {
		std::pair<size_t, size_t> run{built.mesh.indices.size(), 0};
		for (size_t corner = 0; corner < built.mesh.indices.size(); corner += 3) {
			const cedar::Color painted = built.mesh.colors[built.mesh.indices[corner]];
			if (std::abs(painted.r - color.r) + std::abs(painted.g - color.g) + std::abs(painted.b - color.b) < 1.0e-3F) {
				run = {std::min(run.first, corner), corner};
			}
		}
		return run;
	};

	const std::vector<FigureWorn> tails = wearing({"SlotTrousers", "TuxedoJacket"});
	const cedar::Color			  jacket = tails[1].colors[0];
	const cedar::Color			  trousers = tails[0].colors[0];
	for (const float turn : {0.0F, 0.8F}) {
		const FigureMesh built = meshOf(tails, "walk", turn);
		const auto [first, last] = runOf(built, shaded(jacket, shade * shade));
		ASSERT_LT(first, built.mesh.indices.size()) << "no far side at " << turn;
		EXPECT_LT(last, runOf(built, trousers).first) << "and it is behind the legs";
	}
	// The near side is over the legs. Halfway down the shins, which the trunk is nowhere near in this view.
	const auto overTheShins = [&](const std::vector<FigureWorn>& worn, const FigureWorn& hanging, float turn) {
		const ClipDef&	 stand = *dressed.figure->clip("stand");
		const FigurePose pose = poseFigure(*dressed.figure, dressed.body, stand, evaluateClip(*dressed.figure, stand, 0.0F, dressed.body.girth), {}, turn);
		const auto		 top = topColorAt(
			  meshOf(worn, "stand", turn),
			  projectToView(glm::mix(pose.joints[limbJoint(0, kLeftSide, 1)], pose.joints[limbJoint(0, kLeftSide, 2)], 0.5F), gameProjection(dressed.view))
		  );
		return top.has_value() && std::ranges::any_of(hanging.colors, [&](cedar::Color color) {
				   return std::ranges::any_of(std::array{color, shaded(color, shade)}, [&](cedar::Color tone) {
					   return std::abs(top->r - tone.r) + std::abs(top->g - tone.g) + std::abs(top->b - tone.b) < 1.0e-3F;
				   });
			   });
	};
	const float					  back = std::numbers::pi_v<float>;
	const std::vector<FigureWorn> dress = wearing({"SlotDress"});
	EXPECT_TRUE(overTheShins(dress, dress[0], 0.0F));
	EXPECT_TRUE(overTheShins(dress, dress[0], back));
	EXPECT_TRUE(overTheShins(tails, tails[1], back));
	EXPECT_FALSE(overTheShins(tails, tails[1], 0.0F)) << "a tailcoat is open at the front";

	// A skirt past both knees hides the thighs; a shorter one doesn't, and an open one doesn't.
	const auto trousersAboveTheKnee = [&](const char* outer) {
		const std::vector<FigureWorn> worn = wearing({"SlotTrousers", outer});
		const FigureMesh			  built = meshOf(worn, "stand", back);
		const ClipDef&				  stand = *dressed.figure->clip("stand");
		const FigurePose			  pose = poseFigure(*dressed.figure, dressed.body, stand, evaluateClip(*dressed.figure, stand, 0.0F, dressed.body.girth), {}, back);
		const auto					  project = [&](glm::vec3 point) { return projectToView(point, gameProjection(dressed.view)); };
		const glm::vec2				  thigh = project(glm::mix(pose.joints[limbJoint(0, kLeftSide, 0)], pose.joints[limbJoint(0, kLeftSide, 1)], 0.6F));
		size_t						  count = 0;
		for (size_t corner = 0; corner < built.mesh.indices.size(); corner += 3) {
			const cedar::Color painted = built.mesh.colors[built.mesh.indices[corner]];
			const cedar::Vec2  vertex = built.mesh.vertices[built.mesh.indices[corner]];
			const bool		   trouser = std::ranges::any_of(std::array{worn[0].colors[0], shaded(worn[0].colors[0], shade)}, [&](cedar::Color tone) {
				return std::abs(painted.r - tone.r) + std::abs(painted.g - tone.g) + std::abs(painted.b - tone.b) < 1.0e-3F;
			});
			count += trouser && glm::distance(glm::vec2{vertex.x, vertex.y}, thigh) < 0.05F ? 1 : 0;
		}
		return count;
	};
	EXPECT_EQ(trousersAboveTheKnee("SlotDress"), 0U);
	EXPECT_GT(trousersAboveTheKnee("SlotSkirt"), 4U);
	EXPECT_GT(trousersAboveTheKnee("OpenCoat"), 4U);

	// An open coat's edge runs on from the hips over the thighs, whose cloth and seat stay in its opening.
	{
		const std::vector<FigureWorn> open = wearing({"SlotTrousers", "OpenCoat"});
		for (const char* clip : {"stand", "sleep"}) {
			const FigureMesh built = meshOf(open, clip, 0.0F);
			const ClipDef&	 lying = *dressed.figure->clip(clip);
			const FigurePose pose = poseFigure(*dressed.figure, dressed.body, lying, evaluateClip(*dressed.figure, lying, 0.0F, dressed.body.girth), {}, 0.0F);
			const auto		 project = [&](glm::vec3 point) { return projectToView(point, gameProjection(dressed.view)); };
			const glm::vec2	 hips = project(pose.joints[kRootJoint]);
			const glm::vec2	 knees = project((pose.joints[limbJoint(0, kLeftSide, 1)] + pose.joints[limbJoint(0, kRightSide, 1)]) / 2.0F);
			float			 before = 0.0F;
			for (int step = -3; step <= 8; ++step) {
				const float y = std::lerp(hips.y, knees.y, static_cast<float>(step) / 16.0F);
				float		reach = 0.0F;
				for (; reach < 0.25F; reach += 0.004F) {
					const std::optional<cedar::Color> top = topColorAt(built, {hips.x + reach + 0.0007F, y + 0.0003F});
					const auto						  is = [&](cedar::Color tone) { return top.has_value() && std::abs(top->r - tone.r) + std::abs(top->g - tone.g) + std::abs(top->b - tone.b) < 1.0e-3F; };
					if (is(open[1].colors[0]) || is(shaded(open[1].colors[0], shade))) {
						break;
					}
				}
				EXPECT_GT(reach, 0.0F) << clip << ", the opening is there";
				EXPECT_LT(reach, 0.25F) << clip << ", the coat is found";
				if (step > -3) {
					EXPECT_NEAR(reach, before, 0.021F) << clip << ", " << step << " sixteenths down the thigh";
				}
				before = reach;
			}
		}
	}

	// No outline is painted over what shows past the cloth: in an opening, whether its sides are two paths or one, in a
	// slit, or in the hollow of a hem.
	struct Opening {
		const char* garment;
		float		turn;
		float		density;
		float		along;	///< down the thighs
		float		from;	///< across them, 0 at one and 1 at the other
		float		to;
	};
	for (const Opening& opening : std::initializer_list<Opening>{
			 {"OpenCoat", back, 24.0F, 0.8F, 0.0F, 0.45F},
			 {"OpenCoat", back, 24.0F, 0.8F, 0.55F, 1.0F},
			 {"OnePathCoat", back, 24.0F, 0.8F, 0.0F, 0.45F},
			 {"OnePathCoat", back, 24.0F, 0.8F, 0.55F, 1.0F},
			 {"SlitDress", 0.0F, 96.0F, 0.5F, 0.3F, 0.7F},
			 {"KneeSkirt", 0.0F, 24.0F, 0.65F, 0.0F, 0.3F},
			 {"KneeSkirt", back / 4.0F, 24.0F, 0.8F, 0.0F, 0.2F},
			 {"KneeSkirt", 0.0F, 96.0F, 0.65F, 0.0F, 0.3F},
		 }) {
		const std::vector<FigureWorn> worn = wearing({"SlotTrousers", opening.garment});
		const FigureMesh			  built = meshOf(worn, "sleep", opening.turn, opening.density);
		const ClipDef&				  lying = *dressed.figure->clip("sleep");
		const FigurePose pose = poseFigure(*dressed.figure, dressed.body, lying, evaluateClip(*dressed.figure, lying, 0.0F, dressed.body.girth), {}, opening.turn);
		const auto		 thigh = [&](size_t side) { return glm::mix(pose.joints[limbJoint(0, side, 0)], pose.joints[limbJoint(0, side, 1)], opening.along); };
		int				 seen = 0;
		for (int step = 0; step <= 30; ++step) {
			const float across = std::lerp(opening.from, opening.to, static_cast<float>(step) / 30.0F) + 0.0007F;
			const auto	top = topColorAt(built, projectToView(glm::mix(thigh(kLeftSide), thigh(kRightSide), across), gameProjection(dressed.view)));
			seen += top.has_value() && std::ranges::any_of(std::array{worn[0].colors[0], shaded(worn[0].colors[0], shade)}, [&](cedar::Color tone) {
				return std::abs(top->r - tone.r) + std::abs(top->g - tone.g) + std::abs(top->b - tone.b) < 1.0e-3F;
			}) ? 1 : 0;
		}
		EXPECT_GT(seen, 1) << opening.garment << " at " << opening.turn << " and " << opening.density << ", " << opening.from << " to " << opening.to;
	}

	// A skirt is lit as it lies. At a sleeper's hip it is drawn in to the trunk and out of the light, which the wider loft it
	// hangs on is in.
	{
		const std::vector<FigureWorn> worn = wearing({"SlotSkirt"});
		const FigureBody			  big = dressed.built(1.0F, 1.0F);
		const ClipDef&				  lying = *dressed.figure->clip("sleep");
		const FigureMesh			  built = buildFigureMesh({
			.figure = *dressed.figure,
			.body = big,
			.outfit = worn,
			.clip = lying,
			.level = detailLevelFor(dressed.figure->detailLevels, 24.0F),
			.view = dressed.view,
		});
		const FigurePose  pose = poseFigure(*dressed.figure, big, lying, evaluateClip(*dressed.figure, lying, 0.0F, big.girth), {}, 0.0F);
		const glm::vec2	  hips = projectToView(pose.joints[kRootJoint], gameProjection(dressed.view));
		const cedar::Color unlit = shaded(worn[0].colors[0], shade);
		// View metres from the hips to the strip of skirt that only the wider loft has in the light.
		constexpr glm::vec2 kDrawnIn{0.1207F, -0.0297F};
		for (const glm::vec2 beside : {glm::vec2{0.0F, 0.0F}, glm::vec2{0.01F, 0.0F}, glm::vec2{-0.01F, 0.0F}, glm::vec2{0.0F, 0.01F}, glm::vec2{0.0F, -0.01F}}) {
			const std::optional<cedar::Color> top = topColorAt(built, hips + kDrawnIn + beside);
			ASSERT_TRUE(top.has_value());
			EXPECT_NEAR(top->g, unlit.g, 1.0e-3F) << beside.x << ", " << beside.y;
		}
	}

	// A coat's body and its skirt are lit as one: down its back the light ends once, and no shaded band lies where one ends on
	// the other.
	{
		const std::vector<FigureWorn> worn = wearing({"LongCoat"});
		const ClipDef&				  stand = *dressed.figure->clip("stand");
		const auto					  isTone = [](cedar::Color painted, cedar::Color tone) { return std::abs(painted.r - tone.r) + std::abs(painted.g - tone.g) + std::abs(painted.b - tone.b) < 1.0e-3F; };
		for (const float turn : {0.75F * back, back, 1.25F * back}) {
			const FigureMesh built = meshOf(worn, "stand", turn, 96.0F);
			const FigurePose pose = poseFigure(*dressed.figure, dressed.body, stand, evaluateClip(*dressed.figure, stand, 0.0F, dressed.body.girth), {}, turn);
			const auto		 project = [&](glm::vec3 point) { return projectToView(point, gameProjection(dressed.view)); };
			const glm::vec2	 chest = project(glm::mix(pose.joints[kRootJoint], pose.joints[kSpineTopJoint], 0.5F));
			const glm::vec2	 feet = project((pose.joints[limbJoint(0, kLeftSide, 2)] + pose.joints[limbJoint(0, kRightSide, 2)]) / 2.0F);
			for (int column = -3; column <= 3; ++column) {
				int	 relit = 0;
				bool wasLit = true;
				for (int step = 0; step <= 60; ++step) {
					const std::optional<cedar::Color> top =
						topColorAt(built, glm::mix(chest, feet, static_cast<float>(step) / 60.0F) + glm::vec2{static_cast<float>(column) * 0.02F + 0.0007F, 0.0003F});
					if (!top.has_value() || !(isTone(*top, worn[0].colors[0]) || isTone(*top, shaded(worn[0].colors[0], shade)))) {
						continue;
					}
					const bool isLit = isTone(*top, worn[0].colors[0]);
					relit += !wasLit && isLit ? 1 : 0;
					wasLit = isLit;
				}
				EXPECT_EQ(relit, 0) << "turned " << turn << ", " << column << " columns from the middle";
			}
		}
	}

	// A coat that falls from a sitter's knees is over his feet, though the skirt under it ends above them.
	const std::vector<FigureWorn> skirted = wearing({"SlotSkirt", "SlotBoots", "LongCoat"});
	const FigureMesh			  sitting = meshOf(skirted, "sit", 0.0F);
	EXPECT_LT(runOf(sitting, skirted[1].colors[0]).second, runOf(sitting, skirted[2].colors[0]).first);

	// Lying with their feet to the viewer, he sees up both: the coat's inside, then the dress's, then the legs.
	const std::vector<FigureWorn> both = wearing({"SlotDress", "OpenCoat"});
	const cedar::Color			  dressInside = shaded(both[0].colors[0], shade * shade);
	const cedar::Color			  coatInside = shaded(both[1].colors[0], shade * shade);
	const FigureMesh			  asleep = meshOf(both, "sleep", 0.0F);
	ASSERT_LT(runOf(asleep, coatInside).first, asleep.mesh.indices.size());
	ASSERT_LT(runOf(asleep, dressInside).first, asleep.mesh.indices.size());
	EXPECT_LT(runOf(asleep, coatInside).second, runOf(asleep, dressInside).first);
	EXPECT_LT(runOf(asleep, dressInside).second, runOf(asleep, both[0].colors[0]).first);
	const FigureMesh walking = meshOf(both, "walk", 0.0F);
	EXPECT_EQ(runOf(walking, dressInside).first, walking.mesh.indices.size()) << "the dress is closed";
	EXPECT_LT(runOf(walking, coatInside).first, walking.mesh.indices.size()) << "and the coat is open";
}

// Cloth is painted in its own colour and its shaded tone, and over the arm at a bent elbow from every side it is seen.
TEST_F(FigureMeshTest, DrawnClothIsPaintedInTwoTonesOverABentElbow) {
	HumanFigure				 dressed = loadHumanFigure();
	test_support::TempFolder folder{"figure-mesh-paint"};
	addTestGarments(dressed, folder.path());
	std::vector<FigureWorn> worn;
	for (const char* name : {"StripedShirt", "SlotTrousers"}) {
		worn.push_back(dressed.worn(name));
	}
	const cedar::Color main = worn.front().colors[0];
	const cedar::Color stripe = worn.front().colors[1];
	const float		   shade = dressed.figure->shade;
	const auto		   same = [](cedar::Color first, cedar::Color second) {
		return std::abs(first.r - second.r) + std::abs(first.g - second.g) + std::abs(first.b - second.b) < 1.0e-3F;
	};
	const ClipDef& work = *dressed.figure->clip("work");
	int			   seen = 0;
	for (int turn = 0; turn < 24; ++turn) {
		const float turnRadians = static_cast<float>(turn) * std::numbers::pi_v<float> / 12.0F;
		for (const float density : {8.0F, 48.0F}) {
			const FigureMesh built = buildFigureMesh({
				.figure = *dressed.figure,
				.body = dressed.body,
				.outfit = worn,
				.clip = work,
				.phase = 0.5F,
				.turnRadians = turnRadians,
				.level = detailLevelFor(dressed.figure->detailLevels, density),
				.view = dressed.view,
			});
			const std::vector<cedar::Color>& colors = built.mesh.colors;
			EXPECT_TRUE(std::ranges::any_of(colors, [&](cedar::Color color) { return same(color, stripe); })) << turn * 15 << " at " << density;
			// Below 24 a figure is one tone.
			EXPECT_EQ(std::ranges::any_of(colors, [&](cedar::Color color) { return same(color, shaded(stripe, shade)); }), density >= 24.0F) << turn * 15 << " at " << density;

			const FigurePose pose = poseFigure(*dressed.figure, dressed.body, work, evaluateClip(*dressed.figure, work, 0.5F, dressed.body.girth), {}, turnRadians);
			const glm::vec3	 elbow = pose.joints[limbJoint(1, kRightSide, 1)];
			const glm::vec3	 shoulder = pose.joints[limbJoint(1, kRightSide, 0)];
			const glm::vec3	 wrist = pose.joints[limbJoint(1, kRightSide, 2)];
			EXPECT_LT(glm::dot(glm::normalize(elbow - shoulder), glm::normalize(wrist - elbow)), 0.95F) << "it is bent";
			// Only with that arm on the near side of him.
			if (glm::dot(pose.across, viewRay(gameProjection(dressed.view))) > -0.3F) {
				continue;
			}
			++seen;
			const std::optional<cedar::Color> top = topColorAt(built, projectToView(elbow, gameProjection(dressed.view)));
			ASSERT_TRUE(top.has_value());
			EXPECT_TRUE(same(*top, main) || same(*top, stripe) || same(*top, shaded(main, shade)) || same(*top, shaded(stripe, shade)))
				<< turn * 15 << " at " << density << ": " << top->r << ", " << top->g << ", " << top->b;
		}
	}
	EXPECT_GT(seen, 8);
}
