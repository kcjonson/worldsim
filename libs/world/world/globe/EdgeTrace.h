#pragma once

#include "GroundMesh.h"
#include "MeshStrips.h"
#include "MeshWindow.h"

#include <globe/Place.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Lines between what lies on either side, found from what is at each mesh point and how far it goes
// (docs/technical/world-coordinates.md section 2.4).
//
// A line crosses a mesh edge between two points with different things, nearer the one that has less left. Three things in
// one triangle meet in its middle. The lines are then drawn as smooth curves past those crossings (a cubic B-spline), so
// that no triangle shows. Everything about a crossing comes from the points within three crossings of it.

namespace world::globe {

	struct EdgeTrace {
		// Where the curve crosses a mesh edge, by the window's numbers of its ends, the lesser first. A meeting of three has
		// the same number twice.
		struct Crossing {
			std::size_t			   low = 0;
			std::size_t			   high = 0;
			geometry::globe::Place place{0, 0, 0};
		};
		std::vector<Crossing> crossings;

		// The curve inside one triangle, the greater of the two things on its left, seen from above.
		struct Piece {
			std::uint32_t from = 0;
			std::uint32_t to = 0;
			std::uint32_t firstBetween = 0; // in `between`
			std::uint32_t betweenCount = 0;
			std::uint8_t  left = 0;
			std::uint8_t  right = 0;
			MeshPoint	  west; // the triangle's western corner, in the row it has two corners in
			bool		  southern = false;
		};
		std::vector<Piece>					pieces;
		std::vector<geometry::globe::Place> between;

		// Every place along a piece, ends included, in turn.
		template <typename Visit>
		void eachLink(const Piece& piece, const Visit& visit) const {
			geometry::globe::Place last = crossings[piece.from].place;
			for (std::uint32_t i = 0; i < piece.betweenCount; ++i) {
				visit(last, between[piece.firstBetween + i]);
				last = between[piece.firstBetween + i];
			}
			visit(last, crossings[piece.to].place);
		}
	};

	struct EdgeTraceArgs {
		const GroundMesh&						  mesh;
		const MeshWindow&						  window;
		const std::vector<GroundMesh::StripArgs>& strips;			// of the window
		std::span<const std::uint8_t>			  here;				// what is at each point
		std::span<const float>					  toEdge;			// metres to its end, not below 0
		double									  flatMeters = 0.0; // how far a curve may be from the straight lines it is cut into
	};
	EdgeTrace traceEdges(const EdgeTraceArgs& args);

} // namespace world::globe
