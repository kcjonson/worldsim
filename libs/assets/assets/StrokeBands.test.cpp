// The feathered stroke bands (walls-with-height 7.9): a band's profile, and the meshes built on it.

#include "assets/StrokeBands.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

using namespace assets;

namespace {

	constexpr float kTolerance = 1.0e-5F;

	// The coverage summed across a profile: the band's width, whatever the feather.
	float summed(const FeatherProfile& profile) {
		float sum = 0.0F;
		for (std::size_t line = 0; line + 1 < profile.count; ++line) {
			const FeatherLine& near = profile.lines[line];
			const FeatherLine& far = profile.lines[line + 1];
			sum += (far.offset - near.offset) * (near.coverage + far.coverage) * 0.5F;
		}
		return sum;
	}

	double signedArea(const cedar::TessellatedMesh& mesh, std::size_t corner) {
		const glm::dvec2 first = mesh.vertices[mesh.indices[corner]];
		const glm::dvec2 second = mesh.vertices[mesh.indices[corner + 1]];
		const glm::dvec2 third = mesh.vertices[mesh.indices[corner + 2]];
		return ((second.x - first.x) * (third.y - first.y) - (second.y - first.y) * (third.x - first.x)) * 0.5;
	}

	// The area inside a ring of the mesh's first `count` vertices: every `stride`th from `first`.
	double ringArea(const cedar::TessellatedMesh& mesh, std::size_t first, std::size_t stride, std::size_t count) {
		double doubled = 0.0;
		for (std::size_t index = first; index < count; index += stride) {
			const std::size_t next = index + stride < count ? index + stride : first;
			const glm::dvec2  from = mesh.vertices[index];
			const glm::dvec2  to = mesh.vertices[next];
			doubled += from.x * to.y - to.x * from.y;
		}
		return std::abs(doubled) * 0.5;
	}

	// The area inside the ring through the vertices at `corners`.
	double areaThrough(const cedar::TessellatedMesh& mesh, std::initializer_list<std::size_t> corners) {
		cedar::TessellatedMesh ring;
		for (const std::size_t corner : corners) {
			ring.vertices.push_back(mesh.vertices[corner]);
		}
		return ringArea(ring, 0, 1, ring.vertices.size());
	}

	// How many edges only one triangle has are not clear at both ends.
	std::size_t rimEdgesNotClear(const cedar::TessellatedMesh& mesh) {
		std::map<std::pair<std::uint16_t, std::uint16_t>, int> uses;
		for (std::size_t corner = 0; corner < mesh.indices.size(); corner += 3) {
			for (std::size_t side = 0; side < 3; ++side) {
				++uses[std::minmax({mesh.indices[corner + side], mesh.indices[corner + (side + 1) % 3]})];
			}
		}
		return static_cast<std::size_t>(std::count_if(uses.begin(), uses.end(), [&](const auto& use) {
			return use.second == 1 && std::max(mesh.colors[use.first.first].a, mesh.colors[use.first.second].a) > 0.0F;
		}));
	}

	// What a stroke's triangles cover: their areas summed, how many turn each way, and the least of them.
	struct Drawn {
		double		covered = 0.0;
		std::size_t turnedLeft = 0;
		std::size_t turnedRight = 0;
		double		least = 1.0e9;
	};

	Drawn drawnOf(const cedar::TessellatedMesh& mesh) {
		Drawn drawn;
		for (std::size_t corner = 0; corner < mesh.indices.size(); corner += 3) {
			const double area = signedArea(mesh, corner);
			drawn.covered += std::abs(area);
			drawn.least = std::min(drawn.least, std::abs(area));
			++(area > 0.0 ? drawn.turnedLeft : drawn.turnedRight);
		}
		return drawn;
	}

