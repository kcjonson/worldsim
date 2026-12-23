#pragma once

// The data-lod attribute pass every vector drawing goes through on its way to salal's loadSVG
// (docs/technical/ground-textures.md, "LOD"): one pugixml walk resolves each element's effective
// data-lod, the largest on it and its ancestors, else 0, and carries it through loadSVG on the shape
// id, so each loaded shape knows the screen density it appears at. Ground tiles (GroundSvg.h) and
// parts drawings (PartsAsset.h) read their SVGs through it.

#include <cedar/vector/SVGLoader.h>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pugi {
	class xml_node;
}

namespace assets {

	/// One drawable element (path, rect, circle, ellipse, line, polyline, polygon) in document order.
	struct LodSvgElement {
		float		minPixelsPerMeter = 0.0F; ///< its effective data-lod
		std::string where;					  ///< the element as its author finds it: tag, id, and line
		bool		defined = false;		  ///< under <defs>, which is never drawn
		bool		drawn = false;			  ///< loadSVG made a shape of it
	};

	/// A loaded shape and the index of the element it was drawn from.
	struct LodSvgShape {
		cedar::LoadedSVGShape shape;
		std::size_t				 element = 0;
	};

	/// Elements nest at most this deep under the root (the root is depth 1). NanoSVG keeps an attribute stack this deep
	/// and draws deeper elements with the wrong attributes, and the walk here recurses a level an element.
	inline constexpr std::size_t kDeepestSvgNesting = 128;

	/// What a drawing may hold once NanoSVG has parsed it (every transform, unit, and nested viewport applied), checked
	/// before any curve is flattened: a point outside the box or a non-finite one, a stroke wider than widestStroke, or
	/// flattening into more than mostPoints points, or a shape whose fill and stroke would tessellate into more than
	/// mostShapeVertices (salal drops such a shape whole, with only a warning), refuses the drawing, and nothing is flattened.
	struct LodSvgLimits {
		std::array<float, 2> low{};	 ///< in viewBox units, from its top left corner
		std::array<float, 2> high{};
		float				 widestStroke = 0.0F;
		std::size_t			 mostPoints = 0;
		std::size_t			 mostShapeVertices = 0;
	};

	struct LodSvg {
		bool								parsed = false; ///< the text was well-formed XML with an <svg> root
		/// The limits refused it (the issue says why): it has no shapes, and its reader leaves it out.
		bool								pastLimits = false;
		std::optional<std::string>			viewBoxText;	///< the viewBox attribute as written; unset when missing
		std::optional<std::array<float, 4>> viewBox;		///< min x, min y, width, height; unset when missing or malformed
		std::vector<LodSvgElement>			elements;
		std::vector<LodSvgShape>			shapes; ///< in viewBox units (width and height are dropped)
	};

	struct LodSvgArgs {
		std::span<const std::byte> svg;
		float					   curveTolerance = 1.0F; ///< in viewBox units
		std::string_view		   name;				  ///< what the log calls the SVG
		/// Called for every element, before its id is replaced, with where it is, whether it is under <defs>
		/// (never drawn), and, for a drawable element, its index in LodSvg::elements: the hook a reader adds
		/// its own checks on.
		std::function<void(const pugi::xml_node& element, const std::string& where, bool defined, std::optional<std::size_t> drawable)> onElement;
		/// Unset: no limits.
		std::optional<LodSvgLimits> limits;
	};

	/// An attribute's text as a finite number in NanoSVG's grammar (an optional sign, digits with an optional
	/// fraction, an optional exponent; no hex, inf, or nan), surrounding whitespace allowed.
	[[nodiscard]] std::optional<float> parseSvgNumber(const char* text);

	/// A viewBox's four numbers (min x, min y, width, height) by parseSvgNumber's grammar, separated by whitespace or
	/// commas; nothing for anything else.
	[[nodiscard]] std::optional<std::array<float, 4>> parseViewBox(const char* text);

	/// The depth of the deepest element under `root`, the root 1, walked without recursion.
	[[nodiscard]] std::size_t svgNestingDepth(const pugi::xml_node& root);

	/// What an element sets a presentation property to: as an attribute, and in its inline style.
	[[nodiscard]] std::vector<std::string> svgValues(const pugi::xml_node& element, std::string_view property);

	/// Whether an element sets fill-rule to evenodd, which loadSVG fills as nonzero.
	[[nodiscard]] bool fillsEvenOdd(const pugi::xml_node& element);

	/// Reads an SVG through the data-lod pass and loadSVG. Problems go in `issues`, one message each naming
	/// the element and its line: not well-formed XML, no <svg> root, elements nested past kDeepestSvgNesting, a
	/// data-lod that isn't a number of 0 or more, a shape that can't be traced to its element, an SVG that draws
	/// nothing, and what passes args.limits.
	[[nodiscard]] LodSvg readLodSvg(const LodSvgArgs& args, std::vector<std::string>& issues);

} // namespace assets
