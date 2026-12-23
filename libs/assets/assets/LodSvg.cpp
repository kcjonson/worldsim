#include "assets/LodSvg.h"

#include <pugixml.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <system_error>
#include <utility>

namespace assets {

	namespace {

		bool isSpace(char character) {
			return character == ' ' || character == '\t' || character == '\n' || character == '\r';
		}

		bool isDigit(char character) {
			return character >= '0' && character <= '9';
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
				const bool				   drawable = std::ranges::find(kDrawnSvgElements, name) != kDrawnSvgElements.end();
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

		pugi::xml_document doc;
		if (std::optional<std::string> problem = parseSvg(args.svg, doc); problem.has_value()) {
			issues.push_back(std::move(*problem));
			return out;
		}
		out.parsed = true;
		pugi::xml_node root = doc.document_element();
		if (const pugi::xml_attribute viewBox = root.attribute("viewBox")) {
			out.viewBoxText = viewBox.value();
			out.viewBox = parseViewBox(viewBox.value());
		}
		// NanoSVG scales the viewBox to the width and height; without them it keeps viewBox units.
		root.remove_attribute("width");
		root.remove_attribute("height");

		Walk walk(args, issues);
		walk.visit(root, 0.0F, false);
		out.elements = std::move(walk.elements);

		TextWriter written;
		doc.save(written, "", pugi::format_raw | pugi::format_no_declaration);
		BoundedSvg bounded = loadBoundedSvg({.svg = written.text, .curveTolerance = args.curveTolerance, .name = args.name, .limits = args.limits});
		if (bounded.pastLimits.has_value()) {
			issues.push_back("has " + *bounded.pastLimits);
			out.pastLimits = true;
			return out;
		}
		if (bounded.shapes.empty()) {
			issues.emplace_back("draws no shapes");
			return out;
		}
		for (cedar::LoadedSVGShape& shape : bounded.shapes) {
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
