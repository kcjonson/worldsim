#pragma once

// The one way the game reads an SVG a def names: parsed, bounded as NanoSVG reads it, and only then flattened by
// cedar's loadSVG, which checks nothing itself: coordinates near a float's limit crash its tessellator, and an outline
// of 3,000 points that crosses itself throughout keeps it busy for over a minute. A simple def's drawing (SimpleSvg.h),
// a ground tile's, and a parts drawing's (both through LodSvg.h) each pass the limits their own scale sets.

#include <cedar/vector/SVGLoader.h>

#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pugi {
	class xml_document;
	class xml_node;
} // namespace pugi

namespace assets {

	/// Elements nest at most this deep under the root (the root is depth 1). NanoSVG keeps an attribute stack this deep
	/// and draws deeper elements with the wrong attributes, and the walks over a drawing here recurse a level an element.
	inline constexpr std::size_t kDeepestSvgNesting = 128;

	/// The most points one drawing's curves may flatten into, a bound on the work one file can cause.
	inline constexpr std::size_t kMostDrawingPoints = 65535;
	/// The most vertices one shape may tessellate into: cedar indexes a mesh in 16 bits and drops a shape past it whole.
	inline constexpr std::size_t kMostShapeVertices = 65535;
	/// The largest gradient coordinate a drawing may reach anywhere within its limit: a gradient repeating more than
	/// this often across a drawing is no picture, and cedar casts the coordinate to an int.
	inline constexpr float kLargestGradientCoordinate = 1.0e6F;

	/// What a drawing may hold. Checked once NanoSVG has parsed it (every transform, unit, and nested viewport applied)
	/// and before any curve is flattened: a point outside the box or a non-finite one, a stroke wider than widestStroke,
	/// or flattening into more than mostPoints points, or a shape or the whole drawing tessellating into more than its
	/// most vertices refuses the drawing. The vertices are counted again with a crossing's own once it is flattened.
	struct SvgLimits {
		std::array<float, 2> low{};	 ///< in NanoSVG's units: the viewBox's, from its corner, when it has no width and height
		std::array<float, 2> high{};
		float				 widestStroke = 0.0F;
		std::size_t			 mostPoints = kMostDrawingPoints;
		std::size_t			 mostShapeVertices = kMostShapeVertices;
		std::size_t			 mostVertices = std::numeric_limits<std::size_t>::max(); ///< of all its shapes, for a reader that draws them in one mesh
	};

	/// Parses an SVG's text into `document`. Returns why it can't be read: not well-formed XML, no <svg> root, or
	/// elements nested past kDeepestSvgNesting; nothing when a walk over it is safe.
	[[nodiscard]] std::optional<std::string> parseSvg(std::span<const std::byte> text, pugi::xml_document& document);

	/// The depth of the deepest element under `root`, the root 1, walked without recursion.
	[[nodiscard]] std::size_t svgNestingDepth(const pugi::xml_node& root);

	struct BoundedSvgArgs {
		std::string_view svg; ///< text parseSvg took
		float			 curveTolerance = 1.0F; ///< in NanoSVG's units
		std::string_view name;					///< what the log calls the SVG
		SvgLimits		 limits;
	};

	struct BoundedSvg {
		std::vector<cedar::LoadedSVGShape> shapes;	   ///< none when the SVG draws nothing, or passes a limit
		std::optional<std::string>		   pastLimits; ///< the first thing past the limits, worded to follow "has "
	};

	/// loadSVG of a drawing within its limits: the only call to it for a file a def names.
	[[nodiscard]] BoundedSvg loadBoundedSvg(const BoundedSvgArgs& args);

	/// What is wrong with a shape's gradient, whose numbers SvgLimits doesn't bound: a transform that isn't finite, or a
	/// coordinate past kLargestGradientCoordinate at some point at most `within` from the shape's origin on either axis, in
	/// the shape's units. Worded to follow "has ", naming `element`, the one that paints with it.
	[[nodiscard]] std::optional<std::string> gradientProblem(const cedar::LoadedSVGShape& shape, double within, const std::string& element);

} // namespace assets
