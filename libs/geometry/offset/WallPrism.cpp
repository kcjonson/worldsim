#include "WallPrism.h"

#include "../boolean/RingBoolean.h"
#include "../core/BoxTree.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <utility>

namespace geometry {

	namespace {

		// How far off a line a point may be and still lie on it (walls-with-height 5.3). A junction polygon's
		// corners and a band's are each rounded to the millimetre, so a point of one on the other's line can be a
		// millimetre and a half off it.
		constexpr double kOnLineMm = 2.0;

		// Below this the sine between two moved lines' directions counts as parallel.
		constexpr double kParallelSine = 1.0e-9;

		struct Point {
			double x = 0.0;
			double y = 0.0;
		};

		Point toPoint(const Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		Vec2i64 rounded(Point point) {
			return {std::llround(point.x), std::llround(point.y)};
		}

		double crossOf(Point first, Point second) {
			return first.x * second.y - first.y * second.x;
		}

		double dotOf(Point first, Point second) {
			return first.x * second.x + first.y * second.y;
		}

		Point minus(Point first, Point second) {
			return {first.x - second.x, first.y - second.y};
		}

		Point plus(Point point, Point offset, double scale) {
			return {point.x + offset.x * scale, point.y + offset.y * scale};
		}

		Point unit(Point vector) {
			const double length = std::hypot(vector.x, vector.y);
			return length > 0.0 ? Point{vector.x / length, vector.y / length} : Point{};
		}

		// An edge's line moved inward: a point on it, its unit direction, and its inward unit normal.
		struct MovedLine {
			Point origin;
			Point direction;
			Point inward;
			double inset = 0.0;
		};

		// How far `point` lies from the line through `from` and `to`.
		double distanceFromLine(const Vec2i64& from, const Vec2i64& to, const Vec2i64& point) {
			const Point	 along = minus(toPoint(to), toPoint(from));
			const double length = std::hypot(along.x, along.y);
			if (length == 0.0) {
				return std::hypot(static_cast<double>(point.x - from.x), static_cast<double>(point.y - from.y));
			}
			return std::abs(crossOf(along, minus(toPoint(point), toPoint(from)))) / length;
		}

		// A stretch of an upright face (section 5.4) shorter than this along its edge is not made.
		constexpr double kStretchMm = 0.5;

		template <typename RingPoint>
		void dropRepeats(std::vector<RingPoint>& ring) {
			ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
			while (ring.size() > 1 && ring.front() == ring.back()) {
				ring.pop_back();
			}
		}

	} // namespace

