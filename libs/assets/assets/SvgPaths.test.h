#pragma once

// SVG path data of outlines that are hard on a tessellator, for the tests of what a drawing may hold (CheckedSvg.h).

#include <cmath>
#include <numbers>
#include <string>

namespace assets::svg_paths {

	inline std::string repeated(const std::string& text, int count) {
		std::string out;
		for (int i = 0; i < count; ++i) {
			out += text;
		}
		return out;
	}

	/// A star of `points` (odd) in a box `side` across, whose every edge crosses nearly every other.
	inline std::string star(int points, double side) {
		std::string path;
		for (int i = 0; i < points; ++i) {
			const double angle = 2.0 * std::numbers::pi * (i * (points / 2) % points) / points;
			path += (i == 0 ? "M" : " L") + std::to_string(side * 0.5 * (1.0 + std::cos(angle))) + " " + std::to_string(side * 0.5 * (1.0 + std::sin(angle)));
		}
		return path + " Z";
	}

	/// A comb of `points` (even) in a box `side` across: long teeth one above another, none crossing any other.
	inline std::string comb(int points, double side) {
		const int	teeth = (points - 2) / 2;
		std::string path = "M0 0";
		for (int tooth = 0; tooth < teeth; ++tooth) {
			path += " L" + std::to_string(side) + " " + std::to_string(side * (tooth + 0.25) / teeth);
			path += " L" + std::to_string(side * 0.25) + " " + std::to_string(side * (tooth + 0.5) / teeth);
		}
		return path + " L0 " + std::to_string(side) + " Z";
	}

	/// An outline of `points` up and down one line, `side` long, over itself, and back by a corner beside it. No two edges
	/// cross, and nearly every one holds an end of a third of the others.
	inline std::string overItself(int points, double side) {
		std::string path = "M0 0";
		for (int i = 2; i < points; ++i) {
			path += " L0 " + std::to_string(side * (i * 7919 % 977) / 977.0);
		}
		return path + " L" + std::to_string(side) + " " + std::to_string(side) + " Z";
	}

} // namespace assets::svg_paths
