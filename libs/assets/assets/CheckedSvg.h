#pragma once

// The one way the game reads an SVG a def names: parsed, bounded as NanoSVG reads it, and only then flattened by
// cedar's loadSVG, which checks nothing itself: a shape whose coordinates pass a float's limit is dropped with only a
// line in the log, and an outline of 3,000 points that crosses itself throughout keeps the tessellator busy for over a
// minute. A simple def's drawing (SimpleSvg.h), a ground tile's, and a parts drawing's (both through LodSvg.h) each
// pass the limits their own scale sets.
//
// The limits bound a drawing's size, its numbers, and the time and memory it takes.

#include <cedar/vector/SVGLoader.h>

#include <array>
#include <cstddef>
#include <filesystem>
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

	/// The largest SVG file read, in bytes: checked before anything parses it.
	inline constexpr std::size_t kMostSvgBytes = 1'000'000;
	/// The most gradients and stops a file may hold together: NanoSVG inserts each stop into its gradient's sorted list, and
	/// a gradient fill walks its stops at every vertex.
	inline constexpr std::size_t kMostGradientParts = 1024;
	/// The most a file's drawn elements times its gradients and stops may come to: NanoSVG searches the gradients for each
	/// shape painted with one, and copies its stops to it.
	inline constexpr std::size_t kMostGradientCopies = 1'000'000;
	/// The most points one shape's curves may flatten into.
	inline constexpr std::size_t kMostShapePoints = 8192;
	/// The most vertices a drawing drawn as one mesh may tessellate into, and any one shape: counted as cedar bounds them, a
	/// shape's points, 4 a stroked segment and 3 a join, and one a crossing of a filled outline with itself. cedar indexes a
	/// mesh in 16 bits, and drops a shape past it whole.
	inline constexpr std::size_t kMostDrawingVertices = 65535;
	/// The most steps cedar's sweep may take to fill a drawing's shapes: for each, its points times its points and crossings
	/// together, since at each of those the sweep can walk past every edge of the shape. Two shapes of the most points.
	inline constexpr std::size_t kMostSweepSteps = 2 * kMostShapePoints * kMostShapePoints;
	/// The largest gradient coordinate a drawing may reach anywhere within its limit: a gradient repeating more than
	/// this often across a drawing is no picture, and cedar casts the coordinate to an int.
	inline constexpr float kLargestGradientCoordinate = 1.0e6F;

	/// The elements NanoSVG draws, each into one shape at most.
	inline constexpr std::array<std::string_view, 7> kDrawnSvgElements = {"path", "rect", "circle", "ellipse", "line", "polyline", "polygon"};

	/// How far a kind of drawing may reach. Checked, with the limits above, once NanoSVG has parsed it (every transform,
	/// unit, and nested viewport applied) and before any curve is flattened: a point outside the box or a non-finite one, or
	/// a stroke wider than widestStroke, refuses the drawing.
	struct SvgLimits {
		std::array<float, 2> low{};	 ///< in NanoSVG's units: the viewBox's, from its corner, when it has no width and height
		std::array<float, 2> high{};
		float				 widestStroke = 0.0F;
		std::size_t			 mostVertices = kMostDrawingVertices; ///< the file's; more for a reader that spreads its shapes over meshes
		std::size_t			 mostSweepSteps = kMostSweepSteps; ///< fewer for a reader that tessellates a shape more than once
		std::size_t*		 sweepSteps = nullptr;			   ///< where the steps of a drawing are written once its crossings are looked for, refused for them or not, for a reader that holds several to one total
	};

	/// An SVG file's bytes, or as many as show parseSvg it is past kMostSvgBytes; nothing when it can't be opened.
	[[nodiscard]] std::optional<std::string> readSvgFile(const std::filesystem::path& file);

	/// Parses an SVG's text into `document`. Returns why it can't be read, worded to follow the file's name: past
	/// kMostSvgBytes, not well-formed XML, no <svg> root, or elements nested past kDeepestSvgNesting. Nothing when a walk over
	/// it is safe; loadBoundedSvg counts what NanoSVG would read before it does.
	[[nodiscard]] std::optional<std::string> parseSvg(std::span<const std::byte> text, pugi::xml_document& document);

	struct BoundedSvgArgs {
		/// A document parseSvg took: for a simple def its file's bytes as they are, for the others (LodSvg.h) written out
		/// again in UTF-8.
		std::string_view svg;
		float			 curveTolerance = 1.0F; ///< in NanoSVG's units
		std::string_view name;					///< what the log calls the SVG
		SvgLimits		 limits;
	};

	struct BoundedSvg {
		std::vector<cedar::LoadedSVGShape> shapes;	   ///< none when the SVG draws nothing, or passes a limit
		std::optional<std::string>		   pastLimits; ///< the first thing past the limits, worded to follow "has "
	};

	/// How many pairs of a filled shape's edges cross, or have an end of one inside the other, counting no further than
	/// one past `most`. The sweep that fills it splits an edge at each, and at a crossing keeps a vertex.
	[[nodiscard]] std::size_t crossings(const std::vector<cedar::VectorPath>& paths, std::size_t most);

	/// loadSVG of a drawing within its limits: the only call to it for a file a def names.
	[[nodiscard]] BoundedSvg loadBoundedSvg(const BoundedSvgArgs& args);

	/// What is wrong with a shape's gradient, whose numbers SvgLimits doesn't bound: a transform that isn't finite, or a
	/// coordinate past kLargestGradientCoordinate at some point at most `within` from the shape's origin on either axis, in
	/// the shape's units. Worded to follow "has ", naming `element`, the one that paints with it.
	[[nodiscard]] std::optional<std::string> gradientProblem(const cedar::LoadedSVGShape& shape, double within, const std::string& element);

} // namespace assets
