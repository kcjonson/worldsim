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

	} // namespace

	void appendOpeningPlan(const OpeningPlanArgs& args, cedar::TessellatedMesh& mesh) {
		if (args.footprint.size() != 4 || !(args.pixelsPerMeter > 0.0F)) {
			return;
		}
		const OpeningLook&			 look = args.look;
		const assets::OpeningStyle& style = args.style;
		const float					 metersPerPixel = 1.0F / args.pixelsPerMeter;

		// A frame from the first corner: u runs along the wall (the footprint's longer side), v across it, both 0 to 1,
		// so every part is laid out the same whichever way the wall runs.
		const cedar::Vec2 corner = args.footprint[0];
		const cedar::Vec2 firstSide = args.footprint[1] - corner;
		const cedar::Vec2 lastSide = args.footprint[3] - corner;
		const bool			   firstIsAlong = glm::dot(firstSide, firstSide) >= glm::dot(lastSide, lastSide);
		const cedar::Vec2 along = firstIsAlong ? firstSide : lastSide;
		const cedar::Vec2 across = firstIsAlong ? lastSide : firstSide;
		const auto			   point = [&](float u, float v) -> cedar::Vec2 {
			  return corner + along * u + across * v;
		};

		const std::array<cedar::Vec2, 4> whole{args.footprint[0], args.footprint[1], args.footprint[2], args.footprint[3]};
		const cedar::Color				  outline = withAlpha(darken(look.color, style.outlineDarken), style.outlineAlpha * look.alpha);
		const float							  outlineWidthMeters = look.outlineWidthPixels * metersPerPixel;
		const float							  detailLineWidthMeters = std::max(1.0F, look.outlineWidthPixels) * metersPerPixel;

		// The leaf or frame is cut hard on the footprint, under the outline's centre: the outline's own ramps are the
		// edge the eye sees (walls-with-height 7.9). It is appended after every part that ends on the footprint's edge.
		appendQuad(whole, withAlpha(look.color, style.fillAlpha * look.alpha), mesh);

		const float jamb = style.jambWidth;
		if (look.kind == OpeningKind::Window) {
			assets::appendFeatheredClosedStroke(whole, outline, outlineWidthMeters, metersPerPixel, mesh);
			const float glassInset = style.glassInset;
			// The glass lies inside the frame on every side, so each of its edges is a ramp over the frame, and over the
			// outline's inner ramp where the inset is under the outline's reach.
			assets::appendFeatheredRectangle(
				point(jamb, glassInset),
				along * (1.0F - 2.0F * jamb),
				across * (1.0F - 2.0F * glassInset),
				cedar::Color{style.glassColor.r, style.glassColor.g, style.glassColor.b, style.glassColor.a * look.alpha},
				metersPerPixel,
				mesh
			);
			// About one mullion every mullionSpacingMeters of the window's width, so the panes hold at every zoom.
			const float widthMeters = glm::length(along);
			const int	mullions = std::max(1, static_cast<int>(widthMeters / style.mullionSpacingMeters + 0.5F));
			const cedar::Color mullionColor = withAlpha(look.color, style.mullionAlpha * look.alpha);
			for (int mullion = 1; mullion <= mullions; ++mullion) {
				const float u = jamb + (1.0F - 2.0F * jamb) * static_cast<float>(mullion) / static_cast<float>(mullions + 1);
				appendLine(point(u, glassInset), point(u, 1.0F - glassInset), detailLineWidthMeters, args.pixelsPerMeter, mullionColor, mesh);
			}
			return;
		}

		const cedar::Color jambColor = withAlpha(darken(look.color, style.jambDarken), style.jambAlpha * look.alpha);
		// A jamb lies against the footprint's edge on three sides, where it is cut hard under the outline as the leaf
		// is; only its edge over the leaf is a ramp. The seam's square ends lie under the outline too, so the outline
		// is painted over all three.
		assets::appendFeatheredSideBand(point(0.0F, 0.0F), across, along * jamb, jambColor, metersPerPixel, mesh);
		assets::appendFeatheredSideBand(point(1.0F, 0.0F), across, along * -jamb, jambColor, metersPerPixel, mesh);
		appendLine(point(0.5F, 0.0F), point(0.5F, 1.0F), detailLineWidthMeters, args.pixelsPerMeter, jambColor, mesh);
		assets::appendFeatheredClosedStroke(whole, outline, outlineWidthMeters, metersPerPixel, mesh);
	}

} // namespace worldview
