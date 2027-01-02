#pragma once

// The look of worked ground (docs/technical/ground-state-and-strips.md, The look): its soil, one flat fill, the furrows that
// run along its rows over it, and on ground that was harvested the cut straws of its stubble. The furrows are cut by the ground's own
// edges, so they cover it and no more, and lie on lines counted from the rows' origin, so that they go on from strip to strip and through
// every join. Pure functions, safe on any thread.

#include <cedar/graphics/Rect.h>
#include <cedar/math/Types.h>
#include <cedar/vector/Types.h>
#include <core/Vec2i64.h>
#include <polygon/Region.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace worldview {

	/// From one furrow to the next. A whole number of them fits a strip only where its width is a multiple of this.
	inline constexpr std::int64_t kFurrowSpacingMm = 250;

	/// A mesh starts before a piece would take it past this many vertices, so that few are much to upload in one frame: the
	/// soil of one polygon, without its hem, is one piece of up to 65,535.
	inline constexpr std::size_t kTilledChunkVertices = 32768;

	/// How far soil goes past each edge of its ground. Where two meshes meet, and each is rounded by itself, grass would show
	/// between them in a line; this is less than half a pixel at any zoom.
	inline constexpr std::int64_t kSoilHemMm = 2;

	/// Cut straws along the middles of rows `rowMm` apart. Where each lies follows from its row and its place along it, so
	/// those left stay put when part of the ground is tilled.
	struct Stubble {
		std::int64_t rowMm = 1000;				  // from one row to the next
		float		 strawsPerSquareMeter = 0.0F; // at most
	};

	/// In metres from `origin`, along the rows and across them.
	struct TilledGroundMesh {
		geometry::Vec2i64 origin;			  // in the rows, the middle of the ground's box
		float			  reachMeters = 0.0F; // from there, to hold all of it but the hem
		/// White, for the soil's colour to tint. With its hem.
		std::vector<cedar::TessellatedMesh> soil;
		/// Black along the middle of a furrow, twice white between two, and even between the lines: tinted with the soil's
		/// colour and laid over it at any strength, they leave its mean as it is.
		std::vector<cedar::TessellatedMesh> furrows;
		/// Each in a grey of its own, for the stubble's colour to tint. Cut by the ground's edges, as the furrows are.
		std::vector<cedar::TessellatedMesh> straws;
		std::vector<cedar::Rect>			strawBoxes; // round each of them
	};

	/// `ground` in the rows, in whole millimetres, with straws where `stubble` says how. Nullopt, and logged, when a polygon of
	/// it has too many corners to fill.
	[[nodiscard]] std::optional<TilledGroundMesh>
	buildTilledGroundMesh(std::span<const geometry::RegionPolygon> ground, const std::optional<Stubble>& stubble = std::nullopt);

	/// The soil, the furrows, and the straws of `whole` that lie from `low` to `high` along the rows, in millimetres, from the same origin.
	[[nodiscard]] TilledGroundMesh partBetween(const TilledGroundMesh& whole, std::int64_t low, std::int64_t high);

} // namespace worldview
