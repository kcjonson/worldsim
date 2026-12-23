#include "assets/SimpleSvg.h"

#include "assets/CheckedSvg.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <utility>

namespace assets {

	namespace {

		constexpr float kCurveToleranceUnits = 0.5F;

		constexpr SvgLimits kLimits{
			.low = {-kFarthestSimpleSvgUnits, -kFarthestSimpleSvgUnits},
			.high = {kFarthestSimpleSvgUnits, kFarthestSimpleSvgUnits},
			.widestStroke = kFarthestSimpleSvgUnits,
			.mostVertices = kMostSimpleSvgVertices,
		};

		struct Extent {
			glm::vec2 low{std::numeric_limits<float>::max()};
			glm::vec2 high{std::numeric_limits<float>::lowest()};
		};

		Extent extentOf(const std::vector<cedar::LoadedSVGShape>& shapes) {
			Extent extent;
			for (const cedar::LoadedSVGShape& shape : shapes) {
				for (const cedar::VectorPath& path : shape.paths) {
					for (const cedar::Vec2& vertex : path.vertices) {
						extent.low = {std::min(extent.low.x, vertex.x), std::min(extent.low.y, vertex.y)};
						extent.high = {std::max(extent.high.x, vertex.x), std::max(extent.high.y, vertex.y)};
					}
				}
			}
			return extent;
		}

		SvgMeterFrame frameOf(const Extent& extent, float worldHeight) {
			const float svgHeight = extent.high.y - extent.low.y;
			if (svgHeight <= 0.001F) {
				return {};
			}
			return {
				.valid = true,
				.scaleFactor = worldHeight / svgHeight,
				.center = {(extent.low.x + extent.high.x) * 0.5F, (extent.low.y + extent.high.y) * 0.5F},
			};
		}

		/// How far from the pivot the drawing reaches, its strokes included; not finite when its scale isn't.
		float reachMeters(const std::vector<cedar::LoadedSVGShape>& shapes, const Extent& extent, const SvgMeterFrame& frame) {
			float widestStroke = 0.0F;
			for (const cedar::LoadedSVGShape& shape : shapes) {
				widestStroke = std::max(widestStroke, shape.hasStroke ? shape.strokeWidth : 0.0F);
			}
			const glm::vec2 low = frame.toPivotMeters(extent.low);
			const glm::vec2 high = frame.toPivotMeters(extent.high);
			const float		x = std::max(std::abs(low.x), std::abs(high.x));
			const float		y = std::max(std::abs(low.y), std::abs(high.y));
			return std::sqrt(x * x + y * y) + widestStroke * 0.5F * std::abs(frame.scaleFactor);
		}

		std::string problemOf(SimpleSvg& svg, const std::filesystem::path& file, float worldHeight) {
			std::ifstream in(file, std::ios::binary);
			if (!in) {
				return "can't be read";
			}
			const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
			if (std::optional<std::string> problem = parseSvg(std::as_bytes(std::span(bytes)), svg.document); problem.has_value()) {
				return std::move(*problem);
			}
			BoundedSvg bounded = loadBoundedSvg({.svg = bytes, .curveTolerance = kCurveToleranceUnits, .name = file.string(), .limits = kLimits});
			if (bounded.pastLimits.has_value()) {
				return "has " + *bounded.pastLimits;
			}
			if (bounded.shapes.empty()) {
				return "draws no shapes";
			}
			svg.shapes = std::move(bounded.shapes);
			const Extent extent = extentOf(svg.shapes);
			svg.frame = frameOf(extent, worldHeight);
			if (const float reach = reachMeters(svg.shapes, extent, svg.frame); !(reach <= kFarthestSimpleSvgMeters)) {
				return "reaches " + std::to_string(reach) + " m from its pivot at a worldHeight of " + std::to_string(worldHeight) +
					   " m, past the " + std::to_string(static_cast<int>(kFarthestSimpleSvgMeters)) + " m a drawing may";
			}
			const double within = std::max({std::abs(extent.low.x), std::abs(extent.low.y), std::abs(extent.high.x), std::abs(extent.high.y)});
			for (const cedar::LoadedSVGShape& shape : svg.shapes) {
				const std::string element = shape.id.empty() ? "a shape with no id" : "the shape '" + shape.id + "'";
				if (const std::optional<std::string> gradient = gradientProblem(shape, within, element); gradient.has_value()) {
					return "has " + *gradient;
				}
			}
			return {};
		}

	} // namespace

	SimpleSvg readSimpleSvg(const std::filesystem::path& file, float worldHeight) {
		SimpleSvg svg;
		svg.problem = problemOf(svg, file, worldHeight);
		return svg;
	}

} // namespace assets