	// How far past the reach 7.9 allows a closed stroke's furthest vertex lies: its distance from the ring less
	// kFeatherMitreLimit times its line's offset, so at most nothing. The vertices are each ring point's lines in turn,
	// then a sharp corner's second ones, then any ramp apexes. An apex is its own ramp line's; a closed stroke's ramp
	// lines are its profile's first and last, the same distance out, so the last line's offset is every apex's, and the
	// most a second vertex's can be.
	float pastItsReach(std::span<const glm::vec2> ring, float width, float feather, const cedar::TessellatedMesh& mesh) {
		const FeatherProfile profile = featherProfile(-width * 0.5F, width * 0.5F, feather);
		float				 past = -1.0e9F;
		for (std::size_t vertex = 0; vertex < mesh.vertices.size(); ++vertex) {
			const std::size_t line = vertex < ring.size() * profile.count ? vertex % profile.count : profile.count - 1;
			float			  distance = 1.0e9F;
			for (std::size_t index = 0; index < ring.size(); ++index) {
				const glm::vec2 start = ring[index];
				const glm::vec2 along = ring[(index + 1) % ring.size()] - start;
				const float		part = std::clamp(glm::dot(mesh.vertices[vertex] - start, along) / glm::dot(along, along), 0.0F, 1.0F);
				distance = std::min(distance, glm::distance(mesh.vertices[vertex], start + along * part));
			}
			past = std::max(past, distance - kFeatherMitreLimit * std::abs(profile.lines[line].offset));
		}
		return past;
	}

	TEST(StrokeBands, AProfileSumsToItsBandsWidth) {
		constexpr float kFeather = 1.0F;
		// Wider than the feather: clear half a feather outside each edge, whole from half a feather inside.
		const FeatherProfile wide = featherProfile(-1.5F, 1.5F, kFeather);
		ASSERT_EQ(wide.count, 4U);
		EXPECT_FLOAT_EQ(wide.lines[0].offset, -2.0F);
		EXPECT_FLOAT_EQ(wide.lines[0].coverage, 0.0F);
		EXPECT_FLOAT_EQ(wide.lines[1].offset, -1.0F);
		EXPECT_FLOAT_EQ(wide.lines[1].coverage, 1.0F);
		EXPECT_FLOAT_EQ(wide.lines[2].offset, 1.0F);
		EXPECT_FLOAT_EQ(wide.lines[3].offset, 2.0F);
		EXPECT_FLOAT_EQ(wide.lines[3].coverage, 0.0F);
		EXPECT_NEAR(summed(wide), 3.0F, kTolerance);

		// As wide as the feather: one line at the centre, whole there.
		const FeatherProfile one = featherProfile(-0.5F, 0.5F, kFeather);
		ASSERT_EQ(one.count, 3U);
		EXPECT_FLOAT_EQ(one.lines[1].offset, 0.0F);
		EXPECT_FLOAT_EQ(one.lines[1].coverage, 1.0F);
		EXPECT_NEAR(summed(one), 1.0F, kTolerance);

		// Narrower: it peaks at its width over the feather, between where the two ramps cross, and still reaches half a
		// feather past each edge.
		const FeatherProfile thin = featherProfile(-0.125F, 0.125F, kFeather);
		ASSERT_EQ(thin.count, 4U);
		EXPECT_FLOAT_EQ(thin.lines[0].offset, -0.625F);
		EXPECT_FLOAT_EQ(thin.lines[1].offset, -0.375F);
		EXPECT_FLOAT_EQ(thin.lines[1].coverage, 0.25F);
		EXPECT_FLOAT_EQ(thin.lines[2].coverage, 0.25F);
		EXPECT_FLOAT_EQ(thin.lines[3].offset, 0.625F);
		EXPECT_NEAR(summed(thin), 0.25F, kTolerance);

		// A hard near edge: only the far edge ramps, and the profile starts on the near one at what that ramp is there.
		const FeatherProfile hardNear = featherProfile(0.0F, 2.0F, kFeather, false);
		ASSERT_EQ(hardNear.count, 3U);
		EXPECT_FLOAT_EQ(hardNear.lines[0].offset, 0.0F);
		EXPECT_FLOAT_EQ(hardNear.lines[0].coverage, 1.0F);
		EXPECT_FLOAT_EQ(hardNear.lines[2].offset, 2.5F);
		EXPECT_NEAR(summed(hardNear), 2.0F, kTolerance);
		// Under half a feather wide it has no whole part, and starts as far down as keeps the sum.
		const FeatherProfile hardThin = featherProfile(0.0F, 0.25F, kFeather, false);
		ASSERT_EQ(hardThin.count, 2U);
		EXPECT_FLOAT_EQ(hardThin.lines[0].coverage, 2.0F / 3.0F);
		EXPECT_FLOAT_EQ(hardThin.lines[1].offset, 0.75F);
		for (const float width : {0.02F, 0.25F, 0.49F, 0.5F, 0.51F, 1.0F, 3.0F}) {
			EXPECT_NEAR(summed(featherProfile(0.0F, width, kFeather, false)), width, kTolerance) << width;
			EXPECT_NEAR(summed(featherProfile(0.0F, width, kFeather)), width, kTolerance) << width;
		}

		// No feather is the hard band.
		const FeatherProfile hard = featherProfile(-1.0F, 1.0F, 0.0F);
		ASSERT_EQ(hard.count, 2U);
		EXPECT_FLOAT_EQ(hard.lines[0].coverage, 1.0F);
		EXPECT_NEAR(summed(hard), 2.0F, kTolerance);
	}

