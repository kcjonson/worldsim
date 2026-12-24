#include "Arrangement.h"

#include "../core/Int128.h"

#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace geometry::globe {

	namespace {

		Int128 along(const Place& a, const Place& b) {
			return Int128::product(a.x, b.x) + Int128::product(a.y, b.y) + Int128::product(a.z, b.z);
		}

		// Six times the volume of the solid the three make with the planet's centre: positive when they run
		// counter-clockwise seen from above.
		Int128 volume(const Place& a, const Place& b, const Place& c) {
			return Int128(a.x) * (Int128::product(b.y, c.z) - Int128::product(b.z, c.y)) +
				   Int128(a.y) * (Int128::product(b.z, c.x) - Int128::product(b.x, c.z)) +
				   Int128(a.z) * (Int128::product(b.x, c.y) - Int128::product(b.y, c.x));
		}

		double lengthOf(const Place& place) {
			return std::sqrt(along(place, place).toDouble());
		}

		// The triangle's share of the globe, as the angle it fills at the centre. The volume is exact, so a triangle of a
		// few millimetres loses nothing. Wrong when two corners are exactly opposite on the planet, where no one side joins
		// them.
		double signedSolidAngle(const Place& a, const Place& b, const Place& c) {
			const double lengthA = lengthOf(a);
			const double lengthB = lengthOf(b);
			const double lengthC = lengthOf(c);
			const double spread = lengthA * lengthB * lengthC + along(a, b).toDouble() * lengthC + along(b, c).toDouble() * lengthA +
								  along(c, a).toDouble() * lengthB;
			return 2.0 * foundation::det_math::atan2(volume(a, b, c).toDouble(), spread);
		}

		double signedAreaSquareMeters(const Planet& planet, const FaceGraph<Place, Face>& graph, const FaceCycle& cycle) {
			const auto corner = [&](std::size_t at) -> const Place& {
				return graph.vertices[graph.halfEdges[cycle.halfEdges[at]].origin];
			};
			double angle = 0.0;
			for (std::size_t at = 1; at + 1 < cycle.halfEdges.size(); ++at) {
				angle += signedSolidAngle(corner(0), corner(at), corner(at + 1));
			}
			const double radiusMeters = static_cast<double>(planet.radiusMillimeters()) / static_cast<double>(kMillimetersPerMeter);
			return angle * radiusMeters * radiusMeters;
		}

	} // namespace

	Arrangement buildArrangement(const Planet& planet, std::span<const GroundLine> lines) {
		CutLines	cut = cutLines(planet, lines);
		Arrangement out;
		out.vertices.reserve(2 * cut.links.size());
		for (const CutLink& link : cut.links) {
			out.vertices.push_back(link.from);
			out.vertices.push_back(link.to);
		}
		std::sort(out.vertices.begin(), out.vertices.end());
		out.vertices.erase(std::unique(out.vertices.begin(), out.vertices.end()), out.vertices.end());
		const auto indexOf = [&](const Place& place) {
			return static_cast<std::size_t>(std::lower_bound(out.vertices.begin(), out.vertices.end(), place) - out.vertices.begin());
		};
		out.edges.reserve(cut.links.size());
		for (const CutLink& link : cut.links) {
			out.edges.push_back({indexOf(link.from), indexOf(link.to), link.firstSource, link.sourceCount});
		}
		out.sources = std::move(cut.sources);
		return out;
	}

	HalfEdgeMesh extractFaces(const Planet& planet, const Arrangement& arrangement, FaceDetail detail) {
		std::vector<Segment> lines;
		lines.reserve(arrangement.edges.size());
		for (const ArrangementEdge& edge : arrangement.edges) {
			lines.push_back({arrangement.vertices[edge.from], arrangement.vertices[edge.to]});
		}
		const std::optional<CornerView> view = CornerView::showing(planet, lines);
		if (!view) {
			throw std::invalid_argument("extractFaces: the arrangement goes too far round the planet to have an outside");
		}

		std::vector<Vec2i64> points;
		points.reserve(arrangement.vertices.size());
		for (const Place& place : arrangement.vertices) {
			points.push_back(view->flat(place));
		}
		const auto addSources = [&](std::size_t edge, std::vector<std::int64_t>& names) {
			for (const LinkSource& source : arrangement.sourcesOf(arrangement.edges[edge])) {
				names.push_back(source.line);
			}
		};
		geometry::HalfEdgeMesh flat = geometry::extractFaces(std::move(points), std::span(arrangement.edges), addSources, detail);

		HalfEdgeMesh mesh{{arrangement.vertices, std::move(flat.halfEdges), {}}, *view};
		mesh.faces.reserve(flat.faces.size());
		for (geometry::Face& cycle : flat.faces) {
			Face face{std::move(static_cast<FaceCycle&>(cycle))};
			// The view's area only says which side is outside, and whether there is any.
			if (detail == FaceDetail::Full && cycle.signedAreaDoubled.sign() != 0) {
				face.signedAreaSquareMeters = signedAreaSquareMeters(planet, mesh, face);
			}
			if (cycle.representativePoint) {
				face.representativePoint = view->place(*cycle.representativePoint);
			}
			mesh.faces.push_back(std::move(face));
		}
		return mesh;
	}

	PointInPolygon pointInCycle(const Place& place, const HalfEdgeMesh& mesh, std::size_t faceIndex) {
		if (!mesh.view.shows(place)) {
			return PointInPolygon::Outside;
		}
		std::vector<Vec2i64> ring;
		ring.reserve(mesh.faces[faceIndex].halfEdges.size());
		for (const std::size_t halfEdge : mesh.faces[faceIndex].halfEdges) {
			ring.push_back(mesh.view.flat(mesh.vertices[mesh.halfEdges[halfEdge].origin]));
		}
		return pointInPolygon(mesh.view.flat(place), ring);
	}

} // namespace geometry::globe
