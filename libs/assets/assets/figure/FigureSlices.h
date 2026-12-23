#pragma once

// A figure seated in an item, cut into slices (docs/technical/rendering/skeleton-figures.md, section 5.9). At most
// turns part of a chair is behind its sitter and part in front, so he cannot be one record of the depth-sorted
// stream. The item's depth strips are records already, each a band of screen columns with a key. The figure's
// triangles are cut at the bands' edges, and in each band every part of him goes before the band's strips, between
// two of them, or after them all, by which of them it is nearer the viewer than. What is before every strip of its
// band is drawn before the whole item, what is after every one after the whole item, and what is between two just
// after the nearer. What is keyed alike is one slice: one record.

#include "assets/ConvexFill.h"
#include "assets/ItemView.h"
#include "assets/PartsAsset.h"
#include "assets/ViewProjection.h"
#include "assets/figure/FigureOrder.h"

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace assets {

	/// One depth strip of the item a figure sits in, in metres from the figure's origin on the ground.
	struct SeatStrip {
		uint32_t layoutStrip = 0; ///< its place in the item's strip layout
		float	 anchorLocalY = 0.0F; ///< its depth key from the item's pivot (ItemStrip::anchorLocalY)
		float	 minX = 0.0F;	  ///< its bands on the screen; -infinity and +infinity at the item's first and last
		float	 maxX = 0.0F;
		/// Spheres that stand for the parts drawn in it, as a figure's part has (section 5.8).
		std::vector<OrderProxy> proxies;
	};

	/// The item a figure sits in: its strips that hold a part with height, in the layout's order, which is their keys'.
	struct FigureSeat {
		std::vector<SeatStrip> strips;
	};

	/// The seat a parts item at `turnRadians` is to a figure whose origin is `itemFromFigure` from the item's pivot
	/// (the pivot less the origin, metres on the ground).
	[[nodiscard]] FigureSeat figureSeat(const PartsAsset& parts, const StripLayout& layout, float turnRadians, glm::vec2 itemFromFigure);

	/// The most vertices one slice has: its indices are 16 bits.
	inline constexpr size_t kMostSliceVertices = 65535;

	/// A slice of a seated figure's mesh: what of him is drawn at one place among the item's strips.
	struct FigureSlice {
		uint32_t layoutStrip = 0; ///< the strip of the item's layout it is keyed by
		bool	 before = false;  ///< drawn before that strip, the item's first, and so before the whole item
		bool	 afterItem = false; ///< drawn after that strip, the item's last, and so after the whole item
		float	 anchorLocalY = 0.0F; ///< that strip's depth key from the item's pivot
		/// For a slice before or after the whole item: how far toward the viewer its parts stand, at most, in metres
		/// on the ground from the figure's origin. It is keyed there when that is further from the item than the
		/// item's own edge, so what stands between his feet and his chair is drawn on the right side of them.
		float frontY = 0.0F;
		/// Its triangles, a run of the mesh's indices, and the run of vertices they name. Its indices count from
		/// `firstVertex`.
		uint32_t firstIndex = 0;
		uint32_t indexCount = 0;
		uint32_t firstVertex = 0;
		uint32_t vertexCount = 0;

		[[nodiscard]] bool sameKey(const FigureSlice& other) const {
			return layoutStrip == other.layoutStrip && before == other.before && afterItem == other.afterItem;
		}
		/// Whether it is drawn no later than `other` among the item's strips.
		[[nodiscard]] bool notAfter(const FigureSlice& other) const {
			return before || other.afterItem || (!afterItem && !other.before && layoutStrip <= other.layoutStrip);
		}
	};

	/// What one part of a figure drew: its spheres, the indices it appended, and the outline hulls it added.
	struct SlicePiece {
		std::vector<OrderProxy> proxies;
		size_t					firstIndex = 0;
		size_t					indexCount = 0;
		size_t					firstHull = 0;
		size_t					hullCount = 0;
	};

	struct SlicedFigure {
		TriangleWork			 work;	 ///< the triangles slice by slice, in painting order within each, each slice's indices from its own first vertex
		std::vector<FigureSlice> slices; ///< in the order they are drawn: before the first strip, then after each in turn
		/// The outline hulls cut at the bands' edges, and the slice each is of.
		std::vector<std::vector<glm::vec2>> hulls;
		std::vector<uint32_t>				hullSlices;
	};

	/// Cuts a figure's triangles and outline hulls, drawn piece by piece in painting order, into slices among the
	/// strips of `seat`. A piece's slice in a band is the last of the band's strips it is nearer than, and never
	/// earlier than that of a piece painted before it over the same part of the screen, so his own order holds. What
	/// is drawn at one place and has more than `mostSliceVertices` vertices is more than one slice there. `seat`
	/// has a strip.
	[[nodiscard]] SlicedFigure sliceFigure(
		const TriangleWork& work, std::span<const std::vector<glm::vec2>> hulls, std::span<const SlicePiece> pieces, const FigureSeat& seat,
		const ViewProjection& view, size_t mostSliceVertices = kMostSliceVertices
	);

	/// The outline of a sliced figure, cut so each slice has the lines that lie on its own hulls: `rings` is the union
	/// of the hulls, closed, and the answer is open lines by slice, in the hulls' metres.
	[[nodiscard]] std::vector<std::vector<std::vector<glm::vec2>>> sliceOutline(
		std::span<const std::vector<glm::vec2>> rings, std::span<const std::vector<glm::vec2>> hulls, std::span<const uint32_t> hullSlices, size_t sliceCount
	);

} // namespace assets
