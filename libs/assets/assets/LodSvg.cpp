#include "assets/LodSvg.h"

#include <glm/vec2.hpp>
#include <pugixml.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// The game reads a parts drawing as NanoSVG does, to check it before salal's loadSVG flattens it. salal's NanoSVG is
// compiled into its renderer and not exported (the engine-side fix is tracked against salal), so this file compiles
// its own from the same vcpkg header, as C++ in an anonymous namespace: nothing of it links outside this file.
#define NANOSVG_CPLUSPLUS
#define NANOSVG_IMPLEMENTATION
namespace {
#include <nanosvg.h>
} // namespace

#include <algorithm>
#include <charconv>
#include <limits>
#include <system_error>

namespace assets {

	namespace {

		// The elements NanoSVG draws, each into one shape at most.
		constexpr std::array<std::string_view, 7> kDrawables = {"path", "rect", "circle", "ellipse", "line", "polyline", "polygon"};

		bool isSpace(char character) {
			return character == ' ' || character == '\t' || character == '\n' || character == '\r';
		}

		bool isDigit(char character) {
			return character >= '0' && character <= '9';
		}

		/// How many points salal's flattenCubicBezier makes of a cubic, mirroring Bezier.cpp at the pinned salal tag step for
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
		std::optional<std::string> pastLimits(std::string text, float tolerance, const LodSvgLimits& limits) {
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
				// stroke band at its own bound, 4 vertices a segment and 3 a join. An outline crossing itself adds a vertex at each
				// crossing, which this doesn't count; a view that meets such a shape tessellated to nothing refuses itself.
				const bool	 gradientFill = shape->fill.type == NSVG_PAINT_LINEAR_GRADIENT || shape->fill.type == NSVG_PAINT_RADIAL_GRADIENT;
				std::size_t shapeVertices = gradientFill && shape->paths != nullptr && shape->paths->next == nullptr ? 1 : 0;
				if (shape->stroke.type != NSVG_PAINT_NONE && !(std::abs(shape->strokeWidth) <= limits.widestStroke)) {
					return "a stroke " + number(shape->strokeWidth) + " viewBox units wide, past the widest it may be, " + number(limits.widestStroke);
				}
				for (const NSVGpath* path = shape->paths; path != nullptr; path = path->next) {
					for (int index = 0; index < path->npts; ++index) {
						const float x = path->pts[index * 2];
						const float y = path->pts[index * 2 + 1];
						if (!(x >= limits.low[0] && x <= limits.high[0] && y >= limits.low[1] && y <= limits.high[1])) {
							return "a point at (" + number(x) + ", " + number(y) + ") viewBox units from its corner, outside (" + number(limits.low[0]) +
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
			}
			return std::nullopt;
		}

		class Walk {
		  public:
			Walk(const LodSvgArgs& newArgs, std::vector<std::string>& newIssues)
				: args(newArgs),
				  issues(newIssues) {}

			void visit(pugi::xml_node node, float minPixelsPerMeter, bool defined) {
				const std::string location = where(node);
				if (const pugi::xml_attribute lod = node.attribute("data-lod")) {
					const std::optional<float> value = parseSvgNumber(lod.value());
					if (!value.has_value() || *value < 0.0F) {
						issues.push_back(location + ": data-lod=\"" + lod.value() + "\" must be a number of pixels per meter, 0 or more");
					} else {
						minPixelsPerMeter = std::max(minPixelsPerMeter, *value);
					}
				}
				const std::string_view name = node.name();
				defined = defined || name == "defs";
				const bool				   drawable = std::find(kDrawables.begin(), kDrawables.end(), name) != kDrawables.end();
				std::optional<std::size_t> index;
				if (drawable) {
					index = elements.size();
					elements.push_back({.minPixelsPerMeter = minPixelsPerMeter, .where = location, .defined = defined});
				}
				if (args.onElement) {
					args.onElement(node, location, defined, index);
				}
				if (index.has_value()) {
					pugi::xml_attribute id = node.attribute("id");
					if (!id) {
						id = node.append_attribute("id");
					}
					id.set_value(std::to_string(*index).c_str());
				}
				for (const pugi::xml_node child : node.children()) {
					if (child.type() == pugi::node_element) {
						visit(child, minPixelsPerMeter, defined);
					}
				}
			}

			std::vector<LodSvgElement> elements;

		  private:
			// The element's tag, its id when it has one, and its line. Read before its id is replaced.
			std::string where(pugi::xml_node node) {
				const pugi::xml_attribute id = node.attribute("id");
				std::string out = std::string("<") + node.name() + (id ? std::string(" id=\"") + id.value() + "\"" : std::string()) + ">";
				const ptrdiff_t offset = node.offset_debug();
				if (offset < 0) {
					return out;
				}
				if (lineStarts.empty()) {
					lineStarts.push_back(0);
					for (size_t i = 0; i < args.svg.size(); ++i) {
						if (args.svg[i] == std::byte{'\n'}) {
							lineStarts.push_back(i + 1);
						}
					}
				}
				const auto line = std::upper_bound(lineStarts.begin(), lineStarts.end(), static_cast<size_t>(offset)) - lineStarts.begin();
				return out + " on line " + std::to_string(line);
			}

			const LodSvgArgs&		  args;
			std::vector<std::string>& issues;
			std::vector<size_t>		  lineStarts;
		};

		struct TextWriter final : pugi::xml_writer {
			std::string text;
			void		write(const void* data, size_t size) override { text.append(static_cast<const char*>(data), size); }
		};

	} // namespace

	std::optional<float> parseSvgNumber(const char* text) {
		const char* at = text;
		while (isSpace(*at)) {
			++at;
		}
		const char* start = at;
		if (*at == '+' || *at == '-') {
			++at;
		}
		size_t digits = 0;
		for (; isDigit(*at); ++at) {
			++digits;
		}
		if (*at == '.') {
			for (++at; isDigit(*at); ++at) {
				++digits;
			}
		}
		if (digits == 0) {
			return std::nullopt;
		}
		if (*at == 'e' || *at == 'E') {
			const char* exponent = at + 1;
			if (*exponent == '+' || *exponent == '-') {
				++exponent;
			}
			if (!isDigit(*exponent)) {
				return std::nullopt;
			}
			at = exponent;
			while (isDigit(*at)) {
				++at;
			}
		}
		const std::string written(start, at);
		while (isSpace(*at)) {
			++at;
		}
		if (*at != '\0') {
			return std::nullopt;
		}
		// Read as a double and range-checked before narrowing: a float past its range is no number here.
		const double value = std::strtod(written.c_str(), nullptr);
		if (!(std::abs(value) <= static_cast<double>(std::numeric_limits<float>::max()))) {
			return std::nullopt;
		}
		return static_cast<float>(value);
	}

	std::optional<std::array<float, 4>> parseViewBox(const char* text) {
		std::array<float, 4> box{};
		size_t				 count = 0;
		const char*			 at = text;
		while (*at != '\0') {
			if (isSpace(*at) || *at == ',') {
				++at;
				continue;
			}
			const char* end = at;
			while (*end != '\0' && !isSpace(*end) && *end != ',') {
				++end;
			}
			const std::optional<float> value = parseSvgNumber(std::string(at, end).c_str());
			if (!value.has_value() || count == box.size()) {
				return std::nullopt;
			}
			box[count++] = *value;
			at = end;
		}
		return count == box.size() ? std::optional(box) : std::nullopt;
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

	std::vector<std::string> svgValues(const pugi::xml_node& element, std::string_view property) {
		const auto trimmed = [](std::string_view text) {
			constexpr std::string_view kSpaces = " \t\r\n";
			const size_t			   first = text.find_first_not_of(kSpaces);
			return first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
		};
		std::vector<std::string> values;
		if (const pugi::xml_attribute attribute = element.attribute(std::string(property).c_str())) {
			values.emplace_back(trimmed(attribute.value()));
		}
		std::string_view style = element.attribute("style").value();
		while (!style.empty()) {
			const std::string_view declaration = style.substr(0, style.find(';'));
			style.remove_prefix(std::min(declaration.size() + 1, style.size()));
			const size_t colon = declaration.find(':');
			if (colon != std::string_view::npos && trimmed(declaration.substr(0, colon)) == property) {
				values.emplace_back(trimmed(declaration.substr(colon + 1)));
			}
		}
		return values;
	}

	bool fillsEvenOdd(const pugi::xml_node& element) {
		return std::ranges::any_of(svgValues(element, "fill-rule"), [](const std::string& value) { return value == "evenodd"; });
	}

	LodSvg readLodSvg(const LodSvgArgs& args, std::vector<std::string>& issues) {
		LodSvg out;

		pugi::xml_document			 doc;
		const pugi::xml_parse_result parsed = doc.load_buffer(args.svg.data(), args.svg.size());
		if (!parsed) {
			issues.push_back(std::string("not well-formed XML: ") + parsed.description() + ", at byte " + std::to_string(parsed.offset));
			return out;
		}
		pugi::xml_node root = doc.document_element();
		if (std::string_view(root.name()) != "svg") {
			issues.emplace_back("no <svg> root element");
			return out;
		}
		out.parsed = true;
		if (const pugi::xml_attribute viewBox = root.attribute("viewBox")) {
			out.viewBoxText = viewBox.value();
			out.viewBox = parseViewBox(viewBox.value());
		}
		if (svgNestingDepth(root) > kDeepestSvgNesting) {
			issues.push_back("elements nest more than " + std::to_string(kDeepestSvgNesting) + " deep");
			return out;
		}
		// NanoSVG scales the viewBox to the width and height; without them it keeps viewBox units.
		root.remove_attribute("width");
		root.remove_attribute("height");

		Walk walk(args, issues);
		walk.visit(root, 0.0F, false);
		out.elements = std::move(walk.elements);

		TextWriter written;
		doc.save(written, "", pugi::format_raw | pugi::format_no_declaration);
		if (args.limits.has_value()) {
			if (const std::optional<std::string> past = pastLimits(written.text, args.curveTolerance, *args.limits); past.has_value()) {
				issues.push_back("has " + *past);
				out.pastLimits = true;
				return out;
			}
		}
		std::vector<cedar::LoadedSVGShape> shapes;
		if (!cedar::loadSVG(std::as_bytes(std::span(written.text)), args.curveTolerance, shapes, args.name)) {
			issues.emplace_back("draws no shapes");
			return out;
		}
		for (cedar::LoadedSVGShape& shape : shapes) {
			const std::string& id = shape.id;
			size_t			   index = 0;
			const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), index);
			if (error != std::errc{} || end != id.data() + id.size() || index >= out.elements.size()) {
				issues.push_back("a shape the reader can't trace to its element (id \"" + id + "\")");
				continue;
			}
			out.elements[index].drawn = true;
			out.shapes.push_back({.shape = std::move(shape), .element = index});
		}
		return out;
	}

} // namespace assets
