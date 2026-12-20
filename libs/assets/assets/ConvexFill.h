#pragma once

// Triangles put together with 32-bit indices, and the convex fill and tone that item views and figures share. A
// builder's mesh becomes a 16-bit cedar::TessellatedMesh at its end.

#include <cedar/graphics/Color.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace assets {

	struct TriangleWork {
		std::vector<glm::vec2>	  positions;
		std::vector<cedar::Color> colors;
		std::vector<uint32_t>	  indices;

		uint32_t add(glm::vec2 position, cedar::Color color) {
			positions.push_back(position);
			colors.push_back(color);
			return static_cast<uint32_t>(positions.size() - 1);
		}

		void append(const cedar::TessellatedMesh& mesh) {
			const auto base = static_cast<uint32_t>(positions.size());
			for (size_t i = 0; i < mesh.vertices.size(); ++i) {
				add(mesh.vertices[i], mesh.hasColors() ? mesh.colors[i] : cedar::Color::white());
			}
			for (const uint16_t index : mesh.indices) {
				indices.push_back(base + index);
			}
		}
	};

	/// A colour's channels times `shade`, its alpha kept.
	[[nodiscard]] inline cedar::Color shaded(cedar::Color color, float shade) {
		return {std::min(color.r * shade, 1.0F), std::min(color.g * shade, 1.0F), std::min(color.b * shade, 1.0F), color.a};
	}

	/// Appends a convex ring as a fan of triangles in one colour.
	inline void appendConvexFill(std::span<const glm::vec2> ring, cedar::Color color, TriangleWork& out) {
		if (ring.size() < 3) {
			return;
		}
		const uint32_t first = out.add(ring[0], color);
		uint32_t	   previous = out.add(ring[1], color);
		for (size_t i = 2; i < ring.size(); ++i) {
			const uint32_t current = out.add(ring[i], color);
			out.indices.insert(out.indices.end(), {first, previous, current});
			previous = current;
		}
	}

} // namespace assets
