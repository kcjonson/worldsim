#pragma once

// A wall graph's view (docs/technical/rendering/walls-with-height.md, section 7): every built region drawn as a prism
// at one lift and one detail level, its faces toned, its cap with its highlight, the openings on it, and its two
// strokes, built on the CPU as triangles with per-vertex colours in metres from the graph's origin and cut into
// chunks under the 16-bit index limit. A pure function of its snapshot, safe on any thread.

#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>
#include <construction/WallShape.h>

#include <glm/vec2.hpp>
#include <graphics/Color.h>
#include <vector/Types.h>

#include <cstdint>
#include <string>
#include <vector>

namespace worldview {

	/// How walls are drawn (section 10.1); a member of the game scene, never saved.
	enum class WallLook : std::uint8_t { ShortWalls, FullHeight };

	/// Screen metres a metre of wall height rises in a look: walls shortLift or heightRatio, the one place either is
	/// read for walls.
	[[nodiscard]] float wallLiftFor(WallLook look, const assets::ViewConfig& config);

	/// Whether a cap ring takes the top stroke: not when it is thinner (twice its area over its perimeter) than the
	/// stroke, as the corner of a clipped wedge at a sharp join is, which a stroke would draw as a dot (section 5.3).
	[[nodiscard]] bool capRingTakesTopStroke(const std::vector<glm::vec2>& ring, float strokeWidthMeters);

	/// An opening drawn over its wall, in step with the shape's notches.
	struct WallOpeningLook {
		bool			  window = false;
		Foundation::Color color; // its material's
	};

	/// A chunk starts before a span would take it past this many vertices (section 7.7).
	inline constexpr std::uint32_t kWallChunkVertexBudget = 49152;

	/// Everything a view build reads, as a snapshot.
	struct WallBuild {
		construction::WallGraphShape		  shape;
		std::vector<construction::WallRegion> regions;
		assets::ViewConfig					  config;
		/// Screen metres a metre of height rises (wallLiftFor).
		float wallLift = 0.0F;
		/// The level's density, screen pixels a metre.
		float pixelsPerMeter = 24.0F;
		float wallHeightMeters = 0.0F;
		/// A full wall's height in steps: a region at it stands at wallHeightMeters.
		std::uint16_t fullHeightSteps = 1;
		/// Per segment, its material's colour.
		std::vector<Foundation::Color> segmentColors;
		/// Per notch of the shape.
		std::vector<WallOpeningLook> openings;
		assets::OpeningStyle		 openingStyle;
		/// A chunk starts before a span would take it past this many vertices (kWallChunkVertexBudget; tests lower it).
		std::uint32_t chunkVertexBudget = kWallChunkVertexBudget;
	};

	/// One chunk: a run of the graph's x range, its triangles in metres from the graph's origin.
	struct WallViewChunk {
		renderer::TessellatedMesh mesh;
		float					  minX = 0.0F; ///< the run's plan x range from the origin, metres
		float					  maxX = 0.0F;
	};

	struct WallView {
		std::vector<WallViewChunk> chunks;
		std::uint32_t			   vertexCount = 0;
		/// Why the graph has no view and is drawn as a rejected graph, every region's problem named in the one log line;
		/// empty when built.
		std::string error;
	};


	/// Builds the view. Regions at step 0 draw nothing here: they are flat, drawn with the committed pass.
	[[nodiscard]] WallView buildWallView(const WallBuild& build);

} // namespace worldview
