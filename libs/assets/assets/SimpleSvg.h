#pragma once

// A simple def's drawing (<assetType>simple</assetType>), read within its limits (CheckedSvg.h) and measured for the
// pivot frame its mesh, its metadata collider, and its motion pivots share.

#include <cedar/vector/SVGLoader.h>

#include <glm/vec2.hpp>
#include <pugixml.hpp>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace assets {

	/// How far from zero a simple drawing's points may lie, and the widest its strokes may be, in SVG user units: far past
	/// any art (a drawing is about a hundred units across), and small enough that the tessellator's products stay finite.
	inline constexpr float kFarthestSimpleSvgUnits = 100'000.0F;
	/// How far from its pivot a simple def may draw once its drawing is scaled to its worldHeight.
	inline constexpr float kFarthestSimpleSvgMeters = 100.0F;
	/// Whether a point about the pivot lies within kFarthestSimpleSvgMeters on each axis; false for one that isn't finite.
	[[nodiscard]] inline bool withinSimpleSvgReach(glm::vec2 meters) {
		return std::abs(meters.x) <= kFarthestSimpleSvgMeters && std::abs(meters.y) <= kFarthestSimpleSvgMeters;
	}
	/// The most vertices a simple def's drawing may tessellate into: its template is one mesh of 16-bit indices.
	inline constexpr std::size_t kMostSimpleSvgVertices = 65535;

	/// A simple def's pivot frame: SVG user units to meters about the def's pivot, the centre of the drawing's
	/// path-vertex bbox, scaled so the bbox is worldHeight tall. The template mesh, the metadata collider and the motion
	/// pivots all go through toPivotMeters, so they share the one origin an entity's position stands for.
	struct SvgMeterFrame {
		bool	  valid = false; ///< false for a drawing with no height, whose units are taken as meters
		float	  scaleFactor = 1.0F;
		glm::vec2 center{0.0F, 0.0F};

		[[nodiscard]] glm::vec2 toPivotMeters(glm::vec2 svgPoint) const { return (svgPoint - center) * scaleFactor; }
	};

	struct SimpleSvg {
		/// Why the game doesn't draw it, worded to follow the file's name: what CheckedSvg.h refuses, a drawing of no
		/// shapes, or one that reaches past kFarthestSimpleSvgMeters. Empty when it is drawn; else the rest is not filled in.
		std::string						   problem;
		pugi::xml_document				   document; ///< nested no deeper than kDeepestSvgNesting
		std::vector<cedar::LoadedSVGShape> shapes;	 ///< in SVG user units
		SvgMeterFrame					   frame;
	};

	[[nodiscard]] SimpleSvg readSimpleSvg(const std::filesystem::path& file, float worldHeight);

} // namespace assets
