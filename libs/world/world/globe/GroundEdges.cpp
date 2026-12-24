#include "GroundEdges.h"

#include "EdgeTrace.h"
#include "MeshStrips.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace world::globe {

	using geometry::globe::Place;

	namespace {

		// Grounds blend over more than either of these. The first is how far a curve may be from the lines it is cut into, the
		// second how far a dropped corner from the line that is left.
		constexpr double kFlatMeters = 0.02;
		constexpr double kToleranceMeters = 0.015;

		constexpr double kLongestLineMeters = 2.0;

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

		constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

		// Puts the places of one run away, without those the line can do without.
		class RunWriter {
		  public:
			RunWriter(const geometry::globe::Planet& groundPlanet, GroundEdges& edges)
				: planet(groundPlanet),
				  out(edges) {}

			void add(const glm::dvec3& spot) { spots.push_back(spot); }

			void finish(std::uint8_t left, std::uint8_t right) {
				Place last = placeToward(planet, spots.front());

				GroundEdges::Run run{
					.start = last, .firstStep = static_cast<std::uint32_t>(out.steps.size()), .left = left, .right = right
				};
				for (std::size_t from = 0; from + 1 < spots.size();) {
					std::size_t to = from + 1;
					while (to + 1 < spots.size() && canSkip(from, to + 1)) {
						++to;
					}
					const Place next = placeToward(planet, spots[to]);
					if (next != last) {
						out.steps.push_back(stepBetween(last, next));
						last = next;
					}
					from = to;
				}
				run.stepCount = static_cast<std::uint32_t>(out.steps.size()) - run.firstStep;
				if (run.stepCount > 0) {
					out.runs.push_back(run);
				}
				spots.clear();
			}

		  private:
			// Whether one line can go from one corner to another past all between.
			bool canSkip(std::size_t from, std::size_t to) const {
				const glm::dvec3 along = spots[to] - spots[from];
				const double	 squared = glm::dot(along, along);
				if (squared > kLongestLineMeters * kLongestLineMeters || squared == 0.0) {
					return false;
				}
				for (std::size_t i = from + 1; i < to; ++i) {
					const glm::dvec3 aside = spots[i] - spots[from];
					const glm::dvec3 off = aside - along * std::clamp(glm::dot(aside, along) / squared, 0.0, 1.0);
					if (glm::dot(off, off) > kToleranceMeters * kToleranceMeters) {
						return false;
					}
				}
				return true;
			}

			static GroundEdges::Step stepBetween(const Place& from, const Place& to) {
				// Places are at most three times as far apart as the ground between them.
				static_assert(kLongestLineMeters * 3000.0 < 32767.0);
				return {
					static_cast<std::int16_t>(to.x - from.x),
					static_cast<std::int16_t>(to.y - from.y),
					static_cast<std::int16_t>(to.z - from.z)
				};
			}

			const geometry::globe::Planet& planet;
			GroundEdges&				   out;
			std::vector<glm::dvec3>		   spots;
		};

	} // namespace

	GroundEdges groundEdges(const GroundEdgesArgs& args) {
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

		// The chunk's own pieces, by the crossing they leave and the one they come to.
		const ChunkTriangles	   triangles(args.chunks, args.name);
		std::vector<std::uint32_t> own;
		std::vector<std::uint32_t> leaving(trace.crossings.size(), kNone);
		std::vector<bool>		   isReached(trace.crossings.size(), false);
		for (std::uint32_t i = 0; i < trace.pieces.size(); ++i) {
			const EdgeTrace::Piece& piece = trace.pieces[i];
			if (triangles.has(piece)) {
				own.push_back(i);
				leaving[piece.from] = i;
				isReached[piece.to] = true;
			}
		}
		const auto isMeeting = [&](std::uint32_t crossing) {
			return trace.crossings[crossing].low == trace.crossings[crossing].high;
		};

		GroundEdges		  out;
		RunWriter		  writer(mesh.planet(), out);
		std::vector<bool> done(trace.pieces.size(), false);
		const auto		  follow = [&](std::uint32_t start) {
			   writer.add(trace.crossings[trace.pieces[start].from].spot);
			   for (std::uint32_t i = start; i != kNone && !done[i];) {
				   done[i] = true;
				   const EdgeTrace::Piece& piece = trace.pieces[i];
				   for (std::uint32_t j = 0; j < piece.betweenCount; ++j) {
					   writer.add(trace.between[piece.firstBetween + j]);
				   }
				   writer.add(trace.crossings[piece.to].spot);
				   i = isMeeting(piece.to) ? kNone : leaving[piece.to];
			   }
			   writer.finish(trace.pieces[start].left, trace.pieces[start].right);
		};
		for (const std::uint32_t i : own) {
			if (isMeeting(trace.pieces[i].from) || !isReached[trace.pieces[i].from]) {
				follow(i);
			}
		}
		for (const std::uint32_t i : own) {
			if (!done[i]) {
				follow(i);
			}
		}
		out.runs.shrink_to_fit();
		out.steps.shrink_to_fit();
		return out;
	}

} // namespace world::globe
