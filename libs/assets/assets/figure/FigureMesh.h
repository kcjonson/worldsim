#pragma once

// A skeleton figure's mesh at one pose (docs/technical/rendering/skeleton-figures.md, section 5): the clip posed, the
// parts lofted and dressed, ordered back to front, and drawn as triangles with their rims, tones, seams, and marks.
//
// There is one figure, cut for each of its def's <detailLevels>: a node of its data is drawn at a level when its
// `lod` is at or below the level's density (FigureDef.h), and how finely a level is cut is the def's <tessellation>.

#include "assets/ViewConfig.h"
#include "assets/ViewProjection.h"
#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureCover.h"
#include "assets/figure/FigureDef.h"
#include "assets/figure/FigureLoft.h"
#include "assets/figure/FigurePose.h"
#include "assets/figure/FigureSlices.h"

#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace assets {

	/// Something carried in both arms against the chest (section 4.11): the box it fills, as half sizes in metres.
	/// It turns with him.
	struct FigureCarried {
		float halfWidth = 0.0F; ///< across its carrier
		float halfDepth = 0.0F; ///< out from his chest
		float halfHeight = 0.0F;
	};

	/// Where a mesh's carried thing is drawn, and the run of the mesh painted before it: the rest is painted after.
	struct FigureCarry {
		glm::vec2 point{0.0F}; ///< its middle, in the mesh's frame
		uint32_t  indexCount = 0;
		bool	  handsOver = false; ///< his hands reach past its far face, so they are painted after it
	};

	struct FigureMeshArgs {
		const FigureDef&  figure;
		const FigureBody& body; ///< resolveBody's, for this figure
		/// What is worn, innermost first (wornGarment); empty for the bare body.
		std::span<const FigureWorn> outfit;
		const ClipDef&				clip;
		float						phase = 0.0F; ///< cycles of the clip; only its fraction counts
		/// Clockwise seen from above, 0 facing the viewer (down the screen).
		float	   turnRadians = 0.0F;
		FigurePins pins;
		/// The cloth spread over a lying figure (section 5.16), in its own frame before its turn; null for none, and
		/// not read for a clip that does not lie.
		const CoverCloth* cloth = nullptr;
		/// The item a seated figure sits in (section 5.9), which cuts its mesh into slices; null for none, and not read
		/// for a clip that is not seated.
		const FigureSeat* seat = nullptr;
		/// What he carries in both arms; null for nothing, and not read for a clip whose hands do not hold. The thing
		/// is not in the mesh: the mesh says where it goes and is cut in two about it (FigureMesh::carry).
		const FigureCarried* carried = nullptr;
		/// The mood's stance laid over the clip (section 4.10); null for the clip alone.
		const PostureDef* posture = nullptr;
		/// The face; null for the clip's own, else the posture's, else `content`.
		const ExpressionDef* expression = nullptr;
		/// An index into the figure's detailLevels (detailLevelFor).
		uint8_t level = 0;
		/// Also return the outline hulls, which costs a second build when `level` is not the reference level.
		bool			  outlineHulls = false;
		/// What he is looked at from. The strips of a `seat` are the game view's, so from the front he is given none.
		Viewpoint		  viewpoint = Viewpoint::Game;
		const ViewConfig& view;
	};

	struct FigureMesh {
		/// Triangles with a colour a vertex, in view metres (x right, y down the screen) from the figure's origin on
		/// the ground: the point under its root joint, or under its head's centre for a lying clip. In painting order.
		cedar::TessellatedMesh mesh;
		/// Its own, that no other mesh built since the program began has: what the GPU holds of it is kept by it.
		uint64_t number = 0;
		/// The convex polygons whose union is the figure's outline, rims included, in the mesh's frame, cut at the
		/// reference level (referenceDetailLevel) whatever level the mesh is. Empty unless asked for.
		std::vector<std::vector<glm::vec2>> outlineHulls;
		/// A figure seated in an item: the mesh slice by slice, each a record of its own among the item's strips, and
		/// the slice each outline hull is of. Empty for a figure drawn as one record.
		std::vector<FigureSlice> slices;
		std::vector<uint32_t>	 hullSlices;
		/// Set for a figure carrying something: the thing is a record of its own between the mesh's two runs.
		std::optional<FigureCarry> carry;
		/// The mesh paints outside the outline hulls: a cover's flat shapes round the figure. An outline drawn behind
		/// such a mesh would be hidden by it.
		bool paintsPastOutline = false;
		/// The top of the head and its hair on the screen, in the mesh's frame: where a marker above the head stands.
		glm::vec2 crown{0.0F};
		/// The largest ground y of the drawn joints, from the origin: the point of a lying figure nearest the viewer,
		/// which its depth key is (section 5.9).
		float frontGroundY = 0.0F;
		/// How far the mesh reaches left and right of the origin: the columns of the screen the figure is drawn in.
		float minX = 0.0F;
		float maxX = 0.0F;
		/// Parts the order had to draw before something they follow (FigureOrder.h); 0 for a clean order.
		int orderLoops = 0;
		/// The detail level drawn: the one asked for, or the finest under it whose vertices 16-bit indices reach.
		uint8_t level = 0;
		/// Why there is no mesh: the level is not one of the figure's, or even the coarsest has more vertices than
		/// 16-bit indices reach. Empty for a mesh.
		std::string error;
	};

	/// The pose the mesh of `args` is built on: its clip at its phase under its posture, turned and pinned.
	[[nodiscard]] FigurePose poseOf(const FigureMeshArgs& args);

	/// The mesh's `orderLoops` alone, without the work of drawing it. `level` must be one of the figure's.
	[[nodiscard]] int figureOrderLoops(const FigureMeshArgs& args);

	/// The mesh of the figure `args` describe, or the error that says why there is none.
	[[nodiscard]] FigureMesh buildFigureMesh(const FigureMeshArgs& args);

} // namespace assets
