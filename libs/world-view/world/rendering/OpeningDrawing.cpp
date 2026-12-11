#include "world/rendering/OpeningDrawing.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cstdint>

namespace worldview {

	namespace {

		// Shorter than this on the screen, a line draws nothing, as Primitives::drawLine.
		constexpr float kShortestLinePixels = 0.001F;

		Foundation::Color withAlpha(Foundation::Color color, float alpha) {
			return {color.r, color.g, color.b, alpha};
		}

		Foundation::Color darken(Foundation::Color color, float factor) {
			return {
				std::clamp(color.r * factor, 0.0F, 1.0F),
				std::clamp(color.g * factor, 0.0F, 1.0F),
				std::clamp(color.b * factor, 0.0F, 1.0F),
				color.a,
			};
		}

		void appendQuad(const std::array<Foundation::Vec2, 4>& corners, Foundation::Color color, renderer::TessellatedMesh& mesh) {
			const auto first = static_cast<std::uint16_t>(mesh.vertices.size());
			for (const Foundation::Vec2 corner : corners) {
				mesh.vertices.push_back(corner);
				mesh.colors.push_back(color);
			}
			for (const std::uint16_t offset : {0, 1, 2, 0, 2, 3}) {
				mesh.indices.push_back(static_cast<std::uint16_t>(first + offset));
			}
		}

		// A butt-ended band centred on the line, as Primitives::drawLine draws one.
		void appendLine(
			Foundation::Vec2		   start,
			Foundation::Vec2		   end,
			float					   widthMeters,
			float					   pixelsPerMeter,
			Foundation::Color		   color,
			renderer::TessellatedMesh& mesh
		) {
			const Foundation::Vec2 direction = end - start;
			const float			   length = glm::length(direction);
			if (length * pixelsPerMeter < kShortestLinePixels || widthMeters <= 0.0F) {
				return;
			}
			const Foundation::Vec2 offset = Foundation::Vec2{-direction.y, direction.x} / length * (widthMeters * 0.5F);
			appendQuad({start - offset, start + offset, end + offset, end - offset}, color, mesh);
		}

	} // namespace

	void appendOpeningPlan(const OpeningPlanArgs& args, renderer::TessellatedMesh& mesh) {
		if (args.footprint.size() != 4 || !(args.pixelsPerMeter > 0.0F)) {
			return;
		}
		const OpeningLook&			 look = args.look;
		const assets::OpeningStyle& style = args.style;
		const float					 metersPerPixel = 1.0F / args.pixelsPerMeter;

		// A frame from the first corner: u runs along the wall (the footprint's longer side), v across it, both 0 to 1,
		// so every part is laid out the same whichever way the wall runs.
		const Foundation::Vec2 corner = args.footprint[0];
		const Foundation::Vec2 firstSide = args.footprint[1] - corner;
		const Foundation::Vec2 lastSide = args.footprint[3] - corner;
		const bool			   firstIsAlong = glm::dot(firstSide, firstSide) >= glm::dot(lastSide, lastSide);
		const Foundation::Vec2 along = firstIsAlong ? firstSide : lastSide;
		const Foundation::Vec2 across = firstIsAlong ? lastSide : firstSide;
		const auto			   point = [&](float u, float v) -> Foundation::Vec2 {
			  return corner + along * u + across * v;
		};
		const auto quad = [&](float uFrom, float uTo, float vFrom, float vTo) -> std::array<Foundation::Vec2, 4> {
			return {point(uFrom, vFrom), point(uTo, vFrom), point(uTo, vTo), point(uFrom, vTo)};
		};

		const std::array<Foundation::Vec2, 4> whole{args.footprint[0], args.footprint[1], args.footprint[2], args.footprint[3]};
		const Foundation::Color				  outline = withAlpha(darken(look.color, style.outlineDarken), style.outlineAlpha * look.alpha);
		const float							  outlineWidthMeters = look.outlineWidthPixels * metersPerPixel;
		const float							  detailLineWidthMeters = std::max(1.0F, look.outlineWidthPixels) * metersPerPixel;

		appendQuad(whole, withAlpha(look.color, style.fillAlpha * look.alpha), mesh);
		for (std::size_t index = 0; index < whole.size(); ++index) {
			appendLine(whole[index], whole[(index + 1) % whole.size()], outlineWidthMeters, args.pixelsPerMeter, outline, mesh);
		}

		const float jamb = style.jambWidth;
		if (look.kind == OpeningKind::Window) {
			const float glassInset = style.glassInset;
			appendQuad(
				quad(jamb, 1.0F - jamb, glassInset, 1.0F - glassInset),
				Foundation::Color{style.glassColor.r, style.glassColor.g, style.glassColor.b, style.glassColor.a * look.alpha},
				mesh
			);
			// About one mullion every mullionSpacingMeters of the window's width, so the panes hold at every zoom.
			const float widthMeters = glm::length(along);
			const int	mullions = std::max(1, static_cast<int>(widthMeters / style.mullionSpacingMeters + 0.5F));
			const Foundation::Color mullionColor = withAlpha(look.color, style.mullionAlpha * look.alpha);
			for (int mullion = 1; mullion <= mullions; ++mullion) {
				const float u = jamb + (1.0F - 2.0F * jamb) * static_cast<float>(mullion) / static_cast<float>(mullions + 1);
				appendLine(point(u, glassInset), point(u, 1.0F - glassInset), detailLineWidthMeters, args.pixelsPerMeter, mullionColor, mesh);
			}
			return;
		}

		const Foundation::Color jambColor = withAlpha(darken(look.color, style.jambDarken), style.jambAlpha * look.alpha);
		appendQuad(quad(0.0F, jamb, 0.0F, 1.0F), jambColor, mesh);
		appendQuad(quad(1.0F - jamb, 1.0F, 0.0F, 1.0F), jambColor, mesh);
		appendLine(point(0.5F, 0.0F), point(0.5F, 1.0F), detailLineWidthMeters, args.pixelsPerMeter, jambColor, mesh);
	}

} // namespace worldview
