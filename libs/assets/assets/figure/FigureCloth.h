#pragma once

// A garment's cut drawings wrapped onto a posed figure (docs/technical/rendering/garment-slots.md, sections 3 to 5).
// What a slot lies on is only the point a place on its template is at.

#include "assets/ViewProjection.h"
#include "assets/figure/FigureDef.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <vector>

namespace assets {

	/// A cut slot as it is worn: a mirrored one lies the other way across.
	struct WornCut {
		const ClothCut* cut = nullptr;
		bool			mirrored = false;
	};

	/// The cells of `inner` that cloth over it hides: some one cut of `over` is full there and in every cell round it,
	/// since at the figure's edge an inner layer can show past the outer. All are of one slot and level; one on another
	/// grid hides nothing.
	[[nodiscard]] CoveredCells coveredCells(const WornCut& inner, std::span<const WornCut> over);

	/// The cells of `one` that any of `others` has some cloth in. All are of one slot and level, as for coveredCells.
	[[nodiscard]] CoveredCells clothedCells(const WornCut& one, std::span<const WornCut> others);

	/// A stretch of a slot's template, down it, whose skin can be seen.
	struct BareSpan {
		float from = 0.0F;
		float to = 0.0F;
		bool  topCrossed = false; ///< cloth goes all the way round at its top, so nothing past there shows
		bool  bottomCrossed = false;
	};

	/// The rows whose skin can be seen under all of `worn`: those not full front and back, each cell in any of them,
	/// and a little of a full row beside one. The first's grid is the one looked at.
	[[nodiscard]] std::vector<BareSpan> bareSpans(std::span<const WornCut> worn);

	/// Which patches of one colour are joined, where that is about convex: for a view too far to see cloth bend.
	enum class JoinedPatches : uint8_t {
		None,
		AlongRows, ///< a shape's own in a row
		All,	   ///< those, and then any over the rows and both sides
	};

	struct ClothWrapArgs {
		const ClothCut& cut;
		size_t			firstRow = 0; ///< of the grid: a part wears its own rows of a slot
		size_t			rowCount = 0;
		bool			mirrored = false;
		/// Where a place on a side's template is in the world. x a little past a side's edge is on the other side, and
		/// a point runs on, left to right and top to bottom, as the cloth seen from outside does (the other way across
		/// when `mirrored`).
		std::function<glm::vec3(SlotSide, glm::vec2)> place;
		ViewProjection								  view;
		std::span<const cedar::Color>				  colors; ///< the garment's, as worn
		const CoveredCells*							  leftOut = nullptr; ///< of the near side
		const CoveredCells*							  linesLeftOut = nullptr; ///< where its drawn edges aren't wanted
		/// Keeps the cloth that faces away too, as the far side.
		bool										  keepFarSide = false;
		JoinedPatches								  joined = JoinedPatches::None;
		/// The surface is a ball: nowhere in front of itself, with no fold in it.
		bool										  ball = false;
		/// The mean depth of the hollows in a shape's edge that its outline may run across, in view metres. It
		/// matters where the outlines go over something else: a part's own go under all that is on it.
		float										  hollow = std::numeric_limits<float>::max();
	};

	/// A convex piece of cloth on the screen, in view metres.
	struct ClothPatch {
		std::vector<glm::vec2> ring;
		cedar::Color		   color;
		bool				   big = false; ///< of an outlined shape, not a mark
		bool				   stroke = false;
		uint32_t			   shape = 0; ///< its place among its side's
		bool				   atEdge = false; ///< ClothPiece's
	};

	/// The cloth that is seen from one side of it.
	struct ClothFace {
		std::vector<ClothPatch>				patches; ///< in painting order
		std::vector<std::vector<glm::vec2>> hulls;	 ///< round what a big shape has in a row, and little else
		std::vector<std::vector<glm::vec2>> lines;	 ///< the drawn edges
	};

	struct WrappedCloth {
		ClothFace nearSide; ///< what faces the viewer
		ClothFace farSide;	///< what faces away, if kept
	};

	/// Wraps some rows of a cut slot. The surface is asked for the grid's corners alone: what is inside a cell is
	/// between its four, so two pieces that share an edge go on sharing it.
	[[nodiscard]] WrappedCloth wrapCloth(const ClothWrapArgs& args);

} // namespace assets
