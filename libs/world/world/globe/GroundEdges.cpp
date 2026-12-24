#include "GroundEdges.h"

#include "EdgeTrace.h"
#include "MeshStrips.h"

#include <globe/ShoreThinning.h>

#include <algorithm>
#include <cstdint>

namespace world::globe {

	using geometry::globe::Place;
	using geometry::globe::ShoreLink;

	namespace {

		// Grounds blend over more than this. A finer cut only gives thinning more to drop.
		constexpr double kFlatMeters = 0.02;

		// Whether a triangle is the chunk's: its two corners in one row lie between the chunk's sides there.
		class ChunkTriangles {
		  public:
			ChunkTriangles(const GroundChunks& groundChunks, ChunkName name)
				: chunks(groundChunks),
				  first(chunks.firstRow(name.band)),
				  last(chunks.lastRow(name.band)),
				  west(chunks.westSide(name)),
				  east(chunks.eastSide(name)) {}

			bool has(const EdgeTrace::Piece& piece) const {
				const std::int64_t under = piece.southern ? piece.west.row : piece.west.row - 1;
				if (under < first || under >= last) {
					return false;
				}
				const std::int64_t points = chunks.mesh().rows().pointsIn(piece.west.row);
				const std::int64_t from = west.nearestPoint(points);
				const std::int64_t past = (piece.west.index - from) % points;
				return (past < 0 ? past + points : past) < east.nearestPoint(points) - from;
			}

		  private:
			const GroundChunks& chunks;
			std::int64_t		first;
			std::int64_t		last;
			Meridian			west;
			Meridian			east;
		};

	} // namespace

	std::vector<GroundEdge> groundEdges(const GroundEdgesArgs& args) {
		const GroundMesh&						 mesh = args.chunks.mesh();
		const std::vector<GroundMesh::StripArgs> strips = stripsOf(args.window);
		const EdgeTrace							 trace = traceEdges(
			 {.mesh = mesh,
									  .window = args.window,
									  .strips = strips,
									  .here = args.cover.here,
									  .toEdge = args.cover.toEdge,
									  .flatMeters = kFlatMeters}
		 );

		const ChunkTriangles	triangles(args.chunks, args.name);
		std::vector<ShoreLink>	links;
		std::vector<GroundEdge> sources;
		for (const EdgeTrace::Piece& piece : trace.pieces) {
			if (!triangles.has(piece)) {
				continue;
			}
			const GroundEdge source{.left = piece.left, .right = piece.right};
			trace.eachLink(piece, [&](const Place& from, const Place& to) {
				if (from != to) {
					links.push_back({.from = from, .to = to});
					sources.push_back(source);
				}
			});
		}

		std::vector<GroundEdge> out;
		for (const geometry::globe::ThinnedLink& thinned : thinShores(links, {})) {
			GroundEdge edge = sources[thinned.first];
			edge.from = thinned.link.from;
			edge.to = thinned.link.to;
			out.push_back(edge);
		}
		std::ranges::sort(out);
		return out;
	}

} // namespace world::globe
