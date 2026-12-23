// A figure seated in an item, cut into slices among its depth strips: the shipped human on the shipped Wooden Chair.

#include "assets/figure/FigureSlices.h"

#include "assets/AssetRegistry.h"
#include "assets/AssetRegistry.test.h"
#include "assets/DetailLevels.h"
#include "assets/PointTurn.h"
#include "assets/TurnQuanta.h"
#include "assets/figure/Figure.test.h"
#include "assets/figure/FigureMesh.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <vector>

using namespace assets;

namespace {

	class FigureSlicesTest : public ::testing::Test {
	  protected:
		static void SetUpTestSuite() { human = new HumanFigure(loadHumanFigure()); }
		static void TearDownTestSuite() {
			delete human;
			human = nullptr;
		}
		void SetUp() override {
			ASSERT_NE(human->figure, nullptr);
			AssetRegistry& registry = AssetRegistry::Get();
			registry.clearDefinitions();
			ASSERT_TRUE(loadShipped(registry, "furniture/Chair"));
			chair = registry.getDefinition("Chair");
			ASSERT_NE(chair, nullptr);
			ASSERT_NE(chair->parts, nullptr);
			ASSERT_TRUE(chair->usePose.has_value() && chair->usePose->point.has_value() && chair->usePose->restTopMeters.has_value());
		}
		void TearDown() override { AssetRegistry::Get().clearDefinitions(); }

		struct Seated {
			StripLayout layout;
			FigureMesh	mesh;
		};

		/// The base body in `outfit`, seated in the chair at `turnDegrees`.
		[[nodiscard]] Seated seated(double turnDegrees, const char* outfit = "Settler", float density = 48.0F) const {
			const uint32_t				  quanta = turnQuantaFromDegrees(turnDegrees);
			const float					  turn = turnRadiansFromQuanta(quanta);
			Seated						  result{.layout = stripLayout(*chair, quanta, human->view)};
			const FigureSeat			  seat = figureSeat(*chair->parts, result.layout, turn, -turnedPoint(*chair->usePose->point, turn));
			const std::vector<FigureWorn> worn = human->wearing(outfit);
			result.mesh = buildFigureMesh({
				.figure = *human->figure,
				.body = human->body,
				.outfit = worn,
				.clip = *human->figure->clip("sit"),
				.turnRadians = turn,
				.pins = {.restTop = *chair->usePose->restTopMeters},
				.seat = &seat,
				.level = detailLevelFor(human->figure->detailLevels, density),
				.outlineHulls = true,
				.view = human->view,
			});
			return result;
		}

		/// The strip of a layout that draws the part `name` in the column through his middle: the first of them, or
		/// the last.
		[[nodiscard]] std::optional<uint32_t> stripOf(const StripLayout& layout, const std::string& name, bool last = false) const {
			std::optional<uint32_t> found;
			for (uint32_t strip = 0; strip < layout.strips.size(); ++strip) {
				for (const StripPiece& piece : layout.strips[strip].pieces) {
					if (chair->parts->parts[chair->parts->placements[piece.placement].part].name == name && piece.minX <= 0.0F && piece.maxX >= 0.0F &&
						(last || !found.has_value())) {
						found = strip;
					}
				}
			}
			return found;
		}

		/// The slices that paint over `point`, in the mesh's metres.
		[[nodiscard]] static std::vector<FigureSlice> slicesOver(const FigureMesh& built, glm::vec2 point) {
			std::vector<FigureSlice> over;
			for (const FigureSlice& slice : built.slices) {
				for (size_t triangle = slice.firstIndex; triangle + 2 < slice.firstIndex + slice.indexCount; triangle += 3) {
					const auto corner = [&](size_t which) {
						const cedar::Vec2 vertex = built.mesh.vertices[built.mesh.indices[triangle + which]];
						return glm::vec2{vertex.x, vertex.y};
					};
					const auto side = [&](glm::vec2 from, glm::vec2 to) {
						return (to.x - from.x) * (point.y - from.y) - (to.y - from.y) * (point.x - from.x);
					};
					const float first = side(corner(0), corner(1));
					const float second = side(corner(1), corner(2));
					const float third = side(corner(2), corner(0));
					if ((first >= 0.0F && second >= 0.0F && third >= 0.0F) || (first <= 0.0F && second <= 0.0F && third <= 0.0F)) {
						over.push_back(slice);
						break;
					}
				}
			}
			return over;
		}

		/// The middle of his chest on the screen: his origin is under his root, which is a thigh's thickness over the seat.
		[[nodiscard]] glm::vec2 chest() const {
			return {0.0F, -human->view.heightRatio * (*chair->usePose->restTopMeters + 0.35F)};
		}

