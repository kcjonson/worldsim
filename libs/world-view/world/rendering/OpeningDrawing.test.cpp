// The one opening drawer (walls-with-height 7.4): a door's leaf, jambs, and seam, a window's frame, glass, and
// mullions, and line widths given in screen pixels at the density they are drawn at. Each part is found by its colour,
// so the style here gives every part a colour of its own.

#include "world/rendering/OpeningDrawing.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {

	using worldview::OpeningKind;

	constexpr float kTolerance = 1e-4F;
	constexpr float kThicknessMeters = 0.2F;

	struct Bounds {
		float minX = std::numeric_limits<float>::max();
		float minY = std::numeric_limits<float>::max();
		float maxX = std::numeric_limits<float>::lowest();
		float maxY = std::numeric_limits<float>::lowest();
		int	  vertices = 0;
	};

	bool sameColor(const Foundation::Color& first, const Foundation::Color& second) {
		return std::abs(first.r - second.r) < kTolerance && std::abs(first.g - second.g) < kTolerance &&
			   std::abs(first.b - second.b) < kTolerance && std::abs(first.a - second.a) < kTolerance;
	}

	Bounds boundsOf(const renderer::TessellatedMesh& mesh, const Foundation::Color& color) {
		Bounds bounds;
		for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
			if (!sameColor(mesh.colors[index], color)) {
				continue;
			}
			const Foundation::Vec2 vertex = mesh.vertices[index];
			bounds.minX = std::min(bounds.minX, vertex.x);
			bounds.minY = std::min(bounds.minY, vertex.y);
			bounds.maxX = std::max(bounds.maxX, vertex.x);
			bounds.maxY = std::max(bounds.maxY, vertex.y);
			++bounds.vertices;
		}
		return bounds;
	}

	// Every vertex of a colour, as the quads it was appended in.
	std::vector<Bounds> quadsOf(const renderer::TessellatedMesh& mesh, const Foundation::Color& color) {
		std::vector<Bounds> quads;
		for (std::size_t first = 0; first + 4 <= mesh.vertices.size(); first += 4) {
			if (!sameColor(mesh.colors[first], color)) {
				continue;
			}
			Bounds quad;
			for (std::size_t index = first; index < first + 4; ++index) {
				quad.minX = std::min(quad.minX, mesh.vertices[index].x);
				quad.minY = std::min(quad.minY, mesh.vertices[index].y);
				quad.maxX = std::max(quad.maxX, mesh.vertices[index].x);
				quad.maxY = std::max(quad.maxY, mesh.vertices[index].y);
				++quad.vertices;
			}
			quads.push_back(quad);
		}
		std::sort(quads.begin(), quads.end(), [](const Bounds& first, const Bounds& second) { return first.minX < second.minX; });
		return quads;
	}

	assets::OpeningStyle testStyle() {
		assets::OpeningStyle style;
		style.glassColor = {0.1F, 0.2F, 0.3F, 0.7F};
		style.fillAlpha = 0.9F;
		style.outlineAlpha = 0.8F;
		style.outlineDarken = 0.5F;
		style.jambWidth = 0.1F;
		style.jambDarken = 0.25F;
		style.jambAlpha = 0.6F;
		style.glassInset = 0.2F;
		style.mullionSpacingMeters = 0.7F;
		style.mullionAlpha = 0.5F;
		return style;
	}

	const Foundation::Color kMaterial{0.8F, 0.4F, 0.2F, 1.0F};

	struct PlanRequest {
		OpeningKind					  kind = OpeningKind::Door;
		std::vector<Foundation::Vec2> footprint;
		float						  outlineWidthPixels = 2.0F;
		float						  pixelsPerMeter = 24.0F;
		float						  alpha = 1.0F;
	};

	void appendPlan(const PlanRequest& request, renderer::TessellatedMesh& mesh) {
		worldview::appendOpeningPlan(
			{
				.footprint = request.footprint,
				.look =
					{.kind = request.kind, .color = kMaterial, .alpha = request.alpha, .outlineWidthPixels = request.outlineWidthPixels},
				.style = testStyle(),
				.pixelsPerMeter = request.pixelsPerMeter,
			},
			mesh
		);
	}

	// An opening along the x axis from the origin, the wall's thickness down y.
	std::vector<Foundation::Vec2> alongX(float widthMeters) {
		return {{0.0F, 0.0F}, {widthMeters, 0.0F}, {widthMeters, kThicknessMeters}, {0.0F, kThicknessMeters}};
	}

	renderer::TessellatedMesh
	planOf(OpeningKind kind, float widthMeters, float outlineWidthPixels, float pixelsPerMeter, float alpha = 1.0F) {
		renderer::TessellatedMesh mesh;
		appendPlan(
			{.kind = kind,
			 .footprint = alongX(widthMeters),
			 .outlineWidthPixels = outlineWidthPixels,
			 .pixelsPerMeter = pixelsPerMeter,
			 .alpha = alpha},
			mesh
		);
		return mesh;
	}

	int countOf(const renderer::TessellatedMesh& mesh, const Foundation::Color& color) {
		return boundsOf(mesh, color).vertices;
	}

	TEST(OpeningDrawing, DoorAndWindowShapes) {
		const assets::OpeningStyle style = testStyle();
		const Foundation::Color	   fill{kMaterial.r, kMaterial.g, kMaterial.b, style.fillAlpha};
		const Foundation::Color	   jamb{kMaterial.r * 0.25F, kMaterial.g * 0.25F, kMaterial.b * 0.25F, style.jambAlpha};
		const Foundation::Color	   glass{0.1F, 0.2F, 0.3F, 0.7F};
		const Foundation::Color	   mullion{kMaterial.r, kMaterial.g, kMaterial.b, style.mullionAlpha};
		const Foundation::Color	   outline{kMaterial.r * 0.5F, kMaterial.g * 0.5F, kMaterial.b * 0.5F, style.outlineAlpha};

		// A 0.9 m door: the leaf over the whole footprint, a jamb at each end over the whole thickness, and the seam
		// across the middle, in the jamb's colour.
		const renderer::TessellatedMesh door = planOf(OpeningKind::Door, 0.9F, 2.0F, 24.0F);
		ASSERT_EQ(door.colors.size(), door.vertices.size());
		const Bounds leaf = boundsOf(door, fill);
		EXPECT_NEAR(leaf.minX, 0.0F, kTolerance);
		EXPECT_NEAR(leaf.maxX, 0.9F, kTolerance);
		EXPECT_NEAR(leaf.minY, 0.0F, kTolerance);
		EXPECT_NEAR(leaf.maxY, kThicknessMeters, kTolerance);
		EXPECT_EQ(quadsOf(door, outline).size(), 4U);

		const std::vector<Bounds> jambs = quadsOf(door, jamb);
		ASSERT_EQ(jambs.size(), 3U);
		EXPECT_NEAR(jambs[0].minX, 0.0F, kTolerance);
		EXPECT_NEAR(jambs[0].maxX, 0.09F, kTolerance);
		EXPECT_NEAR(jambs[0].minY, 0.0F, kTolerance);
		EXPECT_NEAR(jambs[0].maxY, kThicknessMeters, kTolerance);
		const Bounds& seam = jambs[1];
		EXPECT_NEAR((seam.minX + seam.maxX) / 2.0F, 0.45F, kTolerance);
		EXPECT_NEAR(seam.minY, 0.0F, kTolerance);
		EXPECT_NEAR(seam.maxY, kThicknessMeters, kTolerance);
		EXPECT_NEAR(jambs[2].minX, 0.81F, kTolerance);
		EXPECT_NEAR(jambs[2].maxX, 0.9F, kTolerance);
		EXPECT_EQ(boundsOf(door, glass).vertices, 0);

		// A 0.6 m window: the frame over the whole footprint, the glass in from the jambs and by glassInset across the
		// thickness, one mullion.
		const renderer::TessellatedMesh window = planOf(OpeningKind::Window, 0.6F, 2.0F, 24.0F);
		const Bounds					frame = boundsOf(window, fill);
		EXPECT_NEAR(frame.minX, 0.0F, kTolerance);
		EXPECT_NEAR(frame.maxX, 0.6F, kTolerance);
		EXPECT_NEAR(frame.maxY, kThicknessMeters, kTolerance);
		const Bounds pane = boundsOf(window, glass);
		EXPECT_NEAR(pane.minX, 0.06F, kTolerance);
		EXPECT_NEAR(pane.maxX, 0.54F, kTolerance);
		EXPECT_NEAR(pane.minY, 0.04F, kTolerance);
		EXPECT_NEAR(pane.maxY, 0.16F, kTolerance);
		const std::vector<Bounds> oneMullion = quadsOf(window, mullion);
		ASSERT_EQ(oneMullion.size(), 1U);
		EXPECT_NEAR((oneMullion[0].minX + oneMullion[0].maxX) / 2.0F, 0.3F, kTolerance);
		EXPECT_NEAR(oneMullion[0].minY, 0.04F, kTolerance);
		EXPECT_NEAR(oneMullion[0].maxY, 0.16F, kTolerance);
		EXPECT_EQ(quadsOf(window, jamb).size(), 0U);

		// The count is width / 0.7 + 0.5, truncated, and at least one: 2 m gives 3.36, three; 1 m gives 1.93, one;
		// 1.1 m gives 2.07, two; 0.3 m gives 0.93, held at one.
		EXPECT_EQ(quadsOf(planOf(OpeningKind::Window, 2.0F, 2.0F, 24.0F), mullion).size(), 3U);
		EXPECT_EQ(quadsOf(planOf(OpeningKind::Window, 1.0F, 2.0F, 24.0F), mullion).size(), 1U);
		EXPECT_EQ(quadsOf(planOf(OpeningKind::Window, 1.1F, 2.0F, 24.0F), mullion).size(), 2U);
		EXPECT_EQ(quadsOf(planOf(OpeningKind::Window, 0.3F, 2.0F, 24.0F), mullion).size(), 1U);

		// The look's alpha scales every part: at 0.5 each vertex is its part's style alpha times 0.5.
		const auto halved = [](Foundation::Color color) { return Foundation::Color{color.r, color.g, color.b, color.a * 0.5F}; };
		const renderer::TessellatedMesh faintDoor = planOf(OpeningKind::Door, 0.9F, 2.0F, 24.0F, 0.5F);
		EXPECT_EQ(countOf(faintDoor, halved(fill)), 4);
		EXPECT_EQ(countOf(faintDoor, halved(outline)), 16);
		EXPECT_EQ(countOf(faintDoor, halved(jamb)), 12);
		EXPECT_EQ(static_cast<std::size_t>(32), faintDoor.vertices.size());
		const renderer::TessellatedMesh faintWindow = planOf(OpeningKind::Window, 0.6F, 2.0F, 24.0F, 0.5F);
		EXPECT_EQ(countOf(faintWindow, halved(fill)), 4);
		EXPECT_EQ(countOf(faintWindow, halved(outline)), 16);
		EXPECT_EQ(countOf(faintWindow, halved(glass)), 4);
		EXPECT_EQ(countOf(faintWindow, halved(mullion)), 4);
		EXPECT_EQ(static_cast<std::size_t>(28), faintWindow.vertices.size());

		// Six indices a quad, each naming a vertex of the mesh; a second drawing appended to the same mesh indexes
		// only its own vertices.
		renderer::TessellatedMesh both;
		appendPlan({.kind = OpeningKind::Door, .footprint = alongX(0.9F)}, both);
		const std::size_t firstVertices = both.vertices.size();
		const std::size_t firstIndices = both.indices.size();
		EXPECT_EQ(firstIndices, firstVertices / 4 * 6);
		appendPlan({.kind = OpeningKind::Window, .footprint = alongX(0.6F)}, both);
		EXPECT_EQ(both.indices.size(), both.vertices.size() / 4 * 6);
		for (std::size_t index = 0; index < both.indices.size(); ++index) {
			EXPECT_LT(both.indices[index], both.vertices.size());
			if (index >= firstIndices) {
				EXPECT_GE(both.indices[index], firstVertices);
			}
		}

		// Turned 90 degrees and starting at a corner of a short side: the jambs and the seam land at the same places
		// along the opening, now down y.
		renderer::TessellatedMesh turned;
		appendPlan(
			{.kind = OpeningKind::Door,
			 .footprint = {{0.0F, 0.0F}, {kThicknessMeters, 0.0F}, {kThicknessMeters, 0.9F}, {0.0F, 0.9F}}},
			turned
		);
		std::vector<Bounds> turnedJambs = quadsOf(turned, jamb);
		ASSERT_EQ(turnedJambs.size(), 3U);
		std::sort(turnedJambs.begin(), turnedJambs.end(), [](const Bounds& first, const Bounds& second) {
			return first.minY < second.minY;
		});
		for (std::size_t index = 0; index < jambs.size(); ++index) {
			EXPECT_NEAR(turnedJambs[index].minY, jambs[index].minX, kTolerance);
			EXPECT_NEAR(turnedJambs[index].maxY, jambs[index].maxX, kTolerance);
			EXPECT_NEAR(turnedJambs[index].minX, 0.0F, kTolerance);
			EXPECT_NEAR(turnedJambs[index].maxX, kThicknessMeters, kTolerance);
		}
	}

	TEST(OpeningDrawing, LineWidthsFollowTheDensity) {
		const assets::OpeningStyle style = testStyle();
		const Foundation::Color	   jamb{kMaterial.r * 0.25F, kMaterial.g * 0.25F, kMaterial.b * 0.25F, style.jambAlpha};
		const Foundation::Color	   outline{kMaterial.r * 0.5F, kMaterial.g * 0.5F, kMaterial.b * 0.5F, style.outlineAlpha};

		const auto seamWidth = [&](float outlineWidthPixels, float pixelsPerMeter) {
			const std::vector<Bounds> quads = quadsOf(planOf(OpeningKind::Door, 0.9F, outlineWidthPixels, pixelsPerMeter), jamb);
			return quads.size() == 3 ? quads[1].maxX - quads[1].minX : -1.0F;
		};
		const Foundation::Color mullion{kMaterial.r, kMaterial.g, kMaterial.b, style.mullionAlpha};
		const auto				mullionWidth = [&](float outlineWidthPixels, float pixelsPerMeter) {
			 const std::vector<Bounds> quads = quadsOf(planOf(OpeningKind::Window, 0.6F, outlineWidthPixels, pixelsPerMeter), mullion);
			 return quads.size() == 1 ? quads[0].maxX - quads[0].minX : -1.0F;
		};
		// The door's south edge line, which runs along x and is centred on y = 0.
		const auto edgeWidth = [&](float outlineWidthPixels, float pixelsPerMeter) {
			const std::vector<Bounds> quads = quadsOf(planOf(OpeningKind::Door, 0.9F, outlineWidthPixels, pixelsPerMeter), outline);
			for (const Bounds& quad : quads) {
				if (quad.maxX - quad.minX > 0.5F && quad.minY < 0.0F) {
					return quad.maxY - quad.minY;
				}
			}
			return -1.0F;
		};

		// The same pixels at every density, so half the metres at twice the density.
		EXPECT_NEAR(edgeWidth(2.0F, 24.0F), 2.0F / 24.0F, kTolerance);
		EXPECT_NEAR(edgeWidth(2.0F, 48.0F), 2.0F / 48.0F, kTolerance);
		EXPECT_NEAR(seamWidth(2.0F, 24.0F), 2.0F / 24.0F, kTolerance);
		EXPECT_NEAR(seamWidth(2.0F, 48.0F), 2.0F / 48.0F, kTolerance);

		// The seam and the mullions are at least one pixel wide; the outline is as thin as asked.
		EXPECT_NEAR(seamWidth(0.5F, 24.0F), 1.0F / 24.0F, kTolerance);
		EXPECT_NEAR(mullionWidth(0.5F, 24.0F), 1.0F / 24.0F, kTolerance);
		EXPECT_NEAR(edgeWidth(0.5F, 24.0F), 0.5F / 24.0F, kTolerance);
	}

} // namespace
