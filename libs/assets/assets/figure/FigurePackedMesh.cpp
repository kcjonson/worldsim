#include "assets/figure/FigurePackedMesh.h"

#include "assets/figure/FigureMesh.h"

#include <array>
#include <cmath>
#include <limits>
#include <map>

namespace assets {

	size_t PackedFigureMesh::bytes() const {
		return sizeof(PackedFigureMesh) + vertices.capacity() * sizeof(Vertex) + indices.capacity() * sizeof(uint16_t) +
			   palette.capacity() * sizeof(cedar::Color) + slices.capacity() * sizeof(FigureSlice);
	}

	std::optional<PackedFigureMesh> packFigureMesh(const FigureMesh& mesh) {
		PackedFigureMesh packed{
			.indices = mesh.mesh.indices,
			.slices = mesh.slices,
			.carry = mesh.carry,
			.paintsPastOutline = mesh.paintsPastOutline,
			.crown = mesh.crown,
			.frontGroundY = mesh.frontGroundY,
			.minX = mesh.minX,
			.maxX = mesh.maxX,
			.orderLoops = mesh.orderLoops,
		};
		packed.indices.shrink_to_fit();
		packed.vertices.reserve(mesh.mesh.vertices.size());
		std::map<std::array<float, 4>, uint16_t> places;
		std::array<float, 4>					 previous{};
		uint16_t								 place = 0;
		constexpr float							 kReach = static_cast<float>(std::numeric_limits<int16_t>::max());
		for (size_t index = 0; index < mesh.mesh.vertices.size(); ++index) {
			const float x = std::round(mesh.mesh.vertices[index].x * PackedFigureMesh::kStepsPerMeter);
			const float y = std::round(mesh.mesh.vertices[index].y * PackedFigureMesh::kStepsPerMeter);
			if (!(std::abs(x) <= kReach && std::abs(y) <= kReach)) {
				return std::nullopt;
			}
			const cedar::Color&		   color = mesh.mesh.colors[index];
			const std::array<float, 4> channels{color.r, color.g, color.b, color.a};
			// A shape's vertices share one colour, so most are the last one's.
			if (index == 0 || channels != previous) {
				const auto [found, added] = places.try_emplace(channels, static_cast<uint16_t>(packed.palette.size()));
				if (added) {
					// A colour's place is 16 bits.
					if (packed.palette.size() > std::numeric_limits<uint16_t>::max()) {
						return std::nullopt;
					}
					packed.palette.push_back(color);
				}
				place = found->second;
				previous = channels;
			}
			packed.vertices.push_back({.x = static_cast<int16_t>(x), .y = static_cast<int16_t>(y), .color = place});
		}
		packed.palette.shrink_to_fit();
		return packed;
	}

} // namespace assets
