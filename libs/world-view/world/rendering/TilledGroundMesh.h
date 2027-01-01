#pragma once

// The look of worked ground (docs/technical/ground-state-and-strips.md, The look): its soil, one flat fill, and the furrows
// that run along its rows over it. The furrows are cut by the ground's own edges, so they cover it and no more, and lie on
// lines counted from the rows' origin, so that they go on from strip to strip and through every join. Pure functions, safe
// on any thread.

#include <cedar/vector/Types.h>
#include <core/Vec2i64.h>
#include <polygon/Region.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace worldview {

	/// From one furrow to the next, so that a whole number of them fits the strips: 4 to a metre.
	inline constexpr std::int64_t kFurrowSpacingMm = 250;

	/// A mesh starts before a piece would take it past this many vertices, so that none is much to upload in one frame.
	inline constexpr std::size_t kTilledChunkVertices = 32768;

	/// In metres from `origin`, along the rows and across them.
	struct TilledGroundMesh {
		geometry::Vec2i64 origin;			  // in the rows, the middle of the ground's box
		float			  reachMeters = 0.0F; // from there, to hold all of it
		/// White, for the soil's colour to tint.
		std::vector<cedar::TessellatedMesh> soil;
		/// Black along the middle of a furrow, twice white between two, and even between the lines: tinted with the soil's
		/// colour and laid over it at any strength, they leave its mean as it is.
		std::vector<cedar::TessellatedMesh> furrows;
	};

	/// `ground` in the rows, in whole millimetres.
	[[nodiscard]] TilledGroundMesh buildTilledGroundMesh(std::span<const geometry::RegionPolygon> ground);

} // namespace worldview
