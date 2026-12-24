#include "WaterOutline.h"

#include "../core/BoxTree.h"
#include "../core/Int128.h"
#include "Arrangement.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace geometry::globe {

	namespace {

		// What a line is part of, as its name.
		constexpr std::int64_t kWater = 0;
		constexpr std::int64_t kChunk = 1;
		constexpr std::int64_t kNeighbour = 2;

		// How many times a spot is inside the water, and inside the chunk.
		struct Depth {
			std::int64_t water = 0;
			std::int64_t chunk = 0;

			Depth operator+(const Depth& other) const { return {water + other.water, chunk + other.chunk}; }
			Depth operator-(const Depth& other) const { return {water - other.water, chunk - other.chunk}; }
			bool  wet() const { return water > 0; }
			bool  inChunk() const { return chunk > 0; }
		};

		void addLoops(const GroundPatch& patch, std::int64_t name, std::vector<GroundLine>& lines) {
			for (const std::vector<Place>& loop : patch.loops) {
				for (std::size_t corner = 0; corner < loop.size(); ++corner) {
					lines.push_back({loop[corner], loop[(corner + 1) % loop.size()], name});
				}
			}
		}

		struct Edge {
			Depth rise; // from the right of the edge to its left
			bool  border = false;
		};

		std::vector<Edge> edgesOf(const Arrangement& arrangement) {
			std::vector<Edge> edges;
			edges.reserve(arrangement.edges.size());
			for (const ArrangementEdge& arrangementEdge : arrangement.edges) {
				Edge edge;
				for (const LinkSource& source : arrangement.sourcesOf(arrangementEdge)) {
					const std::int64_t step = source.forward ? 1 : -1;
					edge.rise.water += source.line == kWater ? step : 0;
					edge.rise.chunk += source.line == kChunk ? step : 0;
					edge.border = edge.border || source.line != kWater;
				}
				edges.push_back(edge);
			}
			return edges;
		}

		// How deep every face is. Pieces of the graph that don't touch say nothing of each other across an edge, so the ground
		// round each piece is found by a ray over the others.
		class FaceDepths {
		  public:
			FaceDepths(const HalfEdgeMesh& mesh, const std::vector<Edge>& edges)
				: mesh(mesh),
				  edges(edges),
				  depths(mesh.faces.size()),
				  pieces(mesh.faces.size(), kNone) {
				flat.reserve(mesh.vertices.size());
				for (const Place& place : mesh.vertices) {
					flat.push_back(mesh.view.flat(place));
				}
				std::vector<std::size_t> outside;
				for (std::size_t face = 0; face < mesh.faces.size(); ++face) {
					if (pieces[face] == kNone) {
						outside.push_back(spread(face, outside.size()));
					}
				}
				const BoxTree	   tree(edgeBoxes());
				std::vector<Depth> round(outside.size());
				for (std::size_t piece = 0; piece < outside.size(); ++piece) {
					round[piece] = depthFromOthers(tree, piece, outside[piece]) - depths[outside[piece]];
				}
				for (std::size_t face = 0; face < mesh.faces.size(); ++face) {
					depths[face] = depths[face] + round[pieces[face]];
				}
			}

			const Depth& operator[](std::size_t face) const { return depths[face]; }

		  private:
			static constexpr std::size_t kNone = static_cast<std::size_t>(-1);

			// Counts from one face to every other of its piece, and gives the one that goes round the outside. A piece that
			// encloses nothing has only the one.
			std::size_t spread(std::size_t start, std::size_t piece) {
				std::size_t				 outside = start;
				std::vector<std::size_t> waiting{start};
				pieces[start] = piece;
				while (!waiting.empty()) {
					const std::size_t face = waiting.back();
					waiting.pop_back();
					if (mesh.faces[face].outer) {
						outside = face;
					}
					for (const std::size_t halfEdge : mesh.faces[face].halfEdges) {
						const std::size_t other = mesh.twinFace(halfEdge);
						if (pieces[other] != kNone) {
							continue;
						}
						// Half-edge 2n has edge n's left.
						const Depth& rise = edges[mesh.halfEdges[halfEdge].edge].rise;
						depths[other] = halfEdge % 2 == 0 ? depths[face] - rise : depths[face] + rise;
						pieces[other] = piece;
						waiting.push_back(other);
					}
				}
				return outside;
			}

			std::vector<TreeBox> edgeBoxes() const {
				std::vector<TreeBox> boxes;
				boxes.reserve(edges.size());
				for (std::size_t edge = 0; edge < edges.size(); ++edge) {
					const Vec2i64& from = flat[mesh.halfEdges[2 * edge].origin];
					const Vec2i64& to = flat[mesh.halfEdges[2 * edge].target];
					boxes.push_back(
						{static_cast<double>(std::min(from.x, to.x)),
						 static_cast<double>(std::min(from.y, to.y)),
						 static_cast<double>(std::max(from.x, to.x)),
						 static_cast<double>(std::max(from.y, to.y))}
					);
				}
				return boxes;
			}

			Depth depthFromOthers(const BoxTree& tree, std::size_t piece, std::size_t outside) const {
				const Vec2i64 spot = flat[mesh.halfEdges[mesh.faces[outside].halfEdges.front()].origin];
				const double  east = static_cast<double>(spot.x);
				const double  north = static_cast<double>(spot.y);
				Depth		  depth;
				// Only an edge that meets the ray east from the spot can count.
				tree.each({east, north, std::numeric_limits<double>::infinity(), north}, [&](std::size_t edge) {
					const HalfEdge& halfEdge = mesh.halfEdges[2 * edge];
					const Vec2i64&	from = flat[halfEdge.origin];
					const Vec2i64&	to = flat[halfEdge.target];
					const bool		up = from.y <= spot.y && spot.y < to.y;
					const bool		down = to.y <= spot.y && spot.y < from.y;
					if ((!up && !down) || pieces[halfEdge.face] == piece) {
						return;
					}
					const int side = cross(to - from, spot - from).sign();
					if (up && side > 0) {
						depth = depth + edges[edge].rise;
					} else if (down && side < 0) {
						depth = depth - edges[edge].rise;
					}
				});
				return depth;
			}

			const HalfEdgeMesh&		 mesh;
			const std::vector<Edge>& edges;
			std::vector<Depth>		 depths;
			std::vector<std::size_t> pieces; // for each face, which piece of the graph it is part of
			std::vector<Vec2i64>	 flat;
		};

	} // namespace

	WaterOutline waterOutline(const WaterOutlineArgs& args) {
		WaterOutline out;
		if (args.water.empty()) {
			return out;
		}
		std::vector<GroundLine> lines;
		for (const GroundPatch& patch : args.water) {
			addLoops(patch, kWater, lines);
		}
		addLoops(args.chunk, kChunk, lines);
		for (const GroundLine& line : args.neighbourBorders) {
			lines.push_back({line.from, line.to, kNeighbour});
		}

		const Arrangement		arrangement = buildArrangement(args.planet, lines);
		const std::vector<Edge> edges = edgesOf(arrangement);
		const HalfEdgeMesh		mesh = extractFaces(args.planet, arrangement, FaceDetail::CyclesOnly);
		const FaceDepths		depths(mesh, edges);

		std::vector<ShoreLink>	  shores;
		std::vector<std::uint8_t> inChunk; // for each shore
		std::vector<ShoreLink>	  borders;
		for (std::size_t edge = 0; edge < edges.size(); ++edge) {
			const ShoreLink forward{arrangement.vertices[arrangement.edges[edge].from], arrangement.vertices[arrangement.edges[edge].to]};
			const ShoreLink backward{forward.to, forward.from};
			const Depth&	left = depths[mesh.halfEdges[2 * edge].face];
			const Depth&	right = depths[mesh.halfEdges[2 * edge + 1].face];
			if (edges[edge].border) {
				borders.push_back(forward);
			}
			if (left.wet() != right.wet()) {
				shores.push_back(left.wet() ? forward : backward);
				inChunk.push_back((left.wet() ? left : right).inChunk() ? 1 : 0);
			} else if (left.wet() && left.inChunk() != right.inChunk()) {
				out.coveredBorder.push_back(left.inChunk() ? forward : backward);
			}
		}
		for (const ThinnedLink& thinned : thinShores(shores, borders)) {
			(inChunk[thinned.first] != 0 ? out.shores : out.shoresBeyond).push_back(thinned.link);
		}
		std::sort(out.shores.begin(), out.shores.end());
		std::sort(out.coveredBorder.begin(), out.coveredBorder.end());
		std::sort(out.shoresBeyond.begin(), out.shoresBeyond.end());
		return out;
	}

} // namespace geometry::globe
