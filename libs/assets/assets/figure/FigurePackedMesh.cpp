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
		constexpr float							 kReach = static_cast<float>(std::numeric_limits<int16_t>::max());
		for (size_t index = 0; index < mesh.mesh.vertices.size(); ++index) {
			const float x = std::round(mesh.mesh.vertices[index].x * PackedFigureMesh::kStepsPerMeter);
			const float y = std::round(mesh.mesh.vertices[index].y * PackedFigureMesh::kStepsPerMeter);
			if (!(std::abs(x) <= kReach && std::abs(y) <= kReach)) {
				return std::nullopt;
			}
			// A mesh has under 65,536 vertices (buildFigureMesh), so its colours never outrun a 16-bit place.
			const cedar::Color& color = mesh.mesh.colors[index];
			const auto [place, added] = places.try_emplace({color.r, color.g, color.b, color.a}, static_cast<uint16_t>(packed.palette.size()));
			if (added) {
				packed.palette.push_back(color);
			}
			packed.vertices.push_back({.x = static_cast<int16_t>(x), .y = static_cast<int16_t>(y), .color = place->second});
		}
		packed.palette.shrink_to_fit();
		return packed;
	}

} // namespace assets
