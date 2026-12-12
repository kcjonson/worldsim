#include "world/rendering/OpeningDrawing.h"

#include "world/rendering/ColorShades.h"

#include <assets/StrokeBands.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cstdint>

namespace worldview {

	namespace {

		// Shorter than this on the screen, a line draws nothing, as Primitives::drawLine.
		constexpr float kShortestLinePixels = 0.001F;

		// The most of an elevation's height a window's frame takes above its glass and below it, so glass shows
		// however low the opening is on the screen.
		constexpr float kWidestFrame = 0.3F;

		cedar::Color withAlpha(cedar::Color color, float alpha) {
			return {color.r, color.g, color.b, alpha};
		}

		void appendQuad(const std::array<cedar::Vec2, 4>& corners, cedar::Color color, cedar::TessellatedMesh& mesh) {
			const auto first = static_cast<std::uint16_t>(mesh.vertices.size());
			for (const cedar::Vec2 corner : corners) {
				mesh.vertices.push_back(corner);
				mesh.colors.push_back(color);
			}
			for (const std::uint16_t offset : {0, 1, 2, 0, 2, 3}) {
				mesh.indices.push_back(static_cast<std::uint16_t>(first + offset));
			}
		}

		// A butt-ended band centred on the line, as Primitives::drawLine draws one, its two long edges feathered a pixel.
		void appendLine(
			cedar::Vec2		   start,
			cedar::Vec2		   end,
			float					   widthMeters,
			float					   pixelsPerMeter,
			cedar::Color		   color,
			cedar::TessellatedMesh& mesh
		) {
			if (glm::length(end - start) * pixelsPerMeter < kShortestLinePixels) {
				return;
			}
			assets::appendFeatheredLine(start, end, color, widthMeters, 1.0F / pixelsPerMeter, mesh);
		}

		// One opening drawing over a parallelogram, each point of it a fraction along the wall from `corner` and a
		// fraction across the wall (the plan drawing) or up its face (the elevation), both 0 to 1.
		struct Layout {
			/// The parallelogram's four corners in order round it, the first the frame's corner.
			std::array<cedar::Vec2, 4> whole{};
			cedar::Vec2 corner{0.0F};
			cedar::Vec2 along{0.0F};
			cedar::Vec2 across{0.0F};
			/// How far in from the frame's two long edges the glass starts, as a fraction of `across`.
			float glassInset = 0.0F;
			/// Every colour is multiplied by it: a face's tone, 1 on a top.
			float tone = 1.0F;
			/// The outline lies wholly inside the parallelogram, its outer edge on it, where what is round the
			/// drawing is not its own: on a face. Centred on the edge otherwise.
			bool outlineInside = false;
		};

		void appendParts(const Layout& layout, const OpeningLook& look, const assets::OpeningStyle& style, float pixelsPerMeter, cedar::TessellatedMesh& mesh);

	} // namespace

	void appendOpeningPlan(const OpeningPlanArgs& args, cedar::TessellatedMesh& mesh) {
		if (args.footprint.size() != 4 || !(args.pixelsPerMeter > 0.0F)) {
			return;
		}
		// Along the wall is the footprint's longer side, so every part is laid out the same whichever way the wall
		// runs.
		const cedar::Vec2 corner = args.footprint[0];
		const cedar::Vec2 firstSide = args.footprint[1] - corner;
		const cedar::Vec2 lastSide = args.footprint[3] - corner;
		const bool		  firstIsAlong = glm::dot(firstSide, firstSide) >= glm::dot(lastSide, lastSide);
		appendParts(
			{.whole = {args.footprint[0], args.footprint[1], args.footprint[2], args.footprint[3]},
			 .corner = corner,
			 .along = firstIsAlong ? firstSide : lastSide,
			 .across = firstIsAlong ? lastSide : firstSide,
			 .glassInset = args.style.glassInset},
			args.look,
			args.style,
			args.pixelsPerMeter,
			mesh
		);
	}

	void appendOpeningElevation(const OpeningElevationArgs& args, cedar::TessellatedMesh& mesh) {
		const cedar::Vec2 along = args.face[1] - args.face[0];
		const cedar::Vec2 up = args.face[3] - args.face[0];
		const float		  width = glm::length(along);
		const float		  height = glm::length(up);
		if (!(args.pixelsPerMeter > 0.0F) || !(width > 0.0F) || !(height > 0.0F)) {
			return;
		}
		// A window's frame is as wide above and below its glass as at its sides.
		const float frame = std::min(args.style.jambWidth * width / height, kWidestFrame);
		appendParts(
			{.whole = args.face, .corner = args.face[0], .along = along, .across = up, .glassInset = frame, .tone = args.tone, .outlineInside = true},
			args.look,
			args.style,
			args.pixelsPerMeter,
			mesh
		);
	}

