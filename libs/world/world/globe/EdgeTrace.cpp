#include "EdgeTrace.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace world::globe {

	namespace {

		// Of a mesh edge, at either end. Lines round one point would otherwise meet in it.
		constexpr double kNearestToPoint = 0.05;

		constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

		// The crossing found on each mesh edge that has one. Strips come from the south, and a strip's triangles from the west, so
		// an edge between two rows is asked for by one triangle and the next, or round a pole by the strip's last and its first.
		// One along a row is asked for from the south and then from the north.
		class CrossingTable {
		  public:
			explicit CrossingTable(std::size_t points)
				: alongRows(points, kNone) {}

			void startStrip() { used = 0; }

			// kNone and to be filled in when it is new.
			std::uint32_t& alongRow(std::size_t west) { return alongRows[west]; }
			std::uint32_t& betweenRows(std::size_t south, std::size_t north) {
				// A triangle may ask for its eastern one first, so the last two are kept, and the first two.
				for (std::size_t i = 0; i < std::min(used, edges.size()); ++i) {
					if (edges[i].south == south && edges[i].north == north) {
						return edges[i].crossing;
					}
				}
				Edge& edge = edges[used < edges.size() ? used : 2 + used % 2];
				edge = {.south = south, .north = north};
				++used;
				return edge.crossing;
			}

		  private:
			struct Edge {
				std::size_t	  south = 0;
				std::size_t	  north = 0;
				std::uint32_t crossing = kNone;
			};
			std::vector<std::uint32_t> alongRows; // by the number of the edge's west end
			std::array<Edge, 4>		   edges;	  // of the strip's between rows
			std::size_t				   used = 0;
		};

		class Tracer {
		  public:
			explicit Tracer(const EdgeTraceArgs& traceArgs)
				: args(traceArgs),
				  byEdge(traceArgs.window.size()) {}

			EdgeTrace trace() {
				// About as many as grass with much in it has.
				const std::size_t many = args.window.size() / 4;
				out.crossings.reserve(many);
				out.pieces.reserve(many);
				controls.reserve(many);
				leaving.reserve(many);
				arriving.reserve(many);
				spots.reserve(many);
				spotNumbers.resize(args.window.size(), 0);
				for (const GroundMesh::StripArgs& strip : args.strips) {
					traceStrip(strip);
				}
				levelControls();
				smooth();
				return std::move(out);
			}

		  private:
			struct Corner {
				MeshPoint	 point;
				std::size_t	 number = 0;
				std::uint8_t here = 0;
			};

			// A row's numbers in a strip, without asking the window for each.
			class Numbers {
			  public:
				Numbers(const MeshWindow::Run& inRow, std::int64_t firstIndex)
					: run(inRow),
					  first(firstIndex),
					  start(inRow.within(firstIndex)) {}

				std::size_t of(std::int64_t index) const {
					std::int64_t within = start + index - first;
					within = within >= run.points ? within - run.points : within;
					return run.offset + static_cast<std::size_t>(within);
				}

			  private:
				const MeshWindow::Run& run;
				std::int64_t		   first;
				std::int64_t		   start;
			};

			void traceStrip(const GroundMesh::StripArgs& strip) {
				const Numbers southNumbers(args.window.run(strip.row), strip.southFrom);
				const Numbers northNumbers(args.window.run(strip.row + 1), strip.northFrom);
				southRow = args.mesh.row(strip.row);
				northRow = args.mesh.row(strip.row + 1);
				firstRow = strip.row;
				byEdge.startStrip();
				// Most of the ground has no line, so a stretch of the strip with one thing all along it is passed over.
				constexpr std::int64_t kStretch = 16;
				const bool			   isByPole = strip.southPoints == 1 || strip.northPoints == 1;
				GroundMesh::StripArgs  stretch = strip;
				do {
					stretch.southTo = isByPole ? strip.southTo : std::min(strip.southTo, stretch.southFrom + kStretch);
					stretch.northTo = stretch.southTo == strip.southTo
										  ? strip.northTo
										  : northJoinedTo(strip.southPoints, stretch.southTo, strip.northPoints);
					if (!isOneThing(southNumbers, stretch.southFrom, stretch.southTo, args.here[southNumbers.of(stretch.southFrom)]) ||
						!isOneThing(northNumbers, stretch.northFrom, stretch.northTo, args.here[southNumbers.of(stretch.southFrom)])) {
						traceStretch(stretch, southNumbers, northNumbers);
					}
					stretch.southFrom = stretch.southTo;
					stretch.northFrom = stretch.northTo;
				} while (stretch.southFrom < strip.southTo);
			}

			// Whether a row has it at every point from one to another.
			bool isOneThing(const Numbers& numbers, std::int64_t from, std::int64_t to, std::uint8_t thing) const {
				for (std::int64_t index = from; index <= to; ++index) {
					if (args.here[numbers.of(index)] != thing) {
						return false;
					}
				}
				return true;
			}

			void traceStretch(const GroundMesh::StripArgs& strip, const Numbers& southNumbers, const Numbers& northNumbers) {
				GroundMesh::eachTriangle(strip, [&](const MeshPoint& a, const MeshPoint& b, const MeshPoint& c, bool southern) {
					const std::size_t first = southNumbers.of(a.index);
					const std::size_t second = southern ? southNumbers.of(b.index) : northNumbers.of(b.index);
					const std::size_t third = northNumbers.of(c.index);
					if (args.here[first] == args.here[second] && args.here[first] == args.here[third]) {
						return;
					}
					traceTriangle(
						{Corner{a, first, args.here[first]}, Corner{b, second, args.here[second]}, Corner{c, third, args.here[third]}},
						southern ? a : c,
						southern
					);
				});
			}

			void traceTriangle(const std::array<Corner, 3>& corners, const MeshPoint& west, bool southern) {
				const auto add = [&](std::uint32_t from, std::uint32_t to, std::uint8_t left, std::uint8_t right) {
					if (left < right) {
						std::swap(from, to);
						std::swap(left, right);
					}
					const auto piece = static_cast<std::uint32_t>(out.pieces.size());
					out.pieces.push_back({.from = from, .to = to, .left = left, .right = right, .west = west, .southern = southern});
					leaving[from] = piece;
					arriving[to] = piece;
				};
				for (std::size_t i = 0; i < 3; ++i) {
					const Corner& alone = corners[i];
					const Corner& next = corners[(i + 1) % 3];
					const Corner& last = corners[(i + 2) % 3];
					if (next.here == last.here) {
						const std::uint32_t from = crossingOn(alone, next);
						add(from, crossingOn(last, alone), alone.here, next.here);
						return;
					}
				}
				std::array<std::uint32_t, 3> sides{};
				glm::dvec3					 middle(0.0);
				for (std::size_t i = 0; i < 3; ++i) {
					sides[i] = crossingOn(corners[i], corners[(i + 1) % 3]);
				}
				// Added from the same corner first whichever window this is: a triangle always starts at its southern row's west.
				for (const std::uint32_t side : sides) {
					middle += controls[side];
				}
				const std::uint32_t meeting = addCrossing({}, middle / 3.0);
				for (std::size_t i = 0; i < 3; ++i) {
					add(sides[i], meeting, corners[i].here, corners[(i + 1) % 3].here);
				}
			}

			std::uint32_t addCrossing(const EdgeTrace::Crossing& crossing, const glm::dvec3& control) {
				out.crossings.push_back(crossing);
				controls.push_back(control);
				leaving.push_back(kNone);
				arriving.push_back(kNone);
				return static_cast<std::uint32_t>(controls.size() - 1);
			}

			std::uint32_t crossingOn(const Corner& one, const Corner& other) {
				std::uint32_t& found = edgeOf(one, other);
				if (found != kNone) {
					return found;
				}
				// The window's numbers depend on the window, the points' own don't.
				const auto wrapped = [&](const Corner& corner) {
					return MeshPoint{corner.point.row, (corner.point.row == firstRow ? southRow : northRow).wrapped(corner.point.index)};
				};
				const bool		 inOrder = wrapped(one) < wrapped(other);
				const Corner&	 low = inOrder ? one : other;
				const Corner&	 high = inOrder ? other : one;
				const double	 lowLeft = args.toEdge[low.number];
				const double	 highLeft = args.toEdge[high.number];
				const double	 share = lowLeft + highLeft > 0.0 ? lowLeft / (lowLeft + highLeft) : 0.5;
				const glm::dvec3 from = spotOf(low);
				const glm::dvec3 control = from + (spotOf(high) - from) * std::clamp(share, kNearestToPoint, 1.0 - kNearestToPoint);
				found = addCrossing({.low = std::min(one.number, other.number), .high = std::max(one.number, other.number)}, control);
				return found;
			}

			std::uint32_t& edgeOf(const Corner& one, const Corner& other) {
				if (one.point.row == other.point.row) {
					return byEdge.alongRow(one.point.index < other.point.index ? one.number : other.number);
				}
				const bool isSouth = one.point.row < other.point.row;
				return byEdge.betweenRows(isSouth ? one.number : other.number, isSouth ? other.number : one.number);
			}

			glm::dvec3 spotOf(const Corner& corner) {
				std::uint32_t& number = spotNumbers[corner.number];
				if (number == 0) {
					spots.push_back((corner.point.row == firstRow ? southRow : northRow).spot(corner.point.index));
					number = static_cast<std::uint32_t>(spots.size());
				}
				return spots[number - 1];
			}

			bool isMeeting(std::uint32_t crossing) const { return out.crossings[crossing].low == out.crossings[crossing].high; }

			// The crossing before a piece, or a stand-in that makes the curve start where the piece does.
			glm::dvec3 before(const EdgeTrace::Piece& piece) const {
				const std::uint32_t last = arriving[piece.from];
				return isMeeting(piece.from) || last == kNone ? 2.0 * controls[piece.from] - controls[piece.to]
															  : controls[out.pieces[last].from];
			}
			glm::dvec3 after(const EdgeTrace::Piece& piece) const {
				const std::uint32_t next = leaving[piece.to];
				return isMeeting(piece.to) || next == kNone ? 2.0 * controls[piece.to] - controls[piece.from]
															: controls[out.pieces[next].to];
			}

			// A crossing's place carries the mesh's own grain, as it is found between two points only. One pass takes it out.
			void levelControls() {
				std::vector<glm::dvec3> levelled = controls;
				for (std::uint32_t crossing = 0; crossing < controls.size(); ++crossing) {
					if (!isMeeting(crossing) && arriving[crossing] != kNone && leaving[crossing] != kNone) {
						levelled[crossing] = (controls[out.pieces[arriving[crossing]].from] + 2.0 * controls[crossing] +
											  controls[out.pieces[leaving[crossing]].to]) /
											 4.0;
					}
				}
				controls = std::move(levelled);
			}

			void smooth() {
				for (std::uint32_t crossing = 0; crossing < controls.size(); ++crossing) {
					glm::dvec3 at = controls[crossing];
					if (!isMeeting(crossing) && arriving[crossing] != kNone && leaving[crossing] != kNone) {
						at = (controls[out.pieces[arriving[crossing]].from] + 4.0 * at + controls[out.pieces[leaving[crossing]].to]) / 6.0;
					}
					out.crossings[crossing].spot = at;
				}
				for (EdgeTrace::Piece& piece : out.pieces) {
					const glm::dvec3 first = before(piece);
					const glm::dvec3 second = controls[piece.from];
					const glm::dvec3 third = controls[piece.to];
					const glm::dvec3 fourth = after(piece);
					// How far a cubic strays from its chord is an eighth of its second difference at most.
					const glm::dvec3 startBend = first - 2.0 * second + third;
					const glm::dvec3 endBend = second - 2.0 * third + fourth;
					const double	 bend = std::sqrt(std::max(glm::dot(startBend, startBend), glm::dot(endBend, endBend)));
					const int		 lines = std::max(1, static_cast<int>(std::ceil(std::sqrt(bend / (8.0 * args.flatMeters)))));
					piece.firstBetween = static_cast<std::uint32_t>(out.between.size());
					piece.betweenCount = static_cast<std::uint32_t>(lines - 1);
					for (int i = 1; i < lines; ++i) {
						const double along = static_cast<double>(i) / lines;
						const double left = 1.0 - along;
						const double squared = along * along;
						const double cubed = squared * along;
						out.between.push_back(
							(first * (left * left * left) + second * (3.0 * cubed - 6.0 * squared + 4.0) +
							 third * (-3.0 * cubed + 3.0 * squared + 3.0 * along + 1.0) + fourth * cubed) /
							6.0
						);
					}
				}
			}

			const EdgeTraceArgs&	   args;
			EdgeTrace				   out;
			CrossingTable			   byEdge;
			std::vector<std::uint32_t> spotNumbers; // of the points asked for so far, from 1
			std::vector<glm::dvec3>	   spots;
			std::vector<glm::dvec3>	   controls; // the crossings as found, in metres from the planet's centre
			std::vector<std::uint32_t> leaving;	 // the piece from each crossing, and to it
			std::vector<std::uint32_t> arriving;
			GroundMesh::Row			   southRow;
			GroundMesh::Row			   northRow;
			std::int64_t			   firstRow = 0;
		};

	} // namespace

	EdgeTrace traceEdges(const EdgeTraceArgs& args) {
		return Tracer(args).trace();
	}

} // namespace world::globe