	// An L, so the ring has an inner join as well as outer ones: every edge of the stroke's mesh that only one triangle
	// has is clear at both ends, each ring point has one vertex a profile line, and the triangles tile the band between
	// the outermost and the innermost line once, none of them turned over.
	TEST(StrokeBands, AClosedStrokeIsClearAtItsEdgesAndDrawnOnce) {
		const std::vector<glm::vec2> ring{{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 2.0F}, {2.0F, 2.0F}, {2.0F, 4.0F}, {0.0F, 4.0F}};
		const cedar::Color		 color{0.2F, 0.4F, 0.6F, 0.8F};
		for (const float width : {0.3F, 0.1F, 0.04F}) {
			constexpr float			  kFeather = 0.1F;
			cedar::TessellatedMesh mesh;
			appendFeatheredClosedStroke(ring, color, width, kFeather, mesh);
			const std::size_t lines = featherProfile(-width * 0.5F, width * 0.5F, kFeather).count;
			ASSERT_EQ(mesh.vertices.size(), ring.size() * lines) << width;
			ASSERT_EQ(mesh.colors.size(), mesh.vertices.size());
			ASSERT_EQ(mesh.indices.size(), ring.size() * (lines - 1) * 6);
			// Each line of vertices has its line's coverage of the stroke's alpha.
			const FeatherProfile profile = featherProfile(-width * 0.5F, width * 0.5F, kFeather);
			for (std::size_t vertex = 0; vertex < mesh.vertices.size(); ++vertex) {
				EXPECT_FLOAT_EQ(mesh.colors[vertex].a, color.a * profile.lines[vertex % lines].coverage) << width << " vertex " << vertex;
			}

			const Drawn drawn = drawnOf(mesh);
			EXPECT_TRUE(drawn.turnedLeft == 0 || drawn.turnedRight == 0) << width << ": a triangle is turned over";
			EXPECT_NEAR(
				drawn.covered,
				std::abs(ringArea(mesh, 0, lines, mesh.vertices.size()) - ringArea(mesh, lines - 1, lines, mesh.vertices.size())),
				1.0e-5
			) << width
			  << ": drawn twice somewhere";
			EXPECT_EQ(rimEdgesNotClear(mesh), 0U) << width;
			// The colour is the stroke's at every vertex, its alpha the stroke's times the coverage, whole on the ring.
			float peak = 0.0F;
			for (const cedar::Color& vertex : mesh.colors) {
				EXPECT_FLOAT_EQ(vertex.r, color.r);
				EXPECT_FLOAT_EQ(vertex.b, color.b);
				peak = std::max(peak, vertex.a);
			}
			EXPECT_NEAR(peak, color.a * std::min(1.0F, width / kFeather), kTolerance) << width;
		}

		// What a light wall's junction leaves of a heavy wall, 300 mm long and 5 wide, under the walls' outline: its point
		// of about a degree draws no spike.
		const std::vector<glm::vec2> leftover{{0.0F, 0.0F}, {0.3F, 0.0F}, {0.3F, 0.005F}};
		cedar::TessellatedMesh	 thin;
		appendFeatheredClosedStroke(leftover, color, 0.03F, 0.01F, thin);
		float past = 0.0F;
		for (const glm::vec2 vertex : thin.vertices) {
			past = std::max(past, -vertex.x);
		}
		EXPECT_NEAR(past, 0.02F, 5.0e-4F) << "half the stroke and half the feather past the point";
		EXPECT_EQ(rimEdgesNotClear(thin), 0U);

		// A corner sharper than the mitre limit's is cut square, each outer line its own offset past the ring point: the
		// stroke is as wide there as along the edges, clear at its rim, and drawn once.
		const std::vector<glm::vec2> spike{{0.0F, 0.0F}, {10.0F, 0.0F}, {0.0F, 0.5F}};
		cedar::TessellatedMesh	 mesh;
		appendFeatheredClosedStroke(spike, color, 0.2F, 0.1F, mesh);
		ASSERT_EQ(mesh.vertices.size(), 14U) << "the two outer lines have a vertex for each edge at the sharp corner";
		const glm::vec2 outward = glm::normalize(glm::vec2{1.0F, 0.0F} + glm::normalize(spike[1] - spike[2]));
		for (const auto& [arriving, leaving, offset] : {std::tuple{4U, 12U, 0.15F}, std::tuple{5U, 13U, 0.05F}}) {
			EXPECT_NEAR(glm::dot(mesh.vertices[arriving] - spike[1], outward), offset, kTolerance);
			EXPECT_NEAR(glm::dot(mesh.vertices[leaving] - spike[1], outward), offset, kTolerance);
			EXPECT_NEAR(mesh.vertices[arriving].y, -offset, kTolerance);
		}
		const Drawn drawn = drawnOf(mesh);
		EXPECT_TRUE(drawn.turnedLeft == 0 || drawn.turnedRight == 0) << drawn.turnedLeft << " and " << drawn.turnedRight;
		EXPECT_NEAR(drawn.covered, areaThrough(mesh, {0, 4, 12, 8}) - areaThrough(mesh, {3, 7, 11}), 1.0e-5);
		EXPECT_EQ(rimEdgesNotClear(mesh), 0U);
	}

