#pragma once

#include "Frame.h"
#include "PatchableMesh.h"

#include <glm/vec2.hpp>

#include <cstdint>

// What nav/CorridorWidth.h measures through on the round planet. Internal to geometry.

namespace geometry::globe {

	// Vertices in millimetres, with their parts, flat round the corner a width is at. A width is a few metres at most, and
	// flat and round differ by less than a millionth of a millimetre there.
	class ApexView {
	  public:
		ApexView(const NavView& mesh, std::uint32_t apex)
			: mesh(mesh),
			  frame(mesh.mesh->globe(), mesh.vertex(apex)) {}

		const nav::NavTriangle& triangle(std::int32_t id) const { return mesh.triangle(id); }
		glm::dvec2				vertex(std::uint32_t id) const {
			 return frame.toMeters(mesh.vertex(id)) * static_cast<double>(kMillimetersPerMeter);
		}

	  private:
		const NavView& mesh;
		Frame		   frame;
	};

	// corridor's searches find this by the type of their view.
	inline ApexView readFrom(const NavView& mesh, std::uint32_t apex) {
		return {mesh, apex};
	}

} // namespace geometry::globe
