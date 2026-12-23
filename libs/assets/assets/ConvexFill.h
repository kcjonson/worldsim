#pragma once

// Triangles put together with 32-bit indices, and the convex rings, fill, and tone that item views and figures share.
// A builder's mesh becomes a 16-bit cedar::TessellatedMesh at its end.

#include <cedar/graphics/Color.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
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

	/// A ring's area: above 0 when it turns from x toward y.
	[[nodiscard]] inline float signedArea(std::span<const glm::vec2> ring) {
		float area = 0.0F;
		for (size_t i = 0; i < ring.size(); ++i) {
			const glm::vec2 current = ring[i];
			const glm::vec2 next = ring[i + 1 < ring.size() ? i + 1 : 0];
			area += current.x * next.y - next.x * current.y;
		}
		return area / 2.0F;
	}

	/// Whether `point` is in a convex ring or on its edge. `turn` is 1 for a ring of area above 0, and -1 for one below.
	[[nodiscard]] inline bool insideConvex(std::span<const glm::vec2> ring, float turn, glm::vec2 point) {
		for (size_t i = 0; i < ring.size(); ++i) {
			const glm::vec2 edge = ring[(i + 1) % ring.size()] - ring[i];
			if (turn * (edge.x * (point.y - ring[i].y) - edge.y * (point.x - ring[i].x)) < 0.0F) {
				return false;
			}
		}
		return true;
	}

	/// The part of a convex ring where `inside` is not negative, into `out`. `inside` is linear between the ring's
	/// corners, and `at` is where a corner is. Two rings that share an edge share the point it is cut at.
	template <typename Corner, typename At, typename Inside>
	void keptPart(std::span<const Corner> ring, const At& at, const Inside& inside, std::vector<glm::vec2>& out) {
		out.clear();
		for (size_t i = 0; i < ring.size(); ++i) {
			const Corner&	current = ring[i];
			const Corner&	next = ring[(i + 1) % ring.size()];
			const float		here = std::invoke(inside, current);
			const float		there = std::invoke(inside, next);
			const glm::vec2 from = std::invoke(at, current);
			const glm::vec2 to = std::invoke(at, next);
			if (here >= 0.0F) {
				out.push_back(from);
			}
			if (here > 0.0F && there < 0.0F) {
				out.push_back(from + (to - from) * (here / (here - there)));
			} else if (here < 0.0F && there > 0.0F) {
				out.push_back(to + (from - to) * (there / (there - here)));
			}
		}
	}

	/// Appends a convex ring as a fan of triangles in one colour.
	inline void appendConvexFill(std::span<const glm::vec2> ring, cedar::Color color, TriangleWork& out) {
		if (ring.size() < 3) {
			return;
		}
		const auto	 first = static_cast<uint32_t>(out.positions.size());
		const size_t firstIndex = out.indices.size();
		out.positions.insert(out.positions.end(), ring.begin(), ring.end());
		out.colors.insert(out.colors.end(), ring.size(), color);
		out.indices.resize(firstIndex + (ring.size() - 2) * 3);
		uint32_t* index = out.indices.data() + firstIndex;
		for (uint32_t corner = 2; corner < ring.size(); ++corner) {
			*index++ = first;
			*index++ = first + corner - 1;
			*index++ = first + corner;
		}
	}

} // namespace assets
