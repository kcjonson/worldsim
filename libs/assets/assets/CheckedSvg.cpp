#include "assets/CheckedSvg.h"

#include <glm/vec2.hpp>
#include <pugixml.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// The game reads a drawing as NanoSVG does, to check it before cedar's loadSVG flattens it. cedar's NanoSVG is compiled
// into its renderer and not exported, so this file compiles its own from the same vcpkg header, as C++ in an anonymous
// namespace: nothing of it links outside this file.
#define NANOSVG_CPLUSPLUS
#define NANOSVG_IMPLEMENTATION
namespace {
#include <nanosvg.h>
} // namespace

#include <algorithm>
#include <iterator>
#include <utility>

namespace assets {

	namespace {

		/// How many points cedar's flattenCubicBezier makes of a cubic, mirroring Bezier.cpp at the pinned cedar tag step for
		/// step (its flatness test, its subdivision, its depth of 16), counting instead of storing, and stopping once past
		/// `budget`.
		struct Cubic {
			glm::vec2 start;
			glm::vec2 first;
			glm::vec2 second;
			glm::vec2 end;
		};

		float distanceToLine(glm::vec2 point, glm::vec2 lineStart, glm::vec2 lineEnd) {
			const glm::vec2 line = lineEnd - lineStart;
			const float		lengthSquared = line.x * line.x + line.y * line.y;
			if (lengthSquared < 1e-10F) {
				const glm::vec2 apart = point - lineStart;
				return std::sqrt(apart.x * apart.x + apart.y * apart.y);
			}
			const glm::vec2 toPoint = point - lineStart;
			return std::abs(line.x * toPoint.y - line.y * toPoint.x) / std::sqrt(lengthSquared);
		}

		std::size_t flattenedPoints(const Cubic& curve, float tolerance, int depth, std::size_t budget) {
			constexpr int kDeepest = 16;
			if (depth >= kDeepest ||
				std::max(distanceToLine(curve.first, curve.start, curve.end), distanceToLine(curve.second, curve.start, curve.end)) <= tolerance) {
				return 1;
			}
			const glm::vec2	  firstMiddle = (curve.start + curve.first) * 0.5F;
			const glm::vec2	  controlMiddle = (curve.first + curve.second) * 0.5F;
			const glm::vec2	  lastMiddle = (curve.second + curve.end) * 0.5F;
			const glm::vec2	  leftControl = (firstMiddle + controlMiddle) * 0.5F;
			const glm::vec2	  rightControl = (controlMiddle + lastMiddle) * 0.5F;
			const glm::vec2	  middle = (leftControl + rightControl) * 0.5F;
			const std::size_t left = flattenedPoints({curve.start, firstMiddle, leftControl, middle}, tolerance, depth + 1, budget);
			if (left > budget) {
				return left;
			}
			return left + flattenedPoints({middle, rightControl, lastMiddle, curve.end}, tolerance, depth + 1, budget - left);
		}

		struct ParsedImage {
			NSVGimage* image = nullptr;
			~ParsedImage() { nsvgDelete(image); }
		};

		std::string number(float value) {
			std::array<char, 32> buffer{};
			std::snprintf(buffer.data(), buffer.size(), "%g", static_cast<double>(value));
			return buffer.data();
		}

