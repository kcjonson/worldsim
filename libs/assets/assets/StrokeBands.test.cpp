// The feathered stroke bands (walls-with-height 7.9): a band's profile, and the meshes built on it.

#include "assets/StrokeBands.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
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

	double signedArea(const renderer::TessellatedMesh& mesh, std::size_t corner) {
		const glm::dvec2 first = mesh.vertices[mesh.indices[corner]];
		const glm::dvec2 second = mesh.vertices[mesh.indices[corner + 1]];
		const glm::dvec2 third = mesh.vertices[mesh.indices[corner + 2]];
		return ((second.x - first.x) * (third.y - first.y) - (second.y - first.y) * (third.x - first.x)) * 0.5;
	}

	// The area inside a ring of the mesh's vertices: every `stride`th from `first`.
	double ringArea(const renderer::TessellatedMesh& mesh, std::size_t first, std::size_t stride) {
		double doubled = 0.0;
		for (std::size_t index = first; index < mesh.vertices.size(); index += stride) {
			const std::size_t next = index + stride < mesh.vertices.size() ? index + stride : first;
			const glm::dvec2  from = mesh.vertices[index];
			const glm::dvec2  to = mesh.vertices[next];
			doubled += from.x * to.y - to.x * from.y;
		}
		return std::abs(doubled) * 0.5;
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
		const FeatherProfile hardThin = featherProfile(0.0F, 0.25F, kFeather, false);
		ASSERT_EQ(hardThin.count, 2U);
		EXPECT_FLOAT_EQ(hardThin.lines[0].coverage, 0.75F);
		EXPECT_FLOAT_EQ(hardThin.lines[1].offset, 0.75F);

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
		const Foundation::Color		 color{0.2F, 0.4F, 0.6F, 0.8F};
		for (const float width : {0.3F, 0.1F, 0.04F}) {
			constexpr float			  kFeather = 0.1F;
			renderer::TessellatedMesh mesh;
			appendFeatheredClosedStroke(ring, color, width, kFeather, mesh);
			const std::size_t lines = featherProfile(-width * 0.5F, width * 0.5F, kFeather).count;
			ASSERT_EQ(mesh.vertices.size(), ring.size() * lines) << width;
			ASSERT_EQ(mesh.colors.size(), mesh.vertices.size());
			ASSERT_EQ(mesh.indices.size(), ring.size() * (lines - 1) * 6);

			std::map<std::pair<std::uint16_t, std::uint16_t>, int> uses;
			double												   covered = 0.0;
			int													   turned = 0;
			for (std::size_t corner = 0; corner < mesh.indices.size(); corner += 3) {
				for (std::size_t side = 0; side < 3; ++side) {
					const std::uint16_t from = mesh.indices[corner + side];
					const std::uint16_t to = mesh.indices[corner + (side + 1) % 3];
					++uses[{std::min(from, to), std::max(from, to)}];
				}
				const double area = signedArea(mesh, corner);
				covered += std::abs(area);
				turned += area > 0.0 ? 1 : -1;
			}
			EXPECT_EQ(static_cast<std::size_t>(std::abs(turned)), mesh.indices.size() / 3) << width << ": a triangle is turned over";
			EXPECT_NEAR(covered, std::abs(ringArea(mesh, 0, lines) - ringArea(mesh, lines - 1, lines)), 1.0e-5)
				<< width << ": drawn twice somewhere";
			for (const auto& [edge, count] : uses) {
				if (count == 1) {
					EXPECT_FLOAT_EQ(mesh.colors[edge.first].a, 0.0F) << width;
					EXPECT_FLOAT_EQ(mesh.colors[edge.second].a, 0.0F) << width;
				}
			}
			// The colour is the stroke's at every vertex, its alpha the stroke's times the coverage, whole on the ring.
			float peak = 0.0F;
			for (const Foundation::Color& vertex : mesh.colors) {
				EXPECT_FLOAT_EQ(vertex.r, color.r);
				EXPECT_FLOAT_EQ(vertex.b, color.b);
				peak = std::max(peak, vertex.a);
			}
			EXPECT_NEAR(peak, color.a * std::min(1.0F, width / kFeather), kTolerance) << width;
		}

		// A corner sharper than the mitre limit's is cut short: no vertex further from its ring point than the limit
		// times its line's offset.
		const std::vector<glm::vec2> spike{{0.0F, 0.0F}, {10.0F, 0.0F}, {0.0F, 0.5F}};
		renderer::TessellatedMesh	 mesh;
		appendFeatheredClosedStroke(spike, color, 0.2F, 0.1F, mesh);
		ASSERT_EQ(mesh.vertices.size(), 12U);
		for (std::size_t point = 0; point < spike.size(); ++point) {
			for (std::size_t line = 0; line < 4; ++line) {
				EXPECT_LE(glm::distance(mesh.vertices[point * 4 + line], spike[point]), kFeatherMitreLimit * 0.15F + kTolerance);
			}
		}
	}

	// A rectangle feathered on all four edges: whole from half a feather inside, clear half a feather outside, the
	// corners' coverage the product of the two sides'.
	TEST(StrokeBands, AFeatheredRectangleRampsOnEveryEdge) {
		renderer::TessellatedMesh mesh;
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
		renderer::TessellatedMesh line;
		appendFeatheredLine({0.0F, 0.0F}, {0.0F, 3.0F}, {1.0F, 0.0F, 0.0F, 1.0F}, 0.2F, 0.2F, line);
		ASSERT_EQ(line.vertices.size(), 6U);
		EXPECT_FLOAT_EQ(line.vertices[1].y, 0.0F);
		EXPECT_FLOAT_EQ(line.colors[1].a, 1.0F);
		EXPECT_FLOAT_EQ(line.vertices[4].y, 3.0F);
		EXPECT_FLOAT_EQ(line.colors[4].a, 1.0F);
		EXPECT_FLOAT_EQ(std::abs(line.vertices[0].x), 0.2F);
		EXPECT_FLOAT_EQ(line.colors[0].a, 0.0F);
	}

} // namespace