		/// The body at a corner of the ranges: bit 0 its height, 1 its legs, 2 its girth and muscle, 3 its hips.
		[[nodiscard]] static FigureBody bodyAt(int corner) {
			const BodyRanges& ranges = human->figure->body.ranges;
			const auto		  end = [&](int bit, const BodyRange& range) { return (corner >> bit & 1) != 0 ? ranges.most(range) : ranges.least(range); };
			BodyParameters	  parameters = human->figure->body.base;
			parameters.height = end(0, ranges.height);
			parameters.legs = end(1, ranges.legs);
			parameters.girth = end(2, ranges.girth);
			parameters.muscle = end(2, ranges.muscle);
			parameters.hips = end(3, ranges.hips);
			return resolveBody(*human->figure, parameters);
		}

		/// The most vertices the sitter at a body corner in `outfit` has at `level` over the chair's turns `turns`,
		/// in degrees. Every build succeeds.
		[[nodiscard]] size_t mostVertices(int corner, const std::string& outfit, uint8_t level, std::span<const int> turns) const {
			const FigureBody			  body = bodyAt(corner);
			const std::vector<FigureWorn> worn = human->wearing(outfit);
			size_t						  most = 0;
			for (const int degrees : turns) {
				const uint32_t	  quanta = turnQuantaFromDegrees(degrees);
				const float		  turn = turnRadiansFromQuanta(quanta);
				const StripLayout layout = stripLayout(*chair, quanta, human->view);
				const FigureSeat  seat = figureSeat(*chair->parts, layout, turn, -turnedPoint(*chair->usePose->point, turn));
				const FigureMesh  built = buildFigureMesh({
					 .figure = *human->figure,
					 .body = body,
					 .outfit = worn,
					 .clip = *human->figure->clip("sit"),
					 .turnRadians = turn,
					 .pins = {.restTop = *chair->usePose->restTopMeters},
					 .seat = &seat,
					 .level = level,
					 .view = human->view,
				 });
				EXPECT_TRUE(built.error.empty()) << outfit << " corner " << corner << " at " << degrees << ": " << built.error;
				most = std::max(most, built.mesh.vertices.size());
			}
			return most;
		}

		static HumanFigure*	   human;
		const AssetDefinition* chair = nullptr;
	};

	HumanFigure* FigureSlicesTest::human = nullptr;

} // namespace

// Square on, the chair's seat and its back are separate strips, which is what lets a sitter be between them: the
// back stands further from the seat than an outline is wide at any detail level.
TEST_F(FigureSlicesTest, TheChairsSeatAndBackAreSeparateStripsSquareOn) {
	for (int step = 0; step < 4; ++step) {
		const StripLayout layout = stripLayout(*chair, turnQuantaFromDegrees(step * 90.0), human->view);
		ASSERT_GE(layout.strips.size(), 2U) << step * 90;
		for (const ItemStrip& strip : layout.strips) {
			bool hasRail = false;
			bool hasSeat = false;
			for (const StripPiece& piece : strip.pieces) {
				const std::string& name = chair->parts->parts[chair->parts->placements[piece.placement].part].name;
				hasRail = hasRail || name == "rail" || name == "post";
				hasSeat = hasSeat || name == "seat" || name == "leg";
			}
			EXPECT_FALSE(hasRail && hasSeat) << "one strip holds the back and the seat at " << step * 90;
		}
	}
}

TEST_F(FigureSlicesTest, ASeatedFigureAtTwentyFourTurnsIsSlicesInStripOrder) {
	for (int step = 0; step < 24; ++step) {
		const Seated built = seated(step * 15.0);
		ASSERT_TRUE(built.mesh.error.empty()) << built.mesh.error;
		ASSERT_FALSE(built.mesh.slices.empty()) << step * 15;
		uint32_t nextIndex = 0;
		uint32_t firstVertex = 0;
		uint32_t nextVertex = 0;
		for (size_t slice = 0; slice < built.mesh.slices.size(); ++slice) {
			const FigureSlice& mine = built.mesh.slices[slice];
			if (slice > 0) {
				const FigureSlice& last = built.mesh.slices[slice - 1];
				EXPECT_FALSE(mine.before);
				EXPECT_TRUE(last.notAfter(mine) && !last.sameKey(mine)) << "slice " << slice << " at " << step * 15;
				EXPECT_FALSE(last.afterItem);
			}
			EXPECT_EQ(mine.anchorLocalY, built.layout.strips[mine.layoutStrip].anchorLocalY);
			EXPECT_LT(mine.layoutStrip, built.layout.strips.size());
			EXPECT_FALSE(built.layout.strips[mine.layoutStrip].flat);
			// Each slice is its own run of the mesh, so a record draws it alone.
			EXPECT_EQ(mine.firstIndex, nextIndex);
			EXPECT_GT(mine.indexCount, 0U);
			// And names vertices no other slice does.
			for (uint32_t index = mine.firstIndex; index < mine.firstIndex + mine.indexCount; ++index) {
				ASSERT_GE(built.mesh.mesh.indices[index], firstVertex);
				nextVertex = std::max<uint32_t>(nextVertex, built.mesh.mesh.indices[index] + 1U);
			}
			firstVertex = nextVertex;
			nextIndex += mine.indexCount;
		}
		EXPECT_EQ(nextIndex, built.mesh.mesh.indices.size());
		EXPECT_EQ(nextVertex, built.mesh.mesh.vertices.size());
		ASSERT_EQ(built.mesh.hullSlices.size(), built.mesh.outlineHulls.size());
		for (const uint32_t slice : built.mesh.hullSlices) {
			EXPECT_LT(slice, built.mesh.slices.size());
		}
	}
}

