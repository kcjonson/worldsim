#pragma once

// Item views (docs/technical/rendering/rotatable-placed-items.md, sections 2, 3, 6, and 7): everything drawn for
// one parts def at one turn and one detail level, built on the CPU, and the strip layout that cuts it into depth
// strips. Pure functions of the def and the view config, safe on any thread while no load or clear runs.

#include "assets/AssetDefinition.h"
#include "assets/MeshSilhouette.h"
#include "assets/PartsAsset.h"
#include "assets/TurnQuanta.h"
#include "assets/ViewConfig.h"

#include <cedar/math/AffineTransform2D.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace assets {

	// ─── Faces and shading (sections 6.3 and 7) ──────────────────────────────────────────────────────────

	/// A side face that shows at a turn: its outward plan normal points down the screen.
	struct VisibleFace {
		uint32_t	placement = 0;
		uint32_t	face = 0;	   ///< into the part's faces
		glm::vec2	left{0.0F};	   ///< A: the face's left end seen from outside it, on the ground, in the item frame turned
		glm::vec2	right{0.0F};   ///< B
		glm::vec2	normal{0.0F};  ///< outward, turned
		/// Maps a drawing point (u along the face from its left end, v down from the part's top), in metres, onto
		/// the screen relative to the pivot.
		cedar::AffineTransform2D matrix;
		float						  shade = 1.0F;
		/// False when the projected width is under faceDetailMinWidthMeters (or the face has no drawing): the
		/// face draws its plain rectangle.
		bool drawsArt = false;
	};

	/// Every visible side face at a turn, placement by placement, faces in winding order; each face's shade is its
	/// faceTone (section 7).
	[[nodiscard]] std::vector<VisibleFace> visibleFaces(const PartsAsset& parts, float turnRadians, const ViewConfig& config);

	// ─── Strip layouts (section 6.7) ──────────────────────────────────────────────────────────────────────

	/// A placement's triangles between two screen x values (relative to the pivot), which go to one strip.
	struct StripPiece {
		uint32_t placement = 0;
		float	 minX = 0.0F; ///< -infinity at the first band
		float	 maxX = 0.0F; ///< +infinity at the last band
	};

	/// One depth strip: an interval of the collider within one band, or a merged run of them, or the flat strip.
	struct ItemStrip {
		/// The largest plan y of its interval's southern edge within its bands (the largest of a merged run);
		/// the lowest float for the flat strip.
		float anchorLocalY = 0.0F;
		/// The largest plan y of its interval's northern edge within its bands (DepthStrip::backLocalY); unused for the
		/// flat strip.
		float backLocalY = 0.0F;
		/// Its screen box relative to the pivot, which holds its triangles at every level.
		float minX = 0.0F;
		float maxX = 0.0F;
		float minY = 0.0F;
		float maxY = 0.0F;
		/// The x range of its bands, where the selection outline is cut (section 15): -infinity and +infinity at the
		/// layout's first and last band, and both for the flat strip.
		float bandMinX = 0.0F;
		float bandMaxX = 0.0F;
		bool  flat = false;
		/// Each placement's triangles in it, by x range, ordered by placement then x.
		std::vector<StripPiece> pieces;
	};

	/// Where an item is cut into depth strips at a turn: the flat strip first (when the item has flat parts on
	/// the ground), then ascending anchorLocalY, ties left to right.
	struct StripLayout {
		uint32_t			   turnQuanta = 0;
		std::vector<ItemStrip> strips;
	};

	/// The strip layout of a parts def at a turn, from its collider and footprints alone: no drawing is read and
	/// nothing is tessellated, so it is cheap enough for the main thread. Empty for a def that isn't parts.
	[[nodiscard]] StripLayout stripLayout(const AssetDefinition& def, uint32_t turnQuanta, const ViewConfig& config);

	/// Where each strip of a layout draws, as vector polygons (section 15), by strip: each of its pieces is the piece's
	/// placement footprint between the piece's x values, lifted as the view lifts it (its sides from the part's bottom to
	/// its top, and its top), as one convex polygon, which holds the piece's triangles but for the outline's reach.
	/// What the selection outline's cuts and a click on overlapping items are both told apart by.
	[[nodiscard]] std::vector<std::vector<std::vector<glm::vec2>>> stripRegions(
		const PartsAsset& parts, const StripLayout& layout, float turnRadians, const ViewConfig& config
	);

	/// Where one placement draws at a turn, relative to the pivot: its whole footprint lifted as a strip's piece is, as
	/// one convex polygon. Empty for a placement of a part the loader left out. What the asset manager marks a part
	/// picked in its parts list with.
	[[nodiscard]] std::vector<glm::vec2> placementRegion(const PartsAsset& parts, size_t placement, float turnRadians, const ViewConfig& config);

	/// How far a point (relative to the pivot) lies outside a strip's region: the least over its polygons, 0 inside one.
	[[nodiscard]] float distanceOutsideStrip(const std::vector<std::vector<glm::vec2>>& region, glm::vec2 point);

	/// A strip layout the registry keeps for a template at a turn (AssetRegistry::stripLayout), which an item's
	/// stream records point into (section 8).
	struct ItemLayout {
		uint32_t	templateId = 0;
		uint32_t	turnQuanta = 0;
		/// Its place among the layouts kept since the last clear, from 0.
		uint32_t	id = 0;
		StripLayout layout;
	};

	// ─── Views (section 6) ────────────────────────────────────────────────────────────────────────────────

	/// A view's past this many vertices is an error (16-bit indices).
	inline constexpr uint32_t kMaxViewVertices = 65535;
	/// Validation rule 12: a view at a turn rule12Turns names, at the finest level, stays under this.
	inline constexpr uint32_t kMaxStopViewVertices = 49152;
	/// Rule 12's stops, every 15 degrees.
	inline constexpr uint32_t kRule12StopQuanta = 1500;

	/// The turns rule 12 builds a parts def's view at: every 15 degree stop, and one turn inside each interval between the
	/// turns where a face with a drawing starts or stops drawing it (its projected width reaching faceDetailMinWidthMeters).
	/// Which faces show art is fixed within such an interval but can differ from both stops round it (two art faces whose
	/// normals are nearly opposite both show only in a window a few degrees wide), so the stops alone would miss a view
	/// that draws both.
	[[nodiscard]] std::vector<uint32_t> rule12Turns(const PartsAsset& parts, const ViewConfig& config);

	/// How many of rule 12's `turns` a placement's face draws its art in, once it has a drawing.
	[[nodiscard]] size_t turnsShowingArt(const PartsAsset& parts, size_t placement, size_t face, const std::vector<uint32_t>& turns, const ViewConfig& config);

	/// One depth strip of a built view: its triangles are indices [firstIndex, firstIndex + indexCount).
	struct ViewStrip {
		uint32_t firstIndex = 0;
		uint32_t indexCount = 0;
		float	 anchorLocalY = 0.0F;
		float	 minX = 0.0F;
		float	 maxX = 0.0F;
		float	 minY = 0.0F;
		float	 maxY = 0.0F;
		bool	 flat = false;
	};

	/// An item's selection silhouette at a turn (section 15): its rings and hit region, in pivot millimetres with the
	/// turn in them, and the rings cut at the strips' band edges into open lines, each strip's in its own entry, so the
	/// outline draws at the strips' depths. Within a band of several strips (the two sides of a notch) a line goes to
	/// the strip whose lifted part footprints it lies on.
	struct ItemSilhouette {
		AssetSilhouette silhouette;
		/// By strip, in the layout's order: open lines in metres relative to the pivot.
		std::vector<std::vector<std::vector<glm::vec2>>> stripLines;
	};

	/// Why a build refused a view.
	enum class ViewRefusal : uint8_t {
		None,
		PastLimit,	 ///< past kMaxViewVertices; the build stopped once it passed
		LostShape,	 ///< a shape of a drawing tessellated to no fill or no stroke, which would draw the view without it
		Unbuildable, ///< not a parts def, or no such level
	};

	struct ItemView {
		uint32_t turnQuanta = 0;
		uint8_t	 level = 0;
		/// Triangles with per-vertex colours, in metres relative to the pivot, the turn applied. No MeshParts.
		cedar::TessellatedMesh mesh;
		/// In the layout's order, each a contiguous index range; together they cover every index once.
		std::vector<ViewStrip> strips;
		/// How far from the pivot anything drawn at any turn reaches (section 6.9).
		float reachMeters = 0.0F;
		/// Why there is no view (past kMaxViewVertices, an unknown level, not a parts def), as the one line a path that draws
		/// views logs for it, naming the def, the turn, the level, and what to do; empty when built.
		std::string error;
		ViewRefusal refusal = ViewRefusal::None;
		/// How many vertices it has; when it is refused for being past kMaxViewVertices, the count past it at which the
		/// build stopped.
		uint32_t vertexCount = 0;
	};

	/// A detail level as the asset manager names it, by its density ("80 px/m"), or "its one level" for a def without levels.
	[[nodiscard]] std::string detailLevelName(const AssetDefinition& def, uint8_t level);

	/// Builds a parts def's view at a turn and one of its detail levels (0 for a def without levels). A refusal logs
	/// nothing: its error is the one line the path that draws it logs, once, as it holds the failure (rule 12's builds
	/// report through validation instead).
	[[nodiscard]] ItemView buildItemMesh(const AssetDefinition& def, uint32_t turnQuanta, uint8_t level, const ViewConfig& config);

	/// A parts def's selection silhouette at a turn (section 15), from its footprints alone, no drawing read and
	/// nothing tessellated: each placement's footprint lifted from its bottom to its top, as one convex polygon, grown
	/// by the outline's reach, and all of them unioned. That holds everything the view draws.
	[[nodiscard]] ItemSilhouette buildItemSilhouette(const AssetDefinition& def, uint32_t turnQuanta, const ViewConfig& config);

	/// The farthest any drawn point of a parts item reaches from its pivot at any turn: the largest |p| +
	/// top * heightRatio over every placed footprint vertex p, plus the outline's reach at the widest of its levels.
	/// 0 for a def that isn't parts.
	[[nodiscard]] float itemReachMeters(const AssetDefinition& def, const ViewConfig& config);

} // namespace assets
