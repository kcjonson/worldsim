#pragma once

#include "../arrangement/HalfEdge.h"
#include "CornerView.h"
#include "Cutting.h"
#include "Place.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// arrangement/Arrangement.h and arrangement/HalfEdge.h for lines on the ground: lines cut where they cross (Cutting.h),
// joined into a graph, and the faces the graph goes round. The graph and its faces are the flat code's own, run on a
// CornerView of the places.
//
// Lines that should touch have to share a place. An end meant to be on the middle of another line can round to a hair off
// it, so split that line there first (docs/technical/world-coordinates.md section 5).

namespace geometry::globe {

	struct ArrangementEdge {
		std::size_t from = 0; // into the vertices, less than `to`
		std::size_t to = 0;
		std::size_t firstSource = 0;
		std::size_t sourceCount = 0;

		bool operator==(const ArrangementEdge&) const = default;
	};

	// Vertices and edges are sorted, each there once, and the same whatever order the lines came in. A line that crosses
	// an edge of the cube has a vertex there.
	struct Arrangement {
		std::vector<Place>			 vertices;
		std::vector<ArrangementEdge> edges;
		std::vector<LinkSource>		 sources;

		// The input lines that run along an edge, sorted, and which way each does. A name given to several lines is there
		// once for each.
		std::span<const LinkSource> sourcesOf(const ArrangementEdge& edge) const {
			return std::span(sources).subspan(edge.firstSource, edge.sourceCount);
		}

		bool operator==(const Arrangement&) const = default;
	};

	Arrangement buildArrangement(const Planet& planet, std::span<const GroundLine> lines);

	// `provenance` holds the names of the lines round the face.
	//
	// Every connected piece of the graph has one outer cycle, round the ground outside it: all the planet but the patch it
	// covers, so the side with the far corner of the cube. A piece that encloses nothing has a single cycle with no area,
	// which is neither outer nor a face with a point in it.
	struct Face : FaceCycle {
		// On the ground. Below zero for an outer cycle, whose size is that of the patch it goes round. Left at zero with
		// CyclesOnly.
		double signedAreaSquareMeters = 0.0;

		// A place strictly inside this cycle. Not set for an outer cycle, with CyclesOnly, or where none was found, which
		// happens to slivers and also to some faces of a few square millimetres that have room for one. It can be a hair from
		// the edge, and cutting moves lines by up to that, so don't ask which of the outlines that went in it is inside:
		// count them in and out across the edges, by their sources.
		//
		// Inside this cycle is all it is: it can lie in a separate island within it. Counting across edges can't reach that
		// island either, since it shares no edge. For separate pieces, ask pointInCycle on the cut graph.
		std::optional<Place> representativePoint;
	};

	struct HalfEdgeMesh : FaceGraph<Place, Face> {
		CornerView view;
	};

	// Half-edges 2n and 2n + 1 are edge n's two sides, from its `from` and from its `to`. A half-edge's face is on its left
	// seen from above. In a Frame, where y runs south, a face's corners so run clockwise by the flat tests.
	//
	// Throws std::invalid_argument when the arrangement is too big for a CornerView. One less than a sixth of the way
	// round the planet across never is.
	HalfEdgeMesh extractFaces(const Planet& planet, const Arrangement& arrangement, FaceDetail detail = FaceDetail::Full);

	// Exact. For an outer cycle, Inside means the patch it goes round.
	PointInPolygon pointInCycle(const Place& place, const HalfEdgeMesh& mesh, std::size_t faceIndex);

} // namespace geometry::globe
