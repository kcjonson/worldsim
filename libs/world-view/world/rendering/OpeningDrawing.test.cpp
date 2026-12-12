// The one opening drawer (walls-with-height 7.4): a door's leaf, jambs, and seam, a window's frame, glass, and
// mullions, line widths given in screen pixels at the density they are drawn at, and every edge that is not under the
// outline a ramp of alpha a pixel wide there (7.9). Each part is found by its colour, so the style here gives every
// part a colour of its own.

#include "world/rendering/OpeningDrawing.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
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

		void take(cedar::Vec2 vertex) {
			minX = std::min(minX, vertex.x);
			minY = std::min(minY, vertex.y);
			maxX = std::max(maxX, vertex.x);
			maxY = std::max(maxY, vertex.y);
			++vertices;
		}
	};

	bool sameTint(const cedar::Color& first, const cedar::Color& second) {
		return std::abs(first.r - second.r) < kTolerance && std::abs(first.g - second.g) < kTolerance &&
			   std::abs(first.b - second.b) < kTolerance;
	}

	bool sameColor(const cedar::Color& first, const cedar::Color& second) {
		return sameTint(first, second) && std::abs(first.a - second.a) < kTolerance;
	}

	// The vertices drawn in exactly this colour: the leaf or frame, the one part cut hard.
	Bounds boundsOf(const cedar::TessellatedMesh& mesh, const cedar::Color& color) {
		Bounds bounds;
		for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
			if (sameColor(mesh.colors[index], color)) {
				bounds.take(mesh.vertices[index]);
			}
		}
		return bounds;
	}

	// A feathered part: where its edges are, and the bounds of what it draws at its whole alpha.
	struct Part {
		Bounds edges;
		Bounds whole;
	};

	// Every part drawn in this colour, a part being the triangles that share vertices, west to east. A side whose
	// outermost vertices are all clear is a ramp centred on the part's edge, which is half a pixel in from them; a side
	// that ends at the part's own alpha is cut square on the edge.
	std::vector<Part> partsOf(const cedar::TessellatedMesh& mesh, const cedar::Color& color, float pixelsPerMeter = 24.0F) {
		std::vector<std::size_t> group(mesh.vertices.size());
		std::iota(group.begin(), group.end(), std::size_t{0});
		const auto groupOf = [&group](std::size_t vertex) {
			while (group[vertex] != vertex) {
				vertex = group[vertex];
			}
			return vertex;
		};
		for (std::size_t corner = 0; corner + 2 < mesh.indices.size(); corner += 3) {
			const std::size_t first = groupOf(mesh.indices[corner]);
			group[groupOf(mesh.indices[corner + 1])] = first;
			group[groupOf(mesh.indices[corner + 2])] = first;
		}
		const float		  halfPixel = 0.5F / pixelsPerMeter;
		std::vector<Part> parts;
		for (std::size_t root = 0; root < mesh.vertices.size(); ++root) {
			if (groupOf(root) != root) {
				continue;
			}
			Bounds outer;
			bool   tinted = true;
			float  peak = 0.0F;
			for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
				if (groupOf(index) == root) {
					tinted = tinted && sameTint(mesh.colors[index], color);
					peak = std::max(peak, mesh.colors[index].a);
					outer.take(mesh.vertices[index]);
				}
			}
			if (!tinted || std::abs(peak - color.a) > kTolerance) {
				continue;
			}
			Bounds whole;
			bool   clearWest = true;
			bool   clearEast = true;
			bool   clearNorth = true;
			bool   clearSouth = true;
			for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
				if (groupOf(index) != root) {
					continue;
				}
				const cedar::Vec2 vertex = mesh.vertices[index];
				const bool			   clear = mesh.colors[index].a < kTolerance;
				clearWest = clearWest && (clear || vertex.x > outer.minX + kTolerance);
				clearEast = clearEast && (clear || vertex.x < outer.maxX - kTolerance);
				clearNorth = clearNorth && (clear || vertex.y > outer.minY + kTolerance);
				clearSouth = clearSouth && (clear || vertex.y < outer.maxY - kTolerance);
				if (std::abs(mesh.colors[index].a - peak) < kTolerance) {
					whole.take(vertex);
				}
			}
			Part part{.edges = outer, .whole = whole};
			part.edges.minX += clearWest ? halfPixel : 0.0F;
			part.edges.maxX -= clearEast ? halfPixel : 0.0F;
			part.edges.minY += clearNorth ? halfPixel : 0.0F;
			part.edges.maxY -= clearSouth ? halfPixel : 0.0F;
			parts.push_back(part);
		}
		std::sort(parts.begin(), parts.end(), [](const Part& first, const Part& second) { return first.edges.minX < second.edges.minX; });
		return parts;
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

	const cedar::Color kMaterial{0.8F, 0.4F, 0.2F, 1.0F};

	struct PlanRequest {
		OpeningKind					  kind = OpeningKind::Door;
		std::vector<cedar::Vec2> footprint;
		float						  outlineWidthPixels = 2.0F;
		float						  pixelsPerMeter = 24.0F;
		float						  alpha = 1.0F;
	};

	void appendPlan(const PlanRequest& request, cedar::TessellatedMesh& mesh) {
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
	std::vector<cedar::Vec2> alongX(float widthMeters) {
		return {{0.0F, 0.0F}, {widthMeters, 0.0F}, {widthMeters, kThicknessMeters}, {0.0F, kThicknessMeters}};
	}

	cedar::TessellatedMesh
	planOf(OpeningKind kind, float widthMeters, float outlineWidthPixels, float pixelsPerMeter, float alpha = 1.0F) {
		cedar::TessellatedMesh mesh;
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

	// The bounds of the part painted last: the triangles that share vertices with the mesh's final one.
	Bounds lastPartOf(const cedar::TessellatedMesh& mesh) {
		std::vector<bool> taken(mesh.vertices.size(), false);
		for (std::size_t corner = mesh.indices.size() - 3; corner < mesh.indices.size(); ++corner) {
			taken[mesh.indices[corner]] = true;
		}
		// A part's triangles are appended together, so one pass back from the end reaches all of it.
		for (std::size_t corner = mesh.indices.size(); corner >= 3; corner -= 3) {
			const bool shares = taken[mesh.indices[corner - 3]] || taken[mesh.indices[corner - 2]] || taken[mesh.indices[corner - 1]];
			for (std::size_t vertex = corner - 3; shares && vertex < corner; ++vertex) {
				taken[mesh.indices[vertex]] = true;
			}
		}
		Bounds bounds;
		for (std::size_t index = 0; index < mesh.vertices.size(); ++index) {
			if (taken[index]) {
				bounds.take(mesh.vertices[index]);
			}
		}
		return bounds;
	}

	TEST(OpeningDrawing, DoorAndWindowShapes) {
		const assets::OpeningStyle style = testStyle();
		const cedar::Color	   fill{kMaterial.r, kMaterial.g, kMaterial.b, style.fillAlpha};
		const cedar::Color	   jamb{kMaterial.r * 0.25F, kMaterial.g * 0.25F, kMaterial.b * 0.25F, style.jambAlpha};
		const cedar::Color	   glass{0.1F, 0.2F, 0.3F, 0.7F};
		const cedar::Color	   mullion{kMaterial.r, kMaterial.g, kMaterial.b, style.mullionAlpha};
		const cedar::Color	   outline{kMaterial.r * 0.5F, kMaterial.g * 0.5F, kMaterial.b * 0.5F, style.outlineAlpha};
		constexpr float			   kPixel = 1.0F / 24.0F;

		// A 0.9 m door: the leaf over the whole footprint, one outline round it centred on its edge (two pixels wide,
		// so a pixel either side), a jamb at each end over the whole thickness, and the seam across the middle, in the
		// jamb's colour.
		const cedar::TessellatedMesh door = planOf(OpeningKind::Door, 0.9F, 2.0F, 24.0F);
		ASSERT_EQ(door.colors.size(), door.vertices.size());
		const Bounds leaf = boundsOf(door, fill);
		EXPECT_EQ(leaf.vertices, 4);
		EXPECT_NEAR(leaf.minX, 0.0F, kTolerance);
		EXPECT_NEAR(leaf.maxX, 0.9F, kTolerance);
		EXPECT_NEAR(leaf.minY, 0.0F, kTolerance);
		EXPECT_NEAR(leaf.maxY, kThicknessMeters, kTolerance);
		const std::vector<Part> doorOutline = partsOf(door, outline);
		ASSERT_EQ(doorOutline.size(), 1U);
		EXPECT_NEAR(doorOutline[0].edges.minX, -kPixel, kTolerance);
		EXPECT_NEAR(doorOutline[0].edges.maxX, 0.9F + kPixel, kTolerance);
		EXPECT_NEAR(doorOutline[0].edges.minY, -kPixel, kTolerance);
		EXPECT_NEAR(doorOutline[0].edges.maxY, kThicknessMeters + kPixel, kTolerance);

		const std::vector<Part> jambs = partsOf(door, jamb);
		ASSERT_EQ(jambs.size(), 3U);
		EXPECT_NEAR(jambs[0].edges.minX, 0.0F, kTolerance);
		EXPECT_NEAR(jambs[0].edges.maxX, 0.09F, kTolerance);
		EXPECT_NEAR(jambs[0].edges.minY, 0.0F, kTolerance);
		EXPECT_NEAR(jambs[0].edges.maxY, kThicknessMeters, kTolerance);
		// A jamb is cut hard on the footprint's edge on three sides, under the outline as the leaf is, and nothing of it
		// lies outside the footprint; only its edge over the leaf is a ramp.
		for (const std::size_t end : {std::size_t{0}, std::size_t{2}}) {
			EXPECT_NEAR(jambs[end].whole.minY, 0.0F, kTolerance);
			EXPECT_NEAR(jambs[end].whole.maxY, kThicknessMeters, kTolerance);
		}
		EXPECT_NEAR(jambs[0].whole.minX, 0.0F, kTolerance);
		EXPECT_NEAR(jambs[0].whole.maxX, 0.09F - kPixel / 2.0F, kTolerance);
		EXPECT_NEAR(jambs[2].whole.minX, 0.81F + kPixel / 2.0F, kTolerance);
		EXPECT_NEAR(jambs[2].whole.maxX, 0.9F, kTolerance);
		const Bounds& seam = jambs[1].edges;
		EXPECT_NEAR((seam.minX + seam.maxX) / 2.0F, 0.45F, kTolerance);
		EXPECT_NEAR(seam.minY, 0.0F, kTolerance);
		EXPECT_NEAR(seam.maxY, kThicknessMeters, kTolerance);
		EXPECT_NEAR(jambs[2].edges.minX, 0.81F, kTolerance);
		EXPECT_NEAR(jambs[2].edges.maxX, 0.9F, kTolerance);
		EXPECT_TRUE(partsOf(door, glass).empty());

		// A 0.6 m window: the frame over the whole footprint, the glass in from the jambs and by glassInset across the
		// thickness, one mullion.
		const cedar::TessellatedMesh window = planOf(OpeningKind::Window, 0.6F, 2.0F, 24.0F);
		const Bounds					frame = boundsOf(window, fill);
		EXPECT_NEAR(frame.minX, 0.0F, kTolerance);
		EXPECT_NEAR(frame.maxX, 0.6F, kTolerance);
		EXPECT_NEAR(frame.maxY, kThicknessMeters, kTolerance);
		const std::vector<Part> panes = partsOf(window, glass);
		ASSERT_EQ(panes.size(), 1U);
		EXPECT_NEAR(panes[0].edges.minX, 0.06F, kTolerance);
		EXPECT_NEAR(panes[0].edges.maxX, 0.54F, kTolerance);
		EXPECT_NEAR(panes[0].edges.minY, 0.04F, kTolerance);
		EXPECT_NEAR(panes[0].edges.maxY, 0.16F, kTolerance);
		// Each edge is a ramp a pixel wide centred on it: the pane is whole from half a pixel inside.
		EXPECT_NEAR(panes[0].whole.minX, 0.06F + kPixel / 2.0F, kTolerance);
		EXPECT_NEAR(panes[0].whole.maxX, 0.54F - kPixel / 2.0F, kTolerance);
		EXPECT_NEAR(panes[0].whole.minY, 0.04F + kPixel / 2.0F, kTolerance);
		EXPECT_NEAR(panes[0].whole.maxY, 0.16F - kPixel / 2.0F, kTolerance);
		const std::vector<Part> oneMullion = partsOf(window, mullion);
		ASSERT_EQ(oneMullion.size(), 1U);
		EXPECT_NEAR((oneMullion[0].edges.minX + oneMullion[0].edges.maxX) / 2.0F, 0.3F, kTolerance);
		EXPECT_NEAR(oneMullion[0].edges.minY, 0.04F, kTolerance);
		EXPECT_NEAR(oneMullion[0].edges.maxY, 0.16F, kTolerance);

		// A door's outline is painted last, over the jambs' and the seam's cut ends: the part the mesh ends with is the
		// one that reaches outside the footprint on every side, by its pixel and half a pixel of ramp. A window's glass
		// and mullions end inside the frame and are painted over its outline.
		const float	 outside = 1.5F * kPixel;
		const Bounds lastOfDoor = lastPartOf(door);
		EXPECT_NEAR(lastOfDoor.minX, -outside, kTolerance);
		EXPECT_NEAR(lastOfDoor.maxX, 0.9F + outside, kTolerance);
		EXPECT_NEAR(lastOfDoor.minY, -outside, kTolerance);
		EXPECT_NEAR(lastOfDoor.maxY, kThicknessMeters + outside, kTolerance);
		const Bounds lastOfWindow = lastPartOf(window);
		EXPECT_NEAR(lastOfWindow.minY, 0.04F, kTolerance);
		EXPECT_NEAR(lastOfWindow.maxY, 0.16F, kTolerance);
		EXPECT_TRUE(partsOf(window, jamb).empty());

		// The count is width / 0.7 + 0.5, truncated, and at least one: 2 m gives 3.36, three; 1 m gives 1.93, one;
		// 1.1 m gives 2.07, two; 0.3 m gives 0.93, held at one.
		EXPECT_EQ(partsOf(planOf(OpeningKind::Window, 2.0F, 2.0F, 24.0F), mullion).size(), 3U);
		EXPECT_EQ(partsOf(planOf(OpeningKind::Window, 1.0F, 2.0F, 24.0F), mullion).size(), 1U);
		EXPECT_EQ(partsOf(planOf(OpeningKind::Window, 1.1F, 2.0F, 24.0F), mullion).size(), 2U);
		EXPECT_EQ(partsOf(planOf(OpeningKind::Window, 0.3F, 2.0F, 24.0F), mullion).size(), 1U);

		// The look's alpha scales every part: at 0.5 each vertex is where it was at half its alpha.
		for (const OpeningKind kind : {OpeningKind::Door, OpeningKind::Window}) {
			const cedar::TessellatedMesh whole = planOf(kind, 0.9F, 2.0F, 24.0F);
			const cedar::TessellatedMesh faint = planOf(kind, 0.9F, 2.0F, 24.0F, 0.5F);
			ASSERT_EQ(faint.vertices.size(), whole.vertices.size());
			for (std::size_t index = 0; index < whole.vertices.size(); ++index) {
				EXPECT_EQ(faint.vertices[index], whole.vertices[index]);
				EXPECT_NEAR(faint.colors[index].a, whole.colors[index].a * 0.5F, kTolerance);
			}
		}

		// Whole triangles, each index naming a vertex of the mesh; a second drawing appended to the same mesh indexes
		// only its own vertices.
		cedar::TessellatedMesh both;
		appendPlan({.kind = OpeningKind::Door, .footprint = alongX(0.9F)}, both);
		const std::size_t firstVertices = both.vertices.size();
		const std::size_t firstIndices = both.indices.size();
		appendPlan({.kind = OpeningKind::Window, .footprint = alongX(0.6F)}, both);
		EXPECT_EQ(both.colors.size(), both.vertices.size());
		EXPECT_EQ(both.indices.size() % 3, 0U);
		for (std::size_t index = 0; index < both.indices.size(); ++index) {
			EXPECT_LT(both.indices[index], both.vertices.size());
			if (index >= firstIndices) {
				EXPECT_GE(both.indices[index], firstVertices);
			} else {
				EXPECT_LT(both.indices[index], firstVertices);
			}
		}

		// Turned 90 degrees and starting at a corner of a short side: the jambs and the seam land at the same places
		// along the opening, now down y.
		cedar::TessellatedMesh turned;
		appendPlan(
			{.kind = OpeningKind::Door,
			 .footprint = {{0.0F, 0.0F}, {kThicknessMeters, 0.0F}, {kThicknessMeters, 0.9F}, {0.0F, 0.9F}}},
			turned
		);
		std::vector<Part> turnedJambs = partsOf(turned, jamb);
		ASSERT_EQ(turnedJambs.size(), 3U);
		std::sort(turnedJambs.begin(), turnedJambs.end(), [](const Part& first, const Part& second) {
			return first.edges.minY < second.edges.minY;
		});
		for (std::size_t index = 0; index < jambs.size(); ++index) {
			EXPECT_NEAR(turnedJambs[index].edges.minY, jambs[index].edges.minX, kTolerance);
			EXPECT_NEAR(turnedJambs[index].edges.maxY, jambs[index].edges.maxX, kTolerance);
			EXPECT_NEAR(turnedJambs[index].edges.minX, 0.0F, kTolerance);
			EXPECT_NEAR(turnedJambs[index].edges.maxX, kThicknessMeters, kTolerance);
		}
	}

	TEST(OpeningDrawing, LineWidthsFollowTheDensity) {
		const assets::OpeningStyle style = testStyle();
		const cedar::Color	   jamb{kMaterial.r * 0.25F, kMaterial.g * 0.25F, kMaterial.b * 0.25F, style.jambAlpha};
		const cedar::Color	   mullion{kMaterial.r, kMaterial.g, kMaterial.b, style.mullionAlpha};

		const auto seamWidth = [&](float outlineWidthPixels, float pixelsPerMeter) {
			const std::vector<Part> parts =
				partsOf(planOf(OpeningKind::Door, 0.9F, outlineWidthPixels, pixelsPerMeter), jamb, pixelsPerMeter);
			return parts.size() == 3 ? parts[1].edges.maxX - parts[1].edges.minX : -1.0F;
		};
		const auto mullionWidth = [&](float outlineWidthPixels, float pixelsPerMeter) {
			const std::vector<Part> parts =
				partsOf(planOf(OpeningKind::Window, 0.6F, outlineWidthPixels, pixelsPerMeter), mullion, pixelsPerMeter);
			return parts.size() == 1 ? parts[0].edges.maxX - parts[0].edges.minX : -1.0F;
		};
		// The door's outline is centred on the footprint's edge, so it is its own width taller than the wall is thick. A
		// line thinner than a pixel peaks at its width in pixels of its alpha, its ramps the same pixel wide.
		const auto edgeWidth = [&](float outlineWidthPixels, float pixelsPerMeter) {
			const float				peak = std::min(1.0F, outlineWidthPixels);
			const cedar::Color outline{kMaterial.r * 0.5F, kMaterial.g * 0.5F, kMaterial.b * 0.5F, style.outlineAlpha * peak};
			const std::vector<Part> parts =
				partsOf(planOf(OpeningKind::Door, 0.9F, outlineWidthPixels, pixelsPerMeter), outline, pixelsPerMeter);
			return parts.size() == 1 ? parts[0].edges.maxY - parts[0].edges.minY - kThicknessMeters : -1.0F;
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