// Cut among the strips, no sitter has more vertices than one mesh's indices reach. A sweep of every body corner in
// every outfit at twelve turns, and of the worst of those at every degree and every level, found the most, 34,982, on
// a tall heavy body in the Jacket with the chair at 226 degrees. The heavy corners and the full outfits are here at
// that turn.
TEST_F(FigureSlicesTest, TheHeaviestSitterIsWellInsideOneMeshsVertices) {
	const uint8_t		   finest = static_cast<uint8_t>(human->figure->detailLevels.size() - 1);
	const std::vector<int> turns = {226, 224, 0};
	for (const int corner : {5, 12, 13, 15}) {
		for (const char* outfit : {"Jacket", "Coat", "Guard"}) {
			EXPECT_LT(mostVertices(corner, outfit, finest, turns), 45'000U) << outfit << " corner " << corner;
		}
	}
}

// Facing away, the chair's back is between him and the viewer: his trunk is drawn before the rail's strip. Facing
// the viewer it is behind him, and his trunk after it. Whichever, he is over the seat he sits on.
TEST_F(FigureSlicesTest, HisTrunkIsBeforeTheBackRailFacingAwayAndAfterItFacingTheViewer) {
	for (const char* outfit : {"Settler", "Coat", "Guard", "Traveller"}) {
		for (const double turn : {150.0, 180.0, 210.0}) {
			const Seated   away = seated(turn, outfit);
			const uint32_t rail = *stripOf(away.layout, "rail", true);
			const auto	   over = slicesOver(away.mesh, chest());
			ASSERT_FALSE(over.empty()) << outfit << " at " << turn;
			for (const FigureSlice& slice : over) {
				EXPECT_TRUE(slice.layoutStrip < rail || slice.before) << outfit << " at " << turn;
			}
		}
		for (const double turn : {0.0, 30.0, 330.0}) {
			const Seated   toward = seated(turn, outfit);
			const uint32_t rail = *stripOf(toward.layout, "rail");
			const auto	   over = slicesOver(toward.mesh, chest());
			ASSERT_FALSE(over.empty()) << outfit << " at " << turn;
			for (const FigureSlice& slice : over) {
				EXPECT_TRUE(slice.layoutStrip >= rail && !slice.before) << outfit << " at " << turn;
			}
		}
	}
	// His hips, at any turn, are after the seat's strip in their columns.
	for (int step = 0; step < 24; ++step) {
		const Seated	built = seated(step * 15.0);
		const glm::vec2 hips{0.0F, -human->view.heightRatio * (*chair->usePose->restTopMeters + 0.1F)};
		const auto		over = slicesOver(built.mesh, hips);
		ASSERT_FALSE(over.empty()) << step * 15;
		EXPECT_TRUE(!over.back().before && over.back().layoutStrip >= *stripOf(built.layout, "seat")) << step * 15;
	}
}

// The outline's lines are shared out among the slices and none is lost: together they are as long as the rings.
TEST_F(FigureSlicesTest, TheOutlineIsCutAmongTheSlices) {
	const std::vector<std::vector<glm::vec2>> rings = {{{-0.2F, -0.6F}, {0.2F, -0.6F}, {0.2F, 0.1F}, {-0.2F, 0.1F}}};
	// Two hulls side by side, cut at x = 0, in two slices.
	const std::vector<std::vector<glm::vec2>> hulls = {
		{{-0.2F, -0.6F}, {0.0F, -0.6F}, {0.0F, 0.1F}, {-0.2F, 0.1F}},
		{{0.0F, -0.6F}, {0.2F, -0.6F}, {0.2F, 0.1F}, {0.0F, 0.1F}},
	};
	const std::vector<uint32_t> hullSlices = {0, 1};
	const auto					lines = sliceOutline(rings, hulls, hullSlices, 2);
	ASSERT_EQ(lines.size(), 2U);
	const auto length = [](const std::vector<std::vector<glm::vec2>>& of) {
		float total = 0.0F;
		for (const std::vector<glm::vec2>& line : of) {
			for (size_t point = 0; point + 1 < line.size(); ++point) {
				total += glm::distance(line[point], line[point + 1]);
			}
		}
		return total;
	};
	EXPECT_EQ(lines[0].size(), 1U) << "one open line round the left half";
	EXPECT_EQ(lines[1].size(), 1U);
	EXPECT_NEAR(length(lines[0]), 1.1F, 1.0e-4F);
	EXPECT_NEAR(length(lines[1]), 1.1F, 1.0e-4F);
	for (const glm::vec2 point : lines[0].front()) {
		EXPECT_LE(point.x, 1.0e-5F);
	}
}

namespace {

	/// A seat of one strip in every column, its part standing at the origin.
	FigureSeat oneStripSeat() {
		return {.strips = {{.layoutStrip = 0,
							.anchorLocalY = 0.0F,
							.minX = -std::numeric_limits<float>::infinity(),
							.maxX = std::numeric_limits<float>::infinity(),
							.proxies = {{.point = {0.0F, 0.0F, 0.2F}, .radius = 0.1F}}}}};
	}

} // namespace

// A piece that paints nowhere (a hull with no points, a triangle with no numbers) holds nothing under it: what is
// painted after it keeps its own place.
TEST(FigureSlices, APieceThatPaintsNowhereRaisesNothing) {
	TriangleWork work;
	const float	 none = std::numeric_limits<float>::quiet_NaN();
	for (const glm::vec2 corner : {glm::vec2{none, none}, glm::vec2{none, none}, glm::vec2{none, none}}) {
		work.indices.push_back(work.add(corner, cedar::Color::white()));
	}
	for (const glm::vec2 corner : {glm::vec2{0.0F, -0.1F}, glm::vec2{0.1F, -0.1F}, glm::vec2{0.0F, -0.2F}}) {
		work.indices.push_back(work.add(corner, cedar::Color::white()));
	}
	const std::vector<std::vector<glm::vec2>> hulls = {{}};
	const std::vector<SlicePiece>			  pieces = {
		{.proxies = {{.point = {0.0F, 0.1F, 0.2F}, .radius = 0.1F}}, .firstIndex = 0, .indexCount = 3, .firstHull = 0, .hullCount = 1},
		{.proxies = {{.point = {0.0F, -0.1F, 0.2F}, .radius = 0.1F}}, .firstIndex = 3, .indexCount = 3},
	};
	const SlicedFigure sliced = sliceFigure(work, hulls, pieces, oneStripSeat(), gameProjection(loadHumanFigure().view));
	ASSERT_EQ(sliced.slices.size(), 1U);
	EXPECT_TRUE(sliced.slices.front().before) << "the piece behind the strip is drawn before it";
	EXPECT_EQ(sliced.slices.front().indexCount, 3U);
}

// The side of a cut painted later runs a little past the column, over the other side's edge and that of an item's strip
// painted between them, which are each rounded their own way.
TEST(FigureSlices, TheSideOfACutPaintedLaterOverlapsTheOther) {
	const float column = 0.0137F;
	FigureSeat	seat = oneStripSeat();
	seat.strips.front().minX = column;
	TriangleWork work;
	for (int triangle = 0; triangle < 40; ++triangle) {
		const float away = 0.0031F * static_cast<float>(triangle + 1);
		for (const glm::vec2 corner : {glm::vec2{-away, -0.1F}, glm::vec2{0.3F - away, -0.1F - away}, glm::vec2{0.2F, -0.4F}}) {
			work.indices.push_back(work.add(corner, cedar::Color::white()));
		}
	}
	const std::vector<SlicePiece> pieces = {{.proxies = {{.point = {0.0F, -0.1F, 0.2F}, .radius = 0.1F}}, .firstIndex = 0, .indexCount = work.indices.size()}};
	const SlicedFigure			  sliced = sliceFigure(work, {}, pieces, seat, gameProjection(loadHumanFigure().view));
	ASSERT_EQ(sliced.slices.size(), 2U) << "behind the strip where there is one";
	const auto columnsOf = [&](const FigureSlice& slice) {
		return std::span(sliced.work.indices).subspan(slice.firstIndex, slice.indexCount) |
			   std::views::transform([&](uint32_t index) { return sliced.work.positions[index].x; });
	};
	const float earlierStart = std::ranges::min(columnsOf(sliced.slices.front()));
	const float laterEnd = std::ranges::max(columnsOf(sliced.slices.back()));
	EXPECT_NEAR(earlierStart, column, 1.0e-6F);
	EXPECT_GT(laterEnd, column + 0.0002F) << "past what a column is rounded by";
	EXPECT_LT(laterEnd, column + 0.001F);
}
