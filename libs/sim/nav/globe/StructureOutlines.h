#pragma once

#include <globe/Frame.h>
#include <globe/PatchableMesh.h>
#include <nav/NavMesh.h>

#include <span>
#include <vector>

// A structure's walls and doors for the round planet's nav mesh.

namespace nav::globe {

	struct StructureOutlines {
		std::vector<geometry::globe::NavOutline> walls;
		std::vector<geometry::globe::DoorPortal> doors;
	};

	// From what extractWalls and appendSeamClosures (NavInputBuilder.h) give in the whole millimetres of the structure's
	// frame. A corner two shapes share there is one place here.
	StructureOutlines outlinesOf(
		const geometry::globe::Frame&					frame,
		std::span<const geometry::nav::NavInputPolygon> walls,
		std::span<const geometry::nav::DoorPortal>		doors
	);

} // namespace nav::globe