	// An edge shorter than its two mitres reach along it would turn a line of the stroke back on itself, and its
	// triangles over. Rings where that happens: no triangle is turned over in any, and no vertex lies further from
	// its ring than the mitre limit times its line's offset.
	TEST(StrokeBands, AShortEdgeOrANarrowRingTurnsNothingOver) {
		const cedar::Color color{0.2F, 0.4F, 0.6F, 0.8F};

		// A chamfer 0.07 long across the corner of a square, under a stroke 0.3 wide: the chamfer has gone from the
		// stroke's two inner lines, 0.1 and 0.2 in, so its neighbours' lines meet each other, at (3.9, 3.9) and
		// (3.8, 3.8). The band between the outermost and innermost lines is drawn once.
		{
			const std::vector<glm::vec2> chamfered{{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 3.95F}, {3.95F, 4.0F}, {0.0F, 4.0F}};
			cedar::TessellatedMesh	 mesh;
			appendFeatheredClosedStroke(chamfered, color, 0.3F, 0.1F, mesh);
			ASSERT_EQ(mesh.vertices.size(), chamfered.size() * 4);
			const Drawn drawn = drawnOf(mesh);
			EXPECT_TRUE(drawn.turnedLeft == 0 || drawn.turnedRight == 0) << drawn.turnedLeft << " and " << drawn.turnedRight;
			EXPECT_GT(drawn.least, 1.0e-7);
			EXPECT_NEAR(drawn.covered, std::abs(ringArea(mesh, 0, 4, 20) - ringArea(mesh, 3, 4, 20)), 1.0e-4);
			EXPECT_LE(pastItsReach(chamfered, 0.3F, 0.1F, mesh), kTolerance);
			for (const std::size_t point : {std::size_t{2}, std::size_t{3}}) {
				EXPECT_NEAR(glm::distance(mesh.vertices[point * 4 + 2], glm::vec2{3.9F, 3.9F}), 0.0F, 1.0e-4F);
				EXPECT_FLOAT_EQ(mesh.colors[point * 4 + 2].a, color.a);
				EXPECT_NEAR(glm::distance(mesh.vertices[point * 4 + 3], glm::vec2{3.8F, 3.8F}), 0.0F, 1.0e-4F);
				EXPECT_FLOAT_EQ(mesh.colors[point * 4 + 3].a, 0.0F);
			}
		}

		// A ring narrower than its stroke, 0.05 across under 0.2: the stroke's whole part meets itself from the two long
		// sides, so it is drawn once, to the ring's centre line, and everything inside the ring is whole. The triangles
		// cover the outermost line's rectangle exactly once.
		{
			const std::vector<glm::vec2> sliver{{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 0.05F}, {0.0F, 0.05F}};
			cedar::TessellatedMesh	 mesh;
			appendFeatheredClosedStroke(sliver, color, 0.2F, 0.1F, mesh);
			ASSERT_EQ(mesh.vertices.size(), sliver.size() * 4);
			const Drawn drawn = drawnOf(mesh);
			EXPECT_TRUE(drawn.turnedLeft == 0 || drawn.turnedRight == 0) << drawn.turnedLeft << " and " << drawn.turnedRight;
			EXPECT_GT(drawn.least, 1.0e-7);
			EXPECT_NEAR(drawn.covered, 4.3 * 0.35, 1.0e-4);
			EXPECT_LE(pastItsReach(sliver, 0.2F, 0.1F, mesh), kTolerance);
			for (const std::uint16_t index : mesh.indices) {
				const glm::vec2 vertex = mesh.vertices[index];
				if (vertex.y > 0.001F && vertex.y < 0.049F) {
					EXPECT_NEAR(vertex.y, 0.025F, 1.0e-5F);
					EXPECT_FLOAT_EQ(mesh.colors[index].a, color.a);
				}
			}
		}

		// The same ring with its long sides a hair off parallel, as a wall's are once its corners are rounded to the
		// millimetre: the two sides' lines would meet 500 m down the ring, and no vertex goes there. The whole part is
		// still drawn once.
		{
			const std::vector<glm::vec2> wedge{{0.0F, 0.0F}, {4.0F, 0.0F}, {4.0F, 0.0504F}, {0.0F, 0.05F}};
			cedar::TessellatedMesh	 mesh;
			appendFeatheredClosedStroke(wedge, color, 0.2F, 0.1F, mesh);
			const Drawn drawn = drawnOf(mesh);
			EXPECT_TRUE(drawn.turnedLeft == 0 || drawn.turnedRight == 0) << drawn.turnedLeft << " and " << drawn.turnedRight;
			EXPECT_NEAR(drawn.covered, 4.3 * 0.35, 1.0e-3);
			EXPECT_LE(pastItsReach(wedge, 0.2F, 0.1F, mesh), kTolerance);
		}

		// A narrow ring with one end cut at a slant: the end's edge turns 165 degrees from one long side, so the
		// inner lines' mitre there is held at the limit and lies flatter than its bisector would, and 15 from the other.
		// Under a stroke 0.3 wide the end is 4.065 offsets of the line 0.1 in: short enough to turn that line back (under
		// 4.097) and long enough (over 4.034) that its two mitres meet past the line, 1.0076 of the offset along the held
		// one. They meet on the ring's centre line all the same, and both the line's ends go there: nothing is turned
		// over, and the stroke is drawn once.
		{
			const glm::vec2				 corner{4.0F, 0.0F};
			const float					 slant = glm::radians(165.0F);
			const glm::vec2				 slanted = corner + 0.4065F * glm::vec2{std::cos(slant), std::sin(slant)};
			const std::vector<glm::vec2> ring{{0.0F, 0.0F}, corner, slanted, {0.0F, slanted.y}};
			cedar::TessellatedMesh	 mesh;
			appendFeatheredClosedStroke(ring, color, 0.3F, 0.1F, mesh);
			ASSERT_EQ(mesh.vertices.size(), ring.size() * 4 + 2) << "the end's sharp corner is cut square";
			const Drawn drawn = drawnOf(mesh);
			EXPECT_TRUE(drawn.turnedLeft == 0 || drawn.turnedRight == 0) << drawn.turnedLeft << " and " << drawn.turnedRight;
			EXPECT_NEAR(drawn.covered, areaThrough(mesh, {0, 4, 16, 8, 12}), 1.0e-4);
			EXPECT_LE(pastItsReach(ring, 0.3F, 0.1F, mesh), kTolerance);
			for (const std::size_t point : {std::size_t{1}, std::size_t{2}}) {
				EXPECT_NEAR(glm::distance(mesh.vertices[point * 4 + 2], glm::vec2{3.60043F, slanted.y * 0.5F}), 0.0F, 1.0e-4F);
				EXPECT_FLOAT_EQ(mesh.colors[point * 4 + 2].a, color.a);
			}
		}

		// A Z: a short edge between two sharp corners that turn opposite ways. Cut square, the outer corner's lines would
		// reach less far than the other end draws them back, and the short edge's band would be turned over: the corner is
		// held at the limit instead. The angles are each neighbour's to the short edge, in degrees.
		for (const auto& [before, after] : {std::pair{20.0F, 20.5F}, std::pair{20.0F, 25.0F}, std::pair{25.0F, 31.0F}}) {
			const glm::vec2		   beforeWay{std::cos(glm::radians(before)), std::sin(glm::radians(before))};
			const glm::vec2		   afterWay{std::cos(glm::radians(after)), std::sin(glm::radians(after))};
			const glm::vec2		   first{2.0F, 2.0F};
			const glm::vec2		   second{2.04F, 2.0F};
			const glm::vec2		   start = first + 3.0F * beforeWay;
			const glm::vec2		   end = second - 3.0F * afterWay;
			std::vector<glm::vec2> folded{start, first, second, end, {-3.0F, -4.0F}, {9.0F, -4.0F}, {9.0F, 6.0F}};
			for (const bool reversed : {false, true}) {
				cedar::TessellatedMesh mesh;
				appendFeatheredClosedStroke(folded, color, 0.03F, 0.01F, mesh);
				const Drawn drawn = drawnOf(mesh);
				EXPECT_TRUE(drawn.turnedLeft == 0 || drawn.turnedRight == 0)
					<< before << " and " << after << ", reversed " << reversed << ": " << drawn.turnedLeft << " and " << drawn.turnedRight;
				EXPECT_LE(pastItsReach(folded, 0.03F, 0.01F, mesh), kTolerance);
				std::reverse(folded.begin(), folded.end());
			}
		}

		// A ring wider than its stroke and narrower than the stroke and a feather: a Light wall's cap at 24 px a metre,
		// 0.066 across under a stroke and a feather of a pixel each. Only the ramps reach each other. Along the two
		// long sides they cross, a feather in from each as on any wall, which is two sides' coverage adding up; across
		// each short end the ramp is a triangle to where the end's mitres meet, half the cap in, with the coverage the
		// ramp has there.
		{
			constexpr float				 kPixel = 1.0F / 24.0F;
			const std::vector<glm::vec2> cap{{0.0F, 0.0F}, {3.0F, 0.0F}, {3.0F, 0.066F}, {0.0F, 0.066F}};
			cedar::TessellatedMesh	 mesh;
			appendFeatheredClosedStroke(cap, color, kPixel, kPixel, mesh);
			ASSERT_EQ(mesh.vertices.size(), cap.size() * 3 + 2);
			EXPECT_EQ(mesh.indices.size(), (2U * 4U + 2U * 3U) * 3U);
			const Drawn drawn = drawnOf(mesh);
			EXPECT_TRUE(drawn.turnedLeft == 0 || drawn.turnedRight == 0) << drawn.turnedLeft << " and " << drawn.turnedRight;
			EXPECT_GT(drawn.least, 1.0e-7);
			EXPECT_LE(pastItsReach(cap, kPixel, kPixel, mesh), kTolerance);
			EXPECT_NEAR(glm::distance(mesh.vertices[2], glm::vec2{kPixel, kPixel}), 0.0F, 1.0e-5F);
			EXPECT_NEAR(glm::distance(mesh.vertices[2 * 3 + 2], glm::vec2{3.0F - kPixel, 0.066F - kPixel}), 0.0F, 1.0e-5F);
			for (const std::size_t apex : {std::size_t{12}, std::size_t{13}}) {
				EXPECT_NEAR(std::min(mesh.vertices[apex].x, 3.0F - mesh.vertices[apex].x), 0.033F, 1.0e-5F);
				EXPECT_NEAR(mesh.vertices[apex].y, 0.033F, 1.0e-5F);
				EXPECT_NEAR(mesh.colors[apex].a, color.a * (1.0F - 0.033F / kPixel), 1.0e-4F);
			}
		}
	}