		/// The drawing as NanoSVG reads it, which is what loadSVG flattens, against the limits; the first thing past them.
		/// `vertices` is how many the whole drawing tessellates into at most, crossings aside.
		std::optional<std::string> pastLimits(std::string text, float tolerance, const SvgLimits& limits, std::size_t& vertices) {
			// NanoSVG parses in place, so it gets its own copy.
			const ParsedImage parsed{nsvgParse(text.data(), "px", 96.0F)};
			if (parsed.image == nullptr) {
				return std::nullopt; // loadSVG reports it
			}
			std::size_t points = 0;
			for (const NSVGshape* shape = parsed.image->shapes; shape != nullptr; shape = shape->next) {
				const bool stroked = shape->stroke.type != NSVG_PAINT_NONE && shape->strokeWidth > 0.0F;
				// What appendShapeMesh puts in the one mesh it builds of the shape, as far as it can be counted before: the fill's
				// flattened points, and a centroid for a gradient fill of one subpath, which fans from it; then each subpath's
				// stroke band at its own bound, 4 vertices a segment and 3 a join. What an outline crossing itself adds is counted
				// once it is flattened (tangled).
				const bool	 gradientFill = shape->fill.type == NSVG_PAINT_LINEAR_GRADIENT || shape->fill.type == NSVG_PAINT_RADIAL_GRADIENT;
				std::size_t shapeVertices = gradientFill && shape->paths != nullptr && shape->paths->next == nullptr ? 1 : 0;
				if (shape->stroke.type != NSVG_PAINT_NONE && !(std::abs(shape->strokeWidth) <= limits.widestStroke)) {
					return "a stroke " + number(shape->strokeWidth) + " units wide, past the widest it may be, " + number(limits.widestStroke);
				}
				for (const NSVGpath* path = shape->paths; path != nullptr; path = path->next) {
					for (int index = 0; index < path->npts; ++index) {
						const float x = path->pts[index * 2];
						const float y = path->pts[index * 2 + 1];
						if (!(x >= limits.low[0] && x <= limits.high[0] && y >= limits.low[1] && y <= limits.high[1])) {
							return "a point at (" + number(x) + ", " + number(y) + ") units from its corner, outside (" + number(limits.low[0]) +
								   ", " + number(limits.low[1]) + ") to (" + number(limits.high[0]) + ", " + number(limits.high[1]) + ")";
						}
					}
					// As loadSVG counts them: no path under one segment, its start, each segment's points, and a closed one's
					// last point dropped as the first again.
					if (path->npts < 4) {
						continue;
					}
					std::size_t pathPoints = path->closed != 0 ? 0 : 1;
					for (int segment = 0; segment + 3 < path->npts; segment += 3) {
						const float* at = &path->pts[segment * 2];
						pathPoints += flattenedPoints(
							{{at[0], at[1]}, {at[2], at[3]}, {at[4], at[5]}, {at[6], at[7]}}, tolerance, 0, limits.mostPoints - std::min(points + pathPoints, limits.mostPoints)
						);
						if (points + pathPoints > limits.mostPoints) {
							return "curves that flatten into more than " + std::to_string(limits.mostPoints) + " points";
						}
					}
					points += pathPoints;
					shapeVertices += pathPoints;
					if (stroked && pathPoints >= 2) {
						const std::size_t segments = path->closed != 0 ? pathPoints : pathPoints - 1;
						const std::size_t joins = path->closed != 0 ? pathPoints : pathPoints - 2;
						shapeVertices += segments * 4 + joins * 3;
					}
				}
				if (shapeVertices > limits.mostShapeVertices) {
					return "a shape that tessellates into up to " + std::to_string(shapeVertices) + " vertices, past the " +
						   std::to_string(limits.mostShapeVertices) + " one shape's mesh holds, so it would be dropped; split it into smaller shapes";
				}
				vertices += shapeVertices;
				if (vertices > limits.mostVertices) {
					return "shapes that tessellate into more than " + std::to_string(limits.mostVertices) + " vertices, the most its one mesh holds";
				}
			}
			return std::nullopt;
		}

		/// How many pairs of a filled shape's edges cross, counting no further than `most`. The sweep that fills it keeps a
		/// vertex, and splits both edges, at each.
		std::size_t crossings(const cedar::LoadedSVGShape& shape, std::size_t most) {
			struct Edge {
				cedar::Vec2 start; ///< the end further left
				cedar::Vec2 end;
			};
			std::vector<Edge> edges;
			for (const cedar::VectorPath& path : shape.paths) {
				const std::size_t count = path.vertices.size();
				for (std::size_t index = 0; count >= 3 && index < count; ++index) {
					Edge edge{path.vertices[index], path.vertices[(index + 1) % count]};
					if (edge.end.x < edge.start.x) {
						std::swap(edge.start, edge.end);
					}
					edges.push_back(edge);
				}
			}
			std::ranges::sort(edges, {}, [](const Edge& edge) { return edge.start.x; });
			const auto side = [](const Edge& edge, const cedar::Vec2& point) {
				return (static_cast<double>(edge.end.x) - edge.start.x) * (static_cast<double>(point.y) - edge.start.y) -
					   (static_cast<double>(edge.end.y) - edge.start.y) * (static_cast<double>(point.x) - edge.start.x);
			};
			std::size_t found = 0;
			for (std::size_t first = 0; first < edges.size(); ++first) {
				const Edge& one = edges[first];
				const auto [low, high] = std::minmax(one.start.y, one.end.y);
				for (std::size_t second = first + 1; second < edges.size() && edges[second].start.x <= one.end.x; ++second) {
					const Edge& other = edges[second];
					if (std::max(other.start.y, other.end.y) < low || std::min(other.start.y, other.end.y) > high) {
						continue;
					}
					if (side(one, other.start) * side(one, other.end) < 0.0 && side(other, one.start) * side(other, one.end) < 0.0 && ++found > most) {
						return found;
					}
				}
			}
			return found;
		}

