#pragma once

#include "../ClosedDoors.h"

#include <core/Vec2i64.h>
#include <globe/Frame.h>
#include <globe/PatchableMesh.h>
#include <globe/Place.h>
#include <nav/NavMesh.h>
#include <polygon/Polygon.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

// What the ground is where things stand on it, or are to stand.

namespace nav::globe {

	// A triangle's tags as if nothing placed stood there: what is left once it is cleared.
	geometry::nav::NavTriangle groundBeneath(const geometry::globe::PatchableMesh& mesh, std::int32_t triangle);

	// Its tags as if the outlines `isLeftOut` names were gone.
	geometry::nav::NavTriangle groundWithout(
		const geometry::globe::PatchableMesh& mesh, std::int32_t triangle, const std::function<bool(geometry::nav::RingId)>& isLeftOut
	);

	struct GroundNearAsk {
		// The box asked about is in this frame, and so is the answer.
		const geometry::globe::Frame& frame;
		glm::dvec2					  lowMeters{0.0};
		glm::dvec2					  highMeters{0.0};
		// Ground is followed from these and no further than the box.
		std::span<const geometry::globe::Place> seeds;
		// Outlines to take as gone.
		std::function<bool(geometry::nav::RingId)> isLeftOut;
		ClosedDoorList							   closedDoors = nullptr;
	};

	// The triangles there whose own boxes meet the box, and where the ones a mover may stand on end. In whole millimetres,
	// counter-clockwise by the flat tests, an edge with the open side on its left.
	struct GroundNear {
		using Edge = std::pair<geometry::Vec2i64, geometry::Vec2i64>;

		std::vector<geometry::Ring> open;
		std::vector<geometry::Ring> blocked;
		std::vector<Edge>			blockedEdges; // against one no mover may stand on
		std::vector<Edge>			meshEdges;	  // against ground that isn't in the mesh
		bool						reachesUnmeshed = false;
	};

	GroundNear groundNear(const geometry::globe::PatchableMesh& mesh, const GroundNearAsk& ask);

} // namespace nav::globe