	// A band against an edge something else draws: hard on that edge and at its two ends, its far edge a ramp.
	TEST(StrokeBands, ASideBandRampsOnItsFarEdgeOnly) {
		cedar::TessellatedMesh mesh;
		appendFeatheredSideBand({1.0F, 1.0F}, {0.0F, 2.0F}, {0.5F, 0.0F}, {1.0F, 0.0F, 0.0F, 0.5F}, 0.2F, mesh);
		ASSERT_EQ(mesh.vertices.size(), 6U);
		ASSERT_EQ(mesh.indices.size(), 12U);
		for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
			const glm::vec2 vertex = mesh.vertices[index];
			EXPECT_TRUE(vertex.y == 1.0F || vertex.y == 3.0F);
			EXPECT_GE(vertex.x, 1.0F);
			EXPECT_FLOAT_EQ(mesh.colors[index].a, vertex.x > 1.5F ? 0.0F : 0.5F) << vertex.x;
		}
		EXPECT_FLOAT_EQ(mesh.vertices[1].x, 1.4F);
		EXPECT_FLOAT_EQ(mesh.vertices[2].x, 1.6F);
	}

	// A rectangle feathered on all four edges: whole from half a feather inside, clear half a feather outside, the
	// corners' coverage the product of the two sides'.
	TEST(StrokeBands, AFeatheredRectangleRampsOnEveryEdge) {
		cedar::TessellatedMesh mesh;
		appendFeatheredRectangle({1.0F, 1.0F}, {2.0F, 0.0F}, {0.0F, 1.0F}, {1.0F, 0.0F, 0.0F, 0.5F}, 0.2F, mesh);
		ASSERT_EQ(mesh.vertices.size(), 16U);
		ASSERT_EQ(mesh.indices.size(), 54U);
		for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
			const glm::vec2 vertex = mesh.vertices[index];
			const bool		outside = vertex.x < 1.0F || vertex.x > 3.0F || vertex.y < 1.0F || vertex.y > 2.0F;
			EXPECT_FLOAT_EQ(mesh.colors[index].a, outside ? 0.0F : 0.5F) << vertex.x << "," << vertex.y;
			EXPECT_NEAR(std::min(std::abs(vertex.x - 1.0F), std::abs(vertex.x - 3.0F)), 0.1F, kTolerance);
			EXPECT_NEAR(std::min(std::abs(vertex.y - 1.0F), std::abs(vertex.y - 2.0F)), 0.1F, kTolerance);
		}
		// A straight line's two ends are cut square at its whole alpha.
		cedar::TessellatedMesh line;
		appendFeatheredLine({0.0F, 0.0F}, {0.0F, 3.0F}, {1.0F, 0.0F, 0.0F, 1.0F}, 0.2F, 0.2F, line);
		ASSERT_EQ(line.vertices.size(), 6U);
		EXPECT_FLOAT_EQ(line.vertices[1].y, 0.0F);
		EXPECT_FLOAT_EQ(line.colors[1].a, 1.0F);
		EXPECT_FLOAT_EQ(line.vertices[4].y, 3.0F);
		EXPECT_FLOAT_EQ(line.colors[4].a, 1.0F);
		EXPECT_FLOAT_EQ(std::abs(line.vertices[0].x), 0.2F);
		EXPECT_FLOAT_EQ(line.colors[0].a, 0.0F);
	}

	// An open stroke: through two points it is appendFeatheredLine's band; a turn is mitred, its vertices shared by
	// the segments either side; the two ends are cut square; and one distinct point draws nothing.
	TEST(StrokeBands, AnOpenStrokeIsCutSquareAndMitred) {
		const cedar::Color	   color{1.0F, 0.0F, 0.0F, 1.0F};
		cedar::TessellatedMesh line;
		appendFeatheredLine({0.0F, 0.0F}, {0.0F, 3.0F}, color, 0.2F, 0.2F, line);
		cedar::TessellatedMesh		   straight;
		const std::array<glm::vec2, 2> twoPoints{glm::vec2{0.0F, 0.0F}, glm::vec2{0.0F, 3.0F}};
		appendOpenStroke(twoPoints, color, 0.2F, 0.2F, straight);
		ASSERT_EQ(straight.vertices.size(), line.vertices.size());
		EXPECT_EQ(straight.indices, line.indices);
		for (std::size_t index = 0; index < line.vertices.size(); ++index) {
			EXPECT_NEAR(straight.vertices[index].x, line.vertices[index].x, kTolerance);
			EXPECT_NEAR(straight.vertices[index].y, line.vertices[index].y, kTolerance);
			EXPECT_FLOAT_EQ(straight.colors[index].a, line.colors[index].a);
		}

		// East 4, then south 3, the corner given twice.
		cedar::TessellatedMesh		   turn;
		const std::array<glm::vec2, 4> corner{glm::vec2{0.0F, 0.0F}, glm::vec2{4.0F, 0.0F}, glm::vec2{4.0F, 0.0F}, glm::vec2{4.0F, 3.0F}};
		appendOpenStroke(corner, color, 0.2F, 0.2F, turn);
		const std::size_t across = line.vertices.size() / 2;
		ASSERT_EQ(turn.vertices.size(), across * 3) << "one row of vertices a point, the corner's shared";
		float furthest = 0.0F;
		for (const glm::vec2 vertex : turn.vertices) {
			const bool atStart = std::abs(vertex.x) < kTolerance;
			const bool atEnd = std::abs(vertex.y - 3.0F) < kTolerance;
			const bool onMitre = std::abs((vertex.x - 4.0F) + vertex.y) < kTolerance;
			EXPECT_TRUE(atStart || atEnd || onMitre) << vertex.x << "," << vertex.y;
			EXPECT_GE(vertex.x, -kTolerance);
			EXPECT_LE(vertex.y, 3.0F + kTolerance);
			if (onMitre) {
				furthest = std::max(furthest, vertex.x - 4.0F);
			}
		}
		EXPECT_NEAR(furthest, 0.2F, kTolerance) << "the outer line's mitre, its offset along each axis";

		cedar::TessellatedMesh		   nothing;
		const std::array<glm::vec2, 2> onePoint{glm::vec2{1.0F, 1.0F}, glm::vec2{1.0F, 1.0F}};
		appendOpenStroke(onePoint, color, 0.2F, 0.2F, nothing);
		EXPECT_TRUE(nothing.vertices.empty());
	}

} // namespace
