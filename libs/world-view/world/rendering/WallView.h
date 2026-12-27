#pragma once

// A wall graph's view (docs/technical/rendering/walls-with-height.md, section 7): every region drawn at its height,
// one lift, and one detail level, its walls wide enough on screen as a prism (its faces toned, its cap with its
// highlight, the openings on it, and its two strokes) and its narrower walls as lines, and every blueprint wall as
// the wireframe of the wall it will be (section 7.8), built on the CPU as triangles with per-vertex colours in metres
// from the graph's origin, cut into the graph's depth strips (section 8), and held in chunks under the 16-bit index
// limit. A pure function of its snapshot, safe on any thread.

#include <assets/ConstructionRegistry.h>
#include <assets/DepthStrips.h>
#include <assets/ItemView.h>
#include <assets/ViewConfig.h>
#include <construction/WallShape.h>
#include <offset/WallPrism.h>

#include <cedar/graphics/Color.h>
#include <cedar/vector/Types.h>

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace worldview {

	/// How walls are drawn (section 10.1); a member of the game scene, never saved.
	enum class WallLook : std::uint8_t { ShortWalls, FullHeight };

	/// Every look, in the order the game's wall view button steps through them.
	inline constexpr std::array kWallLooks{WallLook::ShortWalls, WallLook::FullHeight};

	/// The look a step of that button goes to: the next of kWallLooks, and from the last back to the first.
	[[nodiscard]] WallLook nextWallLook(WallLook look);

	/// A look's name, "short" or "full": what the dev API calls it and what an id made for it ends in.
	[[nodiscard]] const char* wallViewName(WallLook look);

	/// Screen metres a metre of wall height rises in a look: walls shortLift or heightRatio, the one place either is
	/// read for walls.
	[[nodiscard]] float wallLiftFor(WallLook look, const assets::ViewConfig& config);

	/// How far past a wall's outline its view draws at a density: half the wider of its two strokes as held there and
	/// half a feather, as far as a mitred corner carries them (section 7.9).
	[[nodiscard]] float wallStrokeReachMeters(const assets::ViewConfig& config, float pixelsPerMeter);

	/// An opening drawn over its wall, in step with the shape's notches.
	struct WallOpeningLook {
		bool			  window = false;
		cedar::Color color; // its material's
	};

	/// A graph's depth strips (section 8.1): its footprint's loops, in metres from its origin, cut by the cutter placed
	/// items use. It follows the footprint and the config's strip and outline keys alone, never the view, the level, the
	/// notches, or the heights.
	[[nodiscard]] assets::StripCut wallStripCut(const construction::WallGraphShape& shape, const assets::ViewConfig& config);

	/// A chunk starts before a strip would take it past this many vertices (section 7.7).
	inline constexpr std::uint32_t kWallChunkVertexBudget = 49152;

	/// The most vertices a chunk may hold: its indices are 16-bit. A graph with a chunk past it has no view (section 7.7).
	inline constexpr std::uint32_t kWallChunkVertexLimit = std::numeric_limits<std::uint16_t>::max();

	/// Everything a view build reads, as a snapshot.
	struct WallBuild {
		construction::WallGraphShape		  shape;
		std::vector<construction::WallRegion> regions;
		assets::ViewConfig					  config;
		/// Which view this is: an opening's notch runs up to the cap in the short-wall view and stops at its head in the
		/// full-height view (section 5.5).
		WallLook look = WallLook::ShortWalls;
		/// Screen metres a metre of height rises (wallLiftFor).
		float wallLift = 0.0F;
		/// The level's density, screen pixels a metre.
		float pixelsPerMeter = 24.0F;
		float wallHeightMeters = 0.0F;
		/// A full wall's height in steps: a region at it stands at wallHeightMeters, and a blueprint region under it
		/// draws its wireframe.
		std::uint16_t fullHeightSteps = 1;
		/// Per segment, its material's colour.
		std::vector<cedar::Color> segmentColors;
		/// Per notch of the shape.
		std::vector<WallOpeningLook> openings;
		assets::OpeningStyle		 openingStyle;
		/// The line a blueprint wall's wireframe and an unbuilt opening are drawn in (section 7.8): its colour with its
		/// opacity, and its width in screen pixels, held at partOutline minimumPixels.
		cedar::Color blueprintLineColor;
		float		 blueprintLineWidthPixels = 1.0F;
		/// The shape's strip cut (wallStripCut), shared with every level's build.
		std::shared_ptr<const assets::StripCut> strips;
		/// A chunk starts before a strip would take it past this many vertices (kWallChunkVertexBudget; tests lower it).
		std::uint32_t chunkVertexBudget = kWallChunkVertexBudget;
		/// A chunk past this many vertices leaves the graph without a view (kWallChunkVertexLimit; tests lower it).
		std::uint32_t chunkVertexLimit = kWallChunkVertexLimit;
	};

	/// One chunk: a run of the graph's strips in their order, its triangles in metres from the graph's origin.
	struct WallViewChunk {
		cedar::TessellatedMesh mesh; ///< with every door shut
		/// What is drawn of its doorways while their doors show open; empty where it holds no built door.
		cedar::TessellatedMesh whenOpen;
	};

	/// One depth strip of a view: an index range of one chunk, and the box of what it draws, in metres from the
	/// graph's origin. A strip nothing is drawn in has no indices.
	struct WallViewStrip {
		std::uint16_t	  chunk = 0;
		assets::ViewStrip range;
		/// Its stretch of WallView::doorPieces.
		std::uint32_t firstDoorPiece = 0;
		std::uint32_t doorPieceCount = 0;
	};

	/// A range of a strip that goes by what a door shows (section 7.10): part of the strip's own range of its chunk's
	/// mesh, left out while the door shows open, or a range of the chunk's `whenOpen`, drawn only then.
	struct WallDoorPiece {
		construction::OpeningId door{};
		bool					open = false;
		std::uint32_t			firstIndex = 0;
		std::uint32_t			indexCount = 0;
		/// The index of the chunk's mesh it is drawn before, or for a part of that mesh its own first.
		std::uint32_t at = 0;
	};

	/// One draw of a run of strips: a range of the chunk's mesh, or of its `whenOpen`.
	struct WallDrawRange {
		bool		  open = false;
		std::uint32_t firstIndex = 0;
		std::uint32_t indexCount = 0;

		bool operator==(const WallDrawRange&) const = default;
	};

	/// What a build did, by count. A test holds the build's growth with a graph's walls to these, where a clock would
	/// follow the machine.
	struct WallBuildWork {
		/// Ring points handed to polygon booleans: the silhouette's union, and a clipped join's pieces (section 5.3).
		/// The points given, not the crossings the booleans find among them.
		std::uint64_t booleanPoints = 0;
		/// Highlight band pieces cut against a cap triangle (section 7.3).
		std::uint64_t highlightClips = 0;
	};

	struct WallView {
		std::vector<WallViewChunk> chunks;
		/// One a strip of the cut, in its order: ascending anchor, each chunk's strips contiguous index ranges.
		std::vector<WallViewStrip> strips;
		/// Strip by strip, each strip's in the order they are drawn.
		std::vector<WallDoorPiece> doorPieces;
		std::uint32_t			   vertexCount = 0;		///< of the chunks' meshes
		std::uint32_t			   openVertexCount = 0; ///< of their `whenOpen`
		WallBuildWork			   work;
		/// Why the graph has no view and is drawn as bare lines, every region's problem named in the one log line;
		/// empty when built.
		std::string error;
		/// The openings whose notch did not fit its wall's outline and are drawn flush on it instead, in one log line;
		/// empty when every notch is cut.
		std::string warning;
	};

	/// The draws, in order, of `strips`, consecutive ones of one chunk, while the doors in `openDoors` show open and every
	/// other door shut. With none of theirs open it is the one range the strips are.
	void wallDrawRanges(
		std::span<const WallViewStrip> strips, std::span<const WallDoorPiece> doorPieces,
		const std::unordered_set<construction::OpeningId>& openDoors, std::vector<WallDrawRange>& out
	);

	/// Walls that stand as one, as a prism: what is drawn of them, and what the player visibility cover covers of it.
	struct WallPrism {
		std::vector<std::vector<geometry::RegionEdge>> loops; ///< the outline, its runs on one line joined
		std::vector<std::vector<std::int64_t>>		   insetsMm; ///< per loop and edge
		std::vector<std::int64_t>					   segmentInsetMm; ///< per segment, the most of any of its edges
		geometry::InsetOutline						   outline;
	};

	/// The prism of the loops of a region of `shape`: its edges joined, each given its inset from `taperMm`, per segment,
	/// and the outline inset by them. A visible face narrower than `faceMinimum` metres on the screen, up which the walls
	/// rise by `liftMeters`, is held at it. A loop with a part narrower than its insets (what is left of a short wall, at a
	/// join) can inset away to a defect: that loop then stands straight, with no taper, and the others keep theirs. The
	/// outline is not simple when it is a defect even so.
	[[nodiscard]] WallPrism wallPrism(
		const construction::WallGraphShape& shape, std::vector<std::vector<geometry::RegionEdge>> loops, std::span<const std::int64_t> taperMm,
		double liftMeters, double faceMinimum
	);

	/// Per loop and edge of a prism, its face: rings on the ground, each point with how far up it is.
	using WallFaces = std::vector<std::vector<std::vector<std::vector<geometry::RaisedPoint>>>>;
	[[nodiscard]] WallFaces wallFaces(const WallPrism& prism);

	/// Builds the view. A region at step 0 has nothing standing: a blueprint one is its wireframe alone, and a built
	/// one, torn down to nothing, draws nothing.
	[[nodiscard]] WallView buildWallView(const WallBuild& build);

} // namespace worldview
