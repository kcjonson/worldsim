#pragma once

// A figure's mesh as it is kept and drawn (docs/technical/rendering/skeleton-figures.md, section 5.14). A colony keeps
// thousands, one a body, pose, and turn, so a vertex is six bytes here where FigureMesh's is twenty-four: its place
// in whole steps of a fifth of a millimetre, and its colour as a place in the mesh's own short list. With the
// indices, which are as they were, a mesh is under half the bytes.

#include "assets/figure/FigureMesh.h"
#include "assets/figure/FigureSlices.h"

#include <cedar/graphics/Color.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace assets {

	struct PackedFigureMesh {
		struct Vertex {
			int16_t	 x = 0;
			int16_t	 y = 0;
			uint16_t color = 0; ///< into `palette`
		};

		/// 0.2 mm a step: a fiftieth of a pixel at the nearest zoom, and 6.5 m of reach either side of the origin.
		static constexpr float kStepsPerMeter = 5000.0F;

		/// FigureMesh::mesh, in painting order.
		std::vector<Vertex>		  vertices;
		std::vector<uint16_t>	  indices;
		std::vector<cedar::Color> palette;
		/// FigureMesh::slices: empty for a figure drawn as one record.
		std::vector<FigureSlice> slices;
		/// FigureMesh::carry: set for a figure carrying something, whose mesh is two runs about it.
		std::optional<FigureCarry> carry;
		/// As FigureMesh's.
		bool	  paintsPastOutline = false;
		glm::vec2 crown{0.0F};
		float	  frontGroundY = 0.0F;
		float	  minX = 0.0F;
		float	  maxX = 0.0F;
		int		  orderLoops = 0;

		/// A vertex in view metres from the figure's origin.
		[[nodiscard]] glm::vec2 point(const Vertex& vertex) const {
			return {static_cast<float>(vertex.x) / kStepsPerMeter, static_cast<float>(vertex.y) / kStepsPerMeter};
		}
		/// What the mesh holds, for a table bounded by size.
		[[nodiscard]] size_t bytes() const;
	};

	/// `mesh` packed, its outline hulls left behind. None for a mesh with a vertex further from the origin than the
	/// steps reach, or with more colours than a vertex's 16-bit place names.
	[[nodiscard]] std::optional<PackedFigureMesh> packFigureMesh(const FigureMesh& mesh);

} // namespace assets