	InsetOutline insetOutline(const std::vector<std::vector<Vec2i64>>& loops, const std::vector<std::vector<std::int64_t>>& insetsMm) {
		InsetOutline outline;
		outline.loops.reserve(loops.size());
		for (std::size_t loopIndex = 0; loopIndex < loops.size(); ++loopIndex) {
			const std::vector<Vec2i64>&		 base = loops[loopIndex];
			const std::vector<std::int64_t>& insets = insetsMm[loopIndex];
			const std::size_t				 count = base.size();
			InsetLoop						 loop;
			loop.base = base;
			loop.capFrom.assign(count, Vec2i64{});
			loop.capTo.assign(count, Vec2i64{});
			loop.dropped.assign(count, 0);
			if (count < 3) {
				outline.simple = false;
				outline.loops.push_back(std::move(loop));
				continue;
			}

			std::vector<MovedLine> lines(count);
			for (std::size_t edge = 0; edge < count; ++edge) {
				const Point from = toPoint(base[edge]);
				const Point direction = unit(minus(toPoint(base[(edge + 1) % count]), from));
				const Point inward{-direction.y, direction.x};
				const auto	inset = static_cast<double>(insets[edge]);
				lines[edge] = {plus(from, inward, inset), direction, inward, inset};
			}

			// The edges still standing, in loop order, and where each one's cap edge starts and ends.
			std::vector<std::size_t> active(count);
			for (std::size_t edge = 0; edge < count; ++edge) {
				active[edge] = edge;
			}
			std::vector<Point> starts;
			std::vector<Point> ends;
			const auto		   place = [&]() {
				  const std::size_t standing = active.size();
				  starts.assign(standing, Point{});
				  ends.assign(standing, Point{});
				  for (std::size_t position = 0; position < standing; ++position) {
					  const std::size_t previous = active[(position + standing - 1) % standing];
					  const std::size_t current = active[position];
					  const MovedLine&	before = lines[previous];
					  const MovedLine&	after = lines[current];
					  const double		sine = crossOf(before.direction, after.direction);
					  if (std::abs(sine) < kParallelSine) {
						  ends[(position + standing - 1) % standing] = plus(toPoint(base[(previous + 1) % count]), before.inward, before.inset);
						  starts[position] = plus(toPoint(base[current]), after.inward, after.inset);
						  continue;
					  }
					  const double along = crossOf(minus(after.origin, before.origin), after.direction) / sine;
					  const Point	 meeting = plus(before.origin, before.direction, along);
					  ends[(position + standing - 1) % standing] = meeting;
					  starts[position] = meeting;
				  }
			};
			place();
			while (true) {
				std::optional<std::size_t> worst;
				double					   worstRun = 0.0;
				for (std::size_t position = 0; position < active.size(); ++position) {
					const double run = dotOf(minus(ends[position], starts[position]), lines[active[position]].direction);
					if (run <= 0.0 && (!worst.has_value() || run < worstRun)) {
						worst = position;
						worstRun = run;
					}
				}
				if (!worst.has_value()) {
					break;
				}
				if (active.size() <= 3) {
					outline.simple = false;
					break;
				}
				active.erase(active.begin() + static_cast<std::ptrdiff_t>(*worst));
				place();
			}

			std::vector<std::uint8_t> standing(count, 0);
			for (std::size_t position = 0; position < active.size(); ++position) {
				standing[active[position]] = 1;
				loop.capFrom[active[position]] = rounded(starts[position]);
				loop.capTo[active[position]] = rounded(ends[position]);
			}
			// A dropped edge's cap is the point where the next standing edge starts. The first of a run starts where the
			// standing edge before it ends: they differ where those two standing edges are parallel, each keeping its
			// own point, and the faces still meet.
			for (std::size_t position = 0; position < active.size(); ++position) {
				const std::size_t previous = active[position];
				const std::size_t next = active[(position + 1) % active.size()];
				const Vec2i64	  shared = loop.capFrom[next];
				for (std::size_t edge = (previous + 1) % count; edge != next; edge = (edge + 1) % count) {
					loop.capFrom[edge] = edge == (previous + 1) % count ? loop.capTo[previous] : shared;
					loop.capTo[edge] = shared;
					loop.dropped[edge] = 1;
				}
			}
			for (std::size_t edge = 0; edge < count; ++edge) {
				if (standing[edge] != 0 && loop.capFrom[edge] == loop.capTo[edge]) {
					loop.dropped[edge] = 1;
				}
			}

			// A cap that crosses itself or turns inside out comes of a wedge narrower than the insets either side of it, a
			// sharp join (section 5.3 step 4): it is clipped to the footprint below.
			const Ring cap = capRing(loop);
			if (cap.size() < 3) {
				outline.simple = false;
			} else if (!isSimple(cap).pass || signedAreaDoubled(cap).sign() != signedAreaDoubled(base).sign()) {
				outline.clipped = true;
			}
			outline.loops.push_back(std::move(loop));
		}
		if (!outline.simple) {
			return outline;
		}

		std::vector<Ring> caps;
		for (const InsetLoop& loop : outline.loops) {
			caps.push_back(capRing(loop));
		}
		outline.faces.resize(outline.loops.size());
		outline.upright.resize(outline.loops.size());
		for (std::size_t loopIndex = 0; loopIndex < outline.loops.size(); ++loopIndex) {
			outline.upright[loopIndex].resize(outline.loops[loopIndex].base.size());
		}
		if (!outline.clipped) {
			outline.cap = std::move(caps);
			for (std::size_t loopIndex = 0; loopIndex < outline.loops.size(); ++loopIndex) {
				const InsetLoop&  loop = outline.loops[loopIndex];
				const std::size_t count = loop.base.size();
				for (std::size_t edge = 0; edge < count; ++edge) {
					Ring face = faceFootprint(loop, edge);
					outline.faces[loopIndex].push_back(face.empty() ? std::vector<Ring>{} : std::vector<Ring>{std::move(face)});
					if (insetsMm[loopIndex][edge] > 0) {
						continue;
					}
					std::vector<RaisedPoint> ring{{loop.base[edge], 0.0}, {loop.base[(edge + 1) % count], 0.0}, {loop.capTo[edge], 1.0}, {loop.capFrom[edge], 1.0}};
					dropRepeats(ring);
					if (ring.size() >= 3) {
						outline.upright[loopIndex][edge].push_back(std::move(ring));
					}
				}
			}
			return outline;
		}

		// Clipped, the pieces must still tile the footprint. Each face takes its part inside the footprint that the clipped
		// cap and the faces before it have not taken, so no two pieces overlap; the cap then takes the rest.
		const std::vector<Ring> footprint(loops.begin(), loops.end());
		const auto				ringsOf = [](std::vector<RegionPolygon> region) {
			std::vector<Ring> rings;
			for (RegionPolygon& piece : region) {
				rings.push_back(std::move(piece.outer));
				for (Ring& hole : piece.holes) {
					rings.push_back(std::move(hole));
				}
			}
			return rings;
		};
		struct Box {
			Vec2i64 low;
			Vec2i64 high;
		};
		const auto boxOf = [](const Ring& ring) {
			Box box{ring.front(), ring.front()};
			for (const Vec2i64& point : ring) {
				box.low = {std::min(box.low.x, point.x), std::min(box.low.y, point.y)};
				box.high = {std::max(box.high.x, point.x), std::max(box.high.y, point.y)};
			}
			return box;
		};
		const std::vector<Ring> clippedCap = ringsOf(regionOfFills({std::move(caps), footprint}, {}, FillRule::Positive));
		std::vector<Ring>		taken; // each face ring placed so far, as built
		std::vector<Box>		takenBoxes;
		std::vector<std::vector<Ring>> faceGroups;
		for (std::size_t loopIndex = 0; loopIndex < outline.loops.size(); ++loopIndex) {
			const InsetLoop& loop = outline.loops[loopIndex];
			for (std::size_t edge = 0; edge < loop.base.size(); ++edge) {
				// An edge with no inset has no ground of its own: what its mitre lines leave beside it is the cap's, and
				// its face is the straight one (upright).
				Ring face = insetsMm[loopIndex][edge] > 0 ? faceFootprint(loop, edge) : Ring{};
				if (face.empty()) {
					outline.faces[loopIndex].emplace_back();
					continue;
				}
				const Box					   box = boxOf(face);
				std::vector<std::vector<Ring>> without{clippedCap};
				for (std::size_t earlier = 0; earlier < taken.size(); ++earlier) {
					const Box& other = takenBoxes[earlier];
					if (other.low.x < box.high.x && box.low.x < other.high.x && other.low.y < box.high.y && box.low.y < other.high.y) {
						without.push_back({taken[earlier]});
					}
				}
				std::vector<Ring> pieces = ringsOf(regionOfFills({{face}, footprint}, without, FillRule::Positive));
				taken.push_back(std::move(face));
				takenBoxes.push_back(box);
				if (!pieces.empty()) {
					faceGroups.push_back(pieces);
				}
				outline.faces[loopIndex].push_back(std::move(pieces));
			}
		}
		// A piece of what is left thinner (twice its area over its perimeter) than the booleans' millimetre is rounding, not
		// cap: a cut point on a long edge rounds off it, and the footprint less the faces keeps the sliver between, as long
		// as the edge. Drawn, it would be a cap at the wrong height with a top stroke round it.
		for (RegionPolygon& piece : regionOfFills({footprint}, faceGroups, FillRule::Positive)) {
			std::vector<Ring> rings{std::move(piece.outer)};
			for (Ring& hole : piece.holes) {
				rings.push_back(std::move(hole));
			}
			double doubledArea = 0.0;
			double perimeter = 0.0;
			for (const Ring& ring : rings) {
				doubledArea += signedAreaDoubled(ring).toDouble();
				for (std::size_t index = 0; index < ring.size(); ++index) {
					const Vec2i64 along = ring[(index + 1) % ring.size()] - ring[index];
					perimeter += std::hypot(static_cast<double>(along.x), static_cast<double>(along.y));
				}
			}
			if (doubledArea < static_cast<double>(kBooleanSimplifyEpsMm) * perimeter) {
				continue;
			}
			for (Ring& ring : rings) {
				outline.cap.push_back(std::move(ring));
			}
		}

		// An edge with no inset stands straight under whatever borders its line from the wall's side. The pieces tile
		// the footprint, so those are the cap rings' and the face pieces' own edges on the line, running the way the
		// edge does; a tree over every piece edge's box finds them without visiting the rest.
		struct PieceEdge {
			Vec2i64		from;
			Vec2i64		to;
			std::size_t loop = 0;
			std::size_t edge = 0;
			bool		cap = false;
		};
		std::vector<PieceEdge> pieceEdges;
		std::vector<TreeBox>   pieceBoxes;
		const auto			   addPiece = [&](Ring ring, std::size_t loop, std::size_t edge, bool cap) {
			// A cut point rounded onto a long edge leaves a spike on a piece: its ring runs out along the edge and
			// straight back. The spike borders nothing, so it is taken off first.
			for (std::size_t index = 0; ring.size() > 3 && index < ring.size();) {
				const Vec2i64& before = ring[(index + ring.size() - 1) % ring.size()];
				const Vec2i64& tip = ring[index];
				const Vec2i64& after = ring[(index + 1) % ring.size()];
				const Point	   out = minus(toPoint(tip), toPoint(before));
				const Point	   back = minus(toPoint(after), toPoint(tip));
				// The shorter of the two edges is measured against the longer one's line, which the rounding turns less.
				const bool outIsShorter = dotOf(out, out) <= dotOf(back, back);
				const double offLine = outIsShorter ? distanceFromLine(tip, after, before) : distanceFromLine(before, tip, after);
				if (dotOf(out, back) < 0.0 && offLine <= kOnLineMm) {
					ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(index));
					index = index > 0 ? index - 1 : 0;
				} else {
					++index;
				}
			}
			for (std::size_t index = 0; index < ring.size(); ++index) {
				const Vec2i64& from = ring[index];
				const Vec2i64& to = ring[(index + 1) % ring.size()];
				if (from == to) {
					continue;
				}
				pieceEdges.push_back({from, to, loop, edge, cap});
				pieceBoxes.push_back({
					static_cast<double>(std::min(from.x, to.x)),
					static_cast<double>(std::min(from.y, to.y)),
					static_cast<double>(std::max(from.x, to.x)),
					static_cast<double>(std::max(from.y, to.y)),
				});
			}
		};
		for (const Ring& ring : outline.cap) {
			addPiece(ring, 0, 0, true);
		}
		for (std::size_t loopIndex = 0; loopIndex < outline.loops.size(); ++loopIndex) {
			for (std::size_t edge = 0; edge < outline.faces[loopIndex].size(); ++edge) {
				for (const Ring& ring : outline.faces[loopIndex][edge]) {
					addPiece(ring, loopIndex, edge, false);
				}
			}
		}
		const BoxTree tree(std::move(pieceBoxes));
		// How far up edge `edge`'s face a ground point is: the fraction of the inset it lies in from the base edge.
		const auto raiseUnder = [&](std::size_t loopIndex, std::size_t edge, const Vec2i64& point) {
			const std::vector<Vec2i64>& base = outline.loops[loopIndex].base;
			const Point					from = toPoint(base[edge]);
			const Point					direction = unit(minus(toPoint(base[(edge + 1) % base.size()]), from));
			const double				inward = crossOf(direction, minus(toPoint(point), from));
			return std::clamp(inward / static_cast<double>(insetsMm[loopIndex][edge]), 0.0, 1.0);
		};
		for (std::size_t loopIndex = 0; loopIndex < outline.loops.size(); ++loopIndex) {
			const std::vector<Vec2i64>& base = outline.loops[loopIndex].base;
			const std::size_t			count = base.size();
			for (std::size_t edge = 0; edge < count; ++edge) {
				const Vec2i64& from = base[edge];
				const Vec2i64& to = base[(edge + 1) % count];
				if (insetsMm[loopIndex][edge] > 0 || from == to) {
					continue;
				}
				const Point		  origin = toPoint(from);
				const Point		  direction = unit(minus(toPoint(to), origin));
				const double	  length = dotOf(minus(toPoint(to), origin), direction);
				const std::size_t before = (edge + count - 1) % count;
				const std::size_t after = (edge + 1) % count;
				const TreeBox	  near{
					static_cast<double>(std::min(from.x, to.x)) - kOnLineMm,
					static_cast<double>(std::min(from.y, to.y)) - kOnLineMm,
					static_cast<double>(std::max(from.x, to.x)) + kOnLineMm,
					static_cast<double>(std::max(from.y, to.y)) + kOnLineMm,
				};
				tree.each(near, [&](std::size_t index) {
					const PieceEdge& piece = pieceEdges[index];
					if (distanceFromLine(from, to, piece.from) > kOnLineMm || distanceFromLine(from, to, piece.to) > kOnLineMm) {
						return;
					}
					const double start = dotOf(minus(toPoint(piece.from), origin), direction);
					const double end = dotOf(minus(toPoint(piece.to), origin), direction);
					// A piece edge running against the edge has its piece on the far side of the line.
					if (end <= start) {
						return;
					}
					// The stretch of the piece edge between two distances along the line, from `low` up to `high`, each
					// a height at a ground point.
					const auto stretch = [&](double first, double last, const auto& low, const auto& high) {
						if (last - first < kStretchMm) {
							return;
						}
						// A stretch ends at the piece edge's own end or is cut at one of the edge's.
						const auto pointAt = [&](double distance) {
							if (distance == start) {
								return piece.from;
							}
							if (distance == end) {
								return piece.to;
							}
							return distance == 0.0 ? from : to;
						};
						const Vec2i64			 firstPoint = pointAt(first);
						const Vec2i64			 lastPoint = pointAt(last);
						std::vector<RaisedPoint> ring{{firstPoint, low(firstPoint)}, {lastPoint, low(lastPoint)}, {lastPoint, high(lastPoint)}, {firstPoint, high(firstPoint)}};
						dropRepeats(ring);
						if (ring.size() >= 3) {
							outline.upright[loopIndex][edge].push_back(std::move(ring));
						}
					};
					const auto ground = [](const Vec2i64&) { return 0.0; };
					const auto capHeight = [](const Vec2i64&) { return 1.0; };
					const auto pieceHeight = [&](const Vec2i64& point) { return piece.cap ? 1.0 : raiseUnder(piece.loop, piece.edge, point); };
					stretch(std::max(start, 0.0), std::min(end, length), ground, pieceHeight);
					if (!piece.cap) {
						return;
					}
					if (insetsMm[loopIndex][before] > 0) {
						stretch(start, std::min(end, 0.0), [&](const Vec2i64& point) { return raiseUnder(loopIndex, before, point); }, capHeight);
					}
					if (insetsMm[loopIndex][after] > 0) {
						stretch(std::max(start, length), end, [&](const Vec2i64& point) { return raiseUnder(loopIndex, after, point); }, capHeight);
					}
				});
			}
		}
		return outline;
	}