	namespace {

		void appendParts(const Layout& layout, const OpeningLook& look, const assets::OpeningStyle& style, float pixelsPerMeter, cedar::TessellatedMesh& mesh) {
			const float				metersPerPixel = 1.0F / pixelsPerMeter;
			const cedar::Vec2		corner = layout.corner;
			const cedar::Vec2		along = layout.along;
			const cedar::Vec2		across = layout.across;
			const cedar::Color		frameColor = darken(look.color, layout.tone);
			const auto				point = [&](float alongFraction, float acrossFraction) -> cedar::Vec2 {
				 return corner + along * alongFraction + across * acrossFraction;
			};

			const std::array<cedar::Vec2, 4>& whole = layout.whole;
			const cedar::Color				  outline = withAlpha(darken(frameColor, style.outlineDarken), style.outlineAlpha * look.alpha);
			const float							  outlineWidthMeters = look.outlineWidthPixels * metersPerPixel;
			const float							  detailLineWidthMeters = std::max(1.0F, look.outlineWidthPixels) * metersPerPixel;
			std::array<cedar::Vec2, 4>			  outlineRing = whole;
			if (layout.outlineInside) {
				const float alongInset = std::min(0.5F * outlineWidthMeters / glm::length(along), 0.5F);
				const float acrossInset = std::min(0.5F * outlineWidthMeters / glm::length(across), 0.5F);
				outlineRing = {
					point(alongInset, acrossInset),
					point(1.0F - alongInset, acrossInset),
					point(1.0F - alongInset, 1.0F - acrossInset),
					point(alongInset, 1.0F - acrossInset),
				};
			}

			// The leaf or frame is cut hard on the footprint, under the outline's centre: the outline's own ramps are the
			// edge the eye sees (walls-with-height 7.9). It is appended after every part that ends on the footprint's edge.
			appendQuad(whole, withAlpha(frameColor, style.fillAlpha * look.alpha), mesh);

			const float jamb = style.jambWidth;
			if (look.kind == OpeningKind::Window) {
				assets::appendFeatheredClosedStroke(outlineRing, outline, outlineWidthMeters, metersPerPixel, mesh);
				const float glassInset = layout.glassInset;
				const cedar::Color glass = darken(cedar::Color{style.glassColor.r, style.glassColor.g, style.glassColor.b, style.glassColor.a}, layout.tone);
				// The glass lies inside the frame on every side, so each of its edges is a ramp over the frame, and over the
				// outline's inner ramp where the inset is under the outline's reach.
				assets::appendFeatheredRectangle(
					point(jamb, glassInset),
					along * (1.0F - 2.0F * jamb),
					across * (1.0F - 2.0F * glassInset),
					withAlpha(glass, glass.a * look.alpha),
					metersPerPixel,
					mesh
				);
				// About one mullion every mullionSpacingMeters of the window's width, so the panes hold at every zoom.
				const float widthMeters = glm::length(along);
				const int	mullions = std::max(1, static_cast<int>(widthMeters / style.mullionSpacingMeters + 0.5F));
				const cedar::Color mullionColor = withAlpha(frameColor, style.mullionAlpha * look.alpha);
				for (int mullion = 1; mullion <= mullions; ++mullion) {
					const float alongFraction = jamb + (1.0F - 2.0F * jamb) * static_cast<float>(mullion) / static_cast<float>(mullions + 1);
					appendLine(
						point(alongFraction, glassInset), point(alongFraction, 1.0F - glassInset), detailLineWidthMeters, pixelsPerMeter, mullionColor, mesh
					);
				}
				return;
			}

			const cedar::Color jambColor = withAlpha(darken(frameColor, style.jambDarken), style.jambAlpha * look.alpha);
			// A jamb lies against the footprint's edge on three sides, where it is cut hard under the outline as the leaf
			// is; only its edge over the leaf is a ramp. The seam's square ends lie under the outline too, so the outline
			// is painted over all three.
			assets::appendFeatheredSideBand(point(0.0F, 0.0F), across, along * jamb, jambColor, metersPerPixel, mesh);
			assets::appendFeatheredSideBand(point(1.0F, 0.0F), across, along * -jamb, jambColor, metersPerPixel, mesh);
			appendLine(point(0.5F, 0.0F), point(0.5F, 1.0F), detailLineWidthMeters, pixelsPerMeter, jambColor, mesh);
			assets::appendFeatheredClosedStroke(outlineRing, outline, outlineWidthMeters, metersPerPixel, mesh);
		}

	} // namespace

} // namespace worldview
