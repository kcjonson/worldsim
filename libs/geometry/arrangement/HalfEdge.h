#pragma once

#include "../core/Int128.h"
#include "../core/Vec2i64.h"
#include "Arrangement.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

// Half-edge structure and face extraction over an Arrangement (building-
// construction D6). Construction is the standard angular-sort / twin-link walk
// (cp-algorithms): split each arrangement edge into a twin pair of directed
// half-edges, sort outgoing half-edges at each vertex by exact polar angle,
// link each half-edge's `next` to the angularly adjacent edge, then walk the
// links to enumerate face cycles. Signed area is accumulated in 128-bit:
// negative cycles bound the unbounded side (outer boundaries), positive cycles
// are bounded faces.
//
// Everything here is exact and deterministic across platforms: the angular
// comparator (geometry::angleLess in predicates) uses half-plane classification
// plus cross-product sign (no atan2, no floats), and the arrangement it consumes
// is already canonical.
//
// globe/Arrangement.h runs the same code for lines on the planet.

namespace geometry {

	struct HalfEdge {
		std::size_t origin = 0; // vertex index this half-edge leaves from
		std::size_t target = 0; // vertex index this half-edge points to
		std::size_t twin   = 0; // opposite half-edge (target -> origin)
		std::size_t next   = 0; // next half-edge around the same face cycle
		std::size_t edge   = 0; // index into the arrangement's edges (provenance source)
		std::size_t face   = 0; // index into FaceGraph::faces, filled by extraction
	};

	// A face cycle: the loop of half-edges and the deduplicated provenance of
	// every edge on the loop.
	struct FaceCycle {
		std::vector<std::size_t>  halfEdges;
		std::vector<std::int64_t> provenance;

		// True when the cycle bounds the unbounded side.
		bool outer = false;
	};

	struct Face : FaceCycle {
		// Shoelace integer: positive for CCW bounded faces, negative for the outer
		// cycle, zero for a piece that encloses nothing.
		Int128 signedAreaDoubled;

		// Set for bounded (positive-area) faces only: a point strictly inside the
		// cycle, derived exactly from the geometry (a triangle centroid scaled to
		// the integer grid, validated by pointInCycle). Nullopt for outer cycles.
		std::optional<Vec2i64> representativePoint;
	};

	template <typename Point, typename FaceType>
	struct FaceGraph {
		std::vector<Point>	  vertices; // copied from the arrangement, same indices
		std::vector<HalfEdge> halfEdges;
		std::vector<FaceType> faces;

		// --- Adjacency queries (small, concrete; consumers are booleans + rooms) ---

		// The arrangement edge indices forming a face's boundary, in loop order.
		std::vector<std::size_t> faceEdges(std::size_t faceIndex) const {
			std::vector<std::size_t> result;
			result.reserve(faces[faceIndex].halfEdges.size());
			for (const std::size_t halfEdge : faces[faceIndex].halfEdges) {
				result.push_back(halfEdges[halfEdge].edge);
			}
			return result;
		}

		// The face on the other side of `halfEdgeIndex` (the twin's face).
		std::size_t twinFace(std::size_t halfEdgeIndex) const { return halfEdges[halfEdges[halfEdgeIndex].twin].face; }

		// All faces touching `vertexIndex`, deduplicated, in ascending order.
		std::vector<std::size_t> facesAtVertex(std::size_t vertexIndex) const {
			std::vector<std::size_t> result;
			for (const HalfEdge& halfEdge : halfEdges) {
				if (halfEdge.origin == vertexIndex) {
					result.push_back(halfEdge.face);
				}
			}
			std::sort(result.begin(), result.end());
			result.erase(std::unique(result.begin(), result.end()), result.end());
			return result;
		}
	};

	using HalfEdgeMesh = FaceGraph<Vec2i64, Face>;

	// What extractFaces fills in besides the cycles, their areas and which side is outer.
	enum class FaceDetail {
		Full,		// each face's provenance and representative point too
		CyclesOnly, // neither (left empty): for callers that only walk the cycles
	};

	// Build the half-edge mesh and extract all face cycles from an arrangement.
	HalfEdgeMesh extractFaces(const Arrangement& arrangement, FaceDetail detail = FaceDetail::Full);

	// Exact containment of `point` in a face's cycle, via crossing-number over
	// the cycle's vertex ring with on-boundary detection (reuses the polygon
	// predicate). Provided so the boolean layer can classify points against a
	// face without depending on the representative point.
	PointInPolygon pointInCycle(const Vec2i64& point, const HalfEdgeMesh& mesh, std::size_t faceIndex);

	// The faces of `mesh`, whose vertices and half-edges (twins side by side, each
	// with its ends and its edge) are already in it. Provenance is left empty.
	void linkFaces(HalfEdgeMesh& mesh, FaceDetail detail);

	// The body of extractFaces, whatever kind of edge it is given: anything with a
	// `from` and a `to` into `vertices`. `addSources(edge, out)` appends the input
	// indices that edge number `edge` came from to `out`.
	template <typename Edges, typename AddSources>
	HalfEdgeMesh extractFaces(std::vector<Vec2i64> vertices, const Edges& edges, const AddSources& addSources, FaceDetail detail) {
		HalfEdgeMesh mesh;
		mesh.vertices = std::move(vertices);

		// Two directed half-edges per arrangement edge. Even index = from->to,
		// odd index = to->from; they are each other's twin.
		mesh.halfEdges.reserve(edges.size() * 2);
		for (std::size_t edge = 0; edge < edges.size(); ++edge) {
			const std::size_t forward = 2 * edge;
			mesh.halfEdges.push_back({.origin = edges[edge].from, .target = edges[edge].to, .twin = forward + 1, .edge = edge});
			mesh.halfEdges.push_back({.origin = edges[edge].to, .target = edges[edge].from, .twin = forward, .edge = edge});
		}
		linkFaces(mesh, detail);
		if (detail == FaceDetail::Full) {
			for (Face& face : mesh.faces) {
				for (const std::size_t halfEdge : face.halfEdges) {
					addSources(mesh.halfEdges[halfEdge].edge, face.provenance);
				}
				std::sort(face.provenance.begin(), face.provenance.end());
				face.provenance.erase(std::unique(face.provenance.begin(), face.provenance.end()), face.provenance.end());
			}
		}
		return mesh;
	}

} // namespace geometry