		/// The first shape whose crossings take it past the limits, the drawing holding `vertices` without them.
		std::optional<std::string> tangled(const std::vector<cedar::LoadedSVGShape>& shapes, const SvgLimits& limits, std::size_t vertices) {
			for (const cedar::LoadedSVGShape& shape : shapes) {
				if (!shape.hasFill) {
					continue;
				}
				std::size_t points = 0;
				for (const cedar::VectorPath& path : shape.paths) {
					points += path.vertices.size();
				}
				const std::size_t room = std::min(limits.mostShapeVertices - std::min(points, limits.mostShapeVertices), limits.mostVertices - vertices);
				const std::size_t crossed = crossings(shape, room);
				if (crossed > room) {
					return "an outline of " + std::to_string(points) + " points that crosses itself more than " + std::to_string(room) +
						   " times, each a vertex more than its mesh holds; draw it without the crossings";
				}
				vertices += crossed;
			}
			return std::nullopt;
		}

	} // namespace

	std::optional<std::string> parseSvg(std::span<const std::byte> text, pugi::xml_document& document) {
		const pugi::xml_parse_result parsed = document.load_buffer(text.data(), text.size());
		if (!parsed) {
			return std::string("not well-formed XML: ") + parsed.description() + ", at byte " + std::to_string(parsed.offset);
		}
		const pugi::xml_node root = document.document_element();
		if (std::string_view(root.name()) != "svg") {
			return "no <svg> root element";
		}
		if (svgNestingDepth(root) > kDeepestSvgNesting) {
			return "elements nest more than " + std::to_string(kDeepestSvgNesting) + " deep";
		}
		return std::nullopt;
	}

	std::size_t svgNestingDepth(const pugi::xml_node& root) {
		std::size_t deepest = 0;
		std::size_t depth = 0;
		// Down to the first child, else across to the next sibling, else back up until one has a next sibling.
		for (pugi::xml_node node = root; node;) {
			if (node.type() == pugi::node_element) {
				deepest = std::max(deepest, depth + 1);
			}
			if (node.first_child()) {
				node = node.first_child();
				++depth;
				continue;
			}
			while (node && node != root && !node.next_sibling()) {
				node = node.parent();
				--depth;
			}
			node = node == root ? pugi::xml_node() : node.next_sibling();
		}
		return deepest;
	}

	BoundedSvg loadBoundedSvg(const BoundedSvgArgs& args) {
		BoundedSvg out;
		std::size_t vertices = 0;
		out.pastLimits = pastLimits(std::string(args.svg), args.curveTolerance, args.limits, vertices);
		if (out.pastLimits.has_value()) {
			return out;
		}
		static_cast<void>(cedar::loadSVG(std::as_bytes(std::span(args.svg)), args.curveTolerance, out.shapes, args.name)); // false is no shapes
		out.pastLimits = tangled(out.shapes, args.limits, vertices);
		if (out.pastLimits.has_value()) {
			out.shapes.clear();
		}
		return out;
	}

	std::optional<std::string> gradientProblem(const cedar::LoadedSVGShape& shape, double within, const std::string& element) {
		if (shape.gradient.type == cedar::GradientFill::Type::None) {
			return std::nullopt;
		}
		const float(&xform)[6] = shape.gradient.xform;
		if (!std::all_of(std::begin(xform), std::end(xform), [](float value) { return std::isfinite(value); })) {
			return "a gradient on " + element + " whose transform isn't finite: its start and end coincide, or one is past a float's range";
		}
		const auto reach = [&](float along, float across, float offset) {
			return (std::abs(static_cast<double>(along)) + std::abs(static_cast<double>(across))) * within + std::abs(static_cast<double>(offset));
		};
		const double largest = std::max(reach(xform[0], xform[2], xform[4]), reach(xform[1], xform[3], xform[5]));
		if (largest > static_cast<double>(kLargestGradientCoordinate)) {
			return "a gradient on " + element + " whose coordinate (0 at its start, 1 at its end) reaches " + number(static_cast<float>(largest)) +
				   " within the drawing's reach, past " + number(kLargestGradientCoordinate) + "; its start and end are too close for its colours to show";
		}
		return std::nullopt;
	}

} // namespace assets