	Ring capRing(const InsetLoop& loop) {
		Ring ring;
		ring.reserve(loop.base.size() * 2);
		for (std::size_t edge = 0; edge < loop.base.size(); ++edge) {
			ring.push_back(loop.capFrom[edge]);
			ring.push_back(loop.capTo[edge]);
		}
		dropRepeats(ring);
		return ring;
	}

	Ring faceFootprint(const InsetLoop& loop, std::size_t edge) {
		const std::size_t count = loop.base.size();
		Ring			  face{loop.base[edge], loop.base[(edge + 1) % count], loop.capTo[edge], loop.capFrom[edge]};
		dropRepeats(face);
		if (face.size() < 3 || signedAreaDoubled(face).sign() == 0) {
			return {};
		}
		return face;
	}

	std::vector<Vec2i64> loopPoints(const std::vector<RegionEdge>& loop) {
		std::vector<Vec2i64> points;
		points.reserve(loop.size());
		for (const RegionEdge& edge : loop) {
			points.push_back(edge.from);
		}
		return points;
	}

	std::vector<std::vector<std::int64_t>> edgeTapersMm(
		const std::vector<WallSegment>& segments, const WallBands& bands, const std::vector<std::vector<RegionEdge>>& loops,
		std::span<const std::int64_t> taperMm
	) {
		// The middle of the segment's band edge whose line the edge lies on, a face (along the segment) or an end; none
		// where it lies on neither.
		const auto bandEdgeUnder = [&](std::size_t segment, const RegionEdge& edge, bool face) -> std::optional<Point> {
			const WallSegment& wall = segments[segment];
			const Ring&		   band = bands.bands[segment];
			const Point		   direction = unit(minus(toPoint(wall.b), toPoint(wall.a)));
			for (std::size_t corner = 0; corner < band.size(); ++corner) {
				const Vec2i64& from = band[corner];
				const Vec2i64& to = band[(corner + 1) % band.size()];
				if (from == to) {
					continue;
				}
				const bool alongTheWall = std::abs(crossOf(direction, minus(toPoint(to), toPoint(from)))) <= kOnLineMm;
				if (alongTheWall == face && distanceFromLine(from, to, edge.from) <= kOnLineMm && distanceFromLine(from, to, edge.to) <= kOnLineMm) {
					return Point{(static_cast<double>(from.x) + static_cast<double>(to.x)) * 0.5, (static_cast<double>(from.y) + static_cast<double>(to.y)) * 0.5};
				}
			}
			return std::nullopt;
		};
		const auto onFace = [&](std::size_t segment, const RegionEdge& edge) { return bandEdgeUnder(segment, edge, true).has_value(); };
		// A wall tapers across its thickness and not along its length. A band's end where the wall stops in the open, at
		// a vertex no other segment of the graph reaches, has no taper and stands straight (section 5.3). The graph's
		// segments count built or not: a wall a blueprint continues is joined there, and its end is the seam's.
		std::map<Vec2i64, std::size_t> endsAt;
		for (const WallSegment& wall : segments) {
			++endsAt[wall.a];
			++endsAt[wall.b];
		}
		const auto endTaper = [&](std::size_t segment, const RegionEdge& edge) -> std::optional<std::int64_t> {
			const std::optional<Point> middle = bandEdgeUnder(segment, edge, false);
			if (!middle.has_value()) {
				return std::nullopt;
			}
			const WallSegment& wall = segments[segment];
			const Point		   toA = minus(toPoint(wall.a), *middle);
			const Point		   toB = minus(toPoint(wall.b), *middle);
			const Vec2i64&	   vertex = dotOf(toA, toA) <= dotOf(toB, toB) ? wall.a : wall.b;
			return endsAt.at(vertex) == 1 ? 0 : taperMm[segment];
		};

		std::vector<std::vector<std::int64_t>> tapers;
		tapers.reserve(loops.size());
		for (const std::vector<RegionEdge>& loop : loops) {
			std::vector<std::int64_t> loopTapers;
			loopTapers.reserve(loop.size());
			for (const RegionEdge& edge : loop) {
				if (edge.kind == RegionEdgeKind::Seam) {
					loopTapers.push_back(0);
					continue;
				}
				const WallSegment&		 own = segments[edge.index];
				std::vector<std::size_t> candidates{edge.index};
				for (std::size_t other = 0; other < segments.size(); ++other) {
					const WallSegment& wall = segments[other];
					if (other != edge.index && (wall.a == own.a || wall.a == own.b || wall.b == own.a || wall.b == own.b)) {
						candidates.push_back(other);
					}
				}
				std::optional<std::int64_t> taper;
				for (const std::size_t candidate : candidates) {
					if (!taper.has_value() && onFace(candidate, edge)) {
						taper = taperMm[candidate];
					}
				}
				for (const std::size_t candidate : candidates) {
					if (!taper.has_value()) {
						taper = endTaper(candidate, edge);
					}
				}
				if (!taper.has_value()) {
					// A junction's squared tip: the junction is at the end of the edge's own segment nearer the edge.
					const Point	  middle{(static_cast<double>(edge.from.x) + static_cast<double>(edge.to.x)) * 0.5,
										 (static_cast<double>(edge.from.y) + static_cast<double>(edge.to.y)) * 0.5};
					const Point	  toA = minus(toPoint(own.a), middle);
					const Point	  toB = minus(toPoint(own.b), middle);
					const Vec2i64 vertex = dotOf(toA, toA) <= dotOf(toB, toB) ? own.a : own.b;
					std::int64_t  largest = 0;
					for (std::size_t segment = 0; segment < segments.size(); ++segment) {
						if (segments[segment].a == vertex || segments[segment].b == vertex) {
							largest = std::max(largest, taperMm[segment]);
						}
					}
					taper = largest;
				}
				loopTapers.push_back(*taper);
			}
			tapers.push_back(std::move(loopTapers));
		}
		return tapers;
	}

	void joinCollinearEdges(std::vector<RegionEdge>& loop, std::vector<std::int64_t>& perEdge) {
		bool joined = true;
		while (joined && loop.size() > 3) {
			joined = false;
			for (std::size_t edge = 0; edge < loop.size() && loop.size() > 3; ++edge) {
				const std::size_t	next = (edge + 1) % loop.size();
				const RegionEdge& first = loop[edge];
				const RegionEdge& second = loop[next];
				const Point		  firstAlong = minus(toPoint(first.to), toPoint(first.from));
				const Point		  secondAlong = minus(toPoint(second.to), toPoint(second.from));
				if (first.kind != second.kind || perEdge[edge] != perEdge[next] || dotOf(firstAlong, secondAlong) <= 0.0 ||
					distanceFromLine(first.from, second.to, first.to) > kOnLineMm) {
					continue;
				}
				loop[edge].to = second.to;
				loop.erase(loop.begin() + static_cast<std::ptrdiff_t>(next));
				perEdge.erase(perEdge.begin() + static_cast<std::ptrdiff_t>(next));
				joined = true;
			}
		}
	}

} // namespace geometry
