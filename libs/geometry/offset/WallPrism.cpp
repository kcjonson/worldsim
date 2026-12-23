#include "WallPrism.h"

#include "../boolean/RingBoolean.h"
#include "../core/BoxTree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <utility>

namespace geometry {

	namespace {

		// How far off a line a point may be and still lie on it (walls-with-height 5.3). A junction polygon's
		// corners and a band's are each rounded to the millimetre, so a point of one on the other's line can be a
		// millimetre and a half off it.
		constexpr double kOnLineMm = 2.0;

		// How far along its wall a jamb of a wall cut through may be from the end of its opening's span
		// (walls-with-height 5.2). The gap is cut at a whole millimetre from the segment's first end by the
		// offsetter's order, the jamb's corners and the span's end are each rounded to the millimetre, and the
		// view measures the gap back from the rounded span: about three millimetres at the most. No other edge of
		// a wall lies across it this near an opening, which sits its margin from the wall's ends.
		constexpr double kJambOverEndMm = 4.0;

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
				loop.collapsed = true;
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
					  // An edge with no inset that carries on the line of the edge beside it, as a seam does the face it
					  // continues: their corners are each rounded to the millimetre, so their directions differ by a
					  // hair, and the face's line moved in would meet the seam's metres along it. They are parallel.
					  const bool inLine = (before.inset == 0.0) != (after.inset == 0.0) && (previous + 1) % count == current &&
										  dotOf(before.direction, after.direction) > 0.0 &&
										  distanceFromLine(base[previous], base[(current + 1) % count], base[current]) <= kOnLineMm;
					  if (std::abs(sine) < kParallelSine || inLine) {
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
					loop.collapsed = true;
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
				loop.collapsed = true;
			} else if (!isSimple(cap).pass || signedAreaDoubled(cap).sign() != signedAreaDoubled(base).sign()) {
				outline.clipped = true;
			}
			outline.simple = outline.simple && !loop.collapsed;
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
		const auto pointsIn = [](const std::vector<Ring>& rings) {
			std::uint64_t points = 0;
			for (const Ring& ring : rings) {
				points += ring.size();
			}
			return points;
		};
		outline.booleanPoints += pointsIn(caps) + pointsIn(footprint);
		const std::vector<Ring> clippedCap = ringsOf(regionOfFills({std::move(caps), footprint}, {}, FillRule::Positive));

		// Each face as its edge gives it, before any clipping, in loop and edge order.
		struct RawFace {
			std::size_t loop = 0;
			std::size_t edge = 0;
			Ring		ring;
			Box			box;
			bool		clipped = false;
		};
		std::vector<RawFace> rawFaces;
		for (std::size_t loopIndex = 0; loopIndex < outline.loops.size(); ++loopIndex) {
			const InsetLoop& loop = outline.loops[loopIndex];
			outline.faces[loopIndex].resize(loop.base.size());
			for (std::size_t edge = 0; edge < loop.base.size(); ++edge) {
				// An edge with no inset has no ground of its own: what its mitre lines leave beside it is the cap's, and
				// its face is the straight one (upright).
				Ring face = insetsMm[loopIndex][edge] > 0 ? faceFootprint(loop, edge) : Ring{};
				if (!face.empty()) {
					const Box box = boxOf(face);
					rawFaces.push_back({loopIndex, edge, std::move(face), box});
				}
			}
		}

		// One sharp join must not cost every face of the region a boolean against the whole footprint and cap, which
		// grows with the square of its edges. A face nothing else reaches is placed as it is, and only the others are
		// clipped. A face is left alone when it is a convex ring wound as the footprint is; no edge of the footprint,
		// the clipped cap, or another face passes through its inside, of the edges near it, found through a tree
		// over every ring edge's box; and a point inside it lies outside the clipped cap. It lies inside the
		// footprint without a test: its base edge is the footprint's own, with the wall on the face's side. Every
		// doubt clips the face.
		struct RingEdge {
			Vec2i64		from;
			Vec2i64		to;
			std::size_t face = 0; // kNoFace for the footprint's and the cap's
			bool		cap = false;
		};
		static constexpr std::size_t kNoFace = std::numeric_limits<std::size_t>::max();
		// Two crossing fractions along an edge closer than this are not told apart.
		static constexpr double kSameCrossing = 1.0e-9;
		std::vector<RingEdge>	ringEdges;
		std::vector<TreeBox>	ringEdgeBoxes;
		const auto				addRing = [&](const Ring& ring, std::size_t face, bool cap) {
			 for (std::size_t index = 0; index < ring.size(); ++index) {
				 const Vec2i64& from = ring[index];
				 const Vec2i64& to = ring[(index + 1) % ring.size()];
				 if (from == to) {
					 continue;
				 }
				 ringEdges.push_back({from, to, face, cap});
				 ringEdgeBoxes.push_back({
					 static_cast<double>(std::min(from.x, to.x)),
					 static_cast<double>(std::min(from.y, to.y)),
					 static_cast<double>(std::max(from.x, to.x)),
					 static_cast<double>(std::max(from.y, to.y)),
				 });
			 }
		};
		for (const Ring& ring : footprint) {
			addRing(ring, kNoFace, false);
		}
		for (const Ring& ring : clippedCap) {
			addRing(ring, kNoFace, true);
		}
		for (std::size_t face = 0; face < rawFaces.size(); ++face) {
			addRing(rawFaces[face].ring, face, false);
		}
		const BoxTree ringEdgeTree(std::move(ringEdgeBoxes));
		const auto	  convexAndWound = [](const Ring& ring) {
			   if (ring.size() < 3 || signedAreaDoubled(ring).sign() <= 0) {
				   return false;
			   }
			   for (std::size_t index = 0; index < ring.size(); ++index) {
				   const Vec2i64& corner = ring[(index + 1) % ring.size()];
				   if (cross(corner - ring[index], ring[(index + 2) % ring.size()] - corner).sign() < 0) {
					   return false;
				   }
			   }
			   return true;
		};
		// Whether a segment may pass through a convex ring's inside: false only where it surely does not. Each side's
		// test is exact; where the segment crosses two sides' lines at fractions too close to tell apart, it may.
		const auto mayPassThrough = [](const Ring& ring, const Vec2i64& from, const Vec2i64& to) {
			double low = 0.0;
			double high = 1.0;
			for (std::size_t index = 0; index < ring.size(); ++index) {
				const Vec2i64 side = ring[(index + 1) % ring.size()] - ring[index];
				const Int128  atFrom = cross(side, from - ring[index]);
				const Int128  atTo = cross(side, to - ring[index]);
				if (atFrom.sign() <= 0 && atTo.sign() <= 0) {
					return false;
				}
				if (atFrom.sign() > 0 && atTo.sign() > 0) {
					continue;
				}
				const double crossing = atFrom.toDouble() / (atFrom.toDouble() - atTo.toDouble());
				if (atFrom.sign() <= 0) {
					low = std::max(low, crossing);
				} else {
					high = std::min(high, crossing);
				}
			}
			return low <= high + kSameCrossing;
		};
		// Whether a point clear of every cap edge lies in the clipped cap: the cap edges a ray from it crosses, counted.
		const auto inClippedCap = [&](Point point) {
			bool inside = false;
			ringEdgeTree.each({point.x, point.y, std::numeric_limits<double>::max(), point.y}, [&](std::size_t index) {
				const RingEdge& ringEdge = ringEdges[index];
				const Point		from = toPoint(ringEdge.from);
				const Point		to = toPoint(ringEdge.to);
				if (!ringEdge.cap || (from.y > point.y) == (to.y > point.y)) {
					return;
				}
				if (from.x + (point.y - from.y) / (to.y - from.y) * (to.x - from.x) > point.x) {
					inside = !inside;
				}
			});
			return inside;
		};
		for (std::size_t face = 0; face < rawFaces.size(); ++face) {
			RawFace& rawFace = rawFaces[face];
			const TreeBox faceBox{
				static_cast<double>(rawFace.box.low.x),
				static_cast<double>(rawFace.box.low.y),
				static_cast<double>(rawFace.box.high.x),
				static_cast<double>(rawFace.box.high.y),
			};
			if (!convexAndWound(rawFace.ring)) {
				// What such a ring reaches is not tested for, so every face with an edge in its box is clipped with it:
				// one lying whole inside it has no edge of it passing through. A standing edge's face is a trapezoid,
				// its cap edge on a line parallel to its base and running the same way, and a dropped edge's a triangle
				// to one point, so the rings that come here are a dropped edge's between two parallel standing ones,
				// which can cross itself, one wound the other way, and one a millimetre's rounding dents.
				rawFace.clipped = true;
				ringEdgeTree.each(faceBox, [&](std::size_t index) {
					if (ringEdges[index].face != kNoFace) {
						rawFaces[ringEdges[index].face].clipped = true;
					}
				});
				continue;
			}
			ringEdgeTree.each(faceBox, [&](std::size_t index) {
				const RingEdge& ringEdge = ringEdges[index];
				if (ringEdge.face == face || !mayPassThrough(rawFace.ring, ringEdge.from, ringEdge.to)) {
					return;
				}
				rawFace.clipped = true;
				// Two faces that overlap are both clipped, whichever of them holds the other's edge.
				if (ringEdge.face != kNoFace) {
					rawFaces[ringEdge.face].clipped = true;
				}
			});
			if (!rawFace.clipped) {
				Point centre;
				for (const Vec2i64& corner : rawFace.ring) {
					centre = plus(centre, toPoint(corner), 1.0 / static_cast<double>(rawFace.ring.size()));
				}
				rawFace.clipped = inClippedCap(centre);
			}
		}

		// All the face pieces in one group: each ring is wound with its piece, so together they fill what each fills
		// alone, and the boolean's work does not grow with a group a face.
		std::vector<Ring> facePieces;
		for (std::size_t face = 0; face < rawFaces.size(); ++face) {
			const RawFace&	  rawFace = rawFaces[face];
			std::vector<Ring> pieces{rawFace.ring};
			if (rawFace.clipped) {
				std::vector<std::vector<Ring>> without{clippedCap};
				outline.booleanPoints += rawFace.ring.size() + pointsIn(footprint) + pointsIn(clippedCap);
				for (std::size_t earlier = 0; earlier < face; ++earlier) {
					const Box& other = rawFaces[earlier].box;
					if (other.low.x < rawFace.box.high.x && rawFace.box.low.x < other.high.x && other.low.y < rawFace.box.high.y &&
						rawFace.box.low.y < other.high.y) {
						outline.booleanPoints += rawFaces[earlier].ring.size();
						without.push_back({rawFaces[earlier].ring});
					}
				}
				pieces = ringsOf(regionOfFills({{rawFace.ring}, footprint}, without, FillRule::Positive));
			}
			facePieces.insert(facePieces.end(), pieces.begin(), pieces.end());
			outline.faces[rawFace.loop][rawFace.edge] = std::move(pieces);
		}
		// A piece of what is left thinner (twice its area over its perimeter) than the booleans' millimetre is rounding, not
		// cap: a cut point on a long edge rounds off it, and the footprint less the faces keeps the sliver between, as long
		// as the edge. Drawn, it would be a cap at the wrong height with a top stroke round it.
		outline.booleanPoints += pointsIn(footprint) + pointsIn(facePieces);
		for (RegionPolygon& piece : regionOfFills({footprint}, {std::move(facePieces)}, FillRule::Positive)) {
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

	NotchedOutline notchOutline(const std::vector<std::vector<RegionEdge>>& loops, std::span<const OutlineNotch> notches) {
		NotchedOutline out;
		out.loops = loops;
		out.placed.assign(notches.size(), 0);
		// Per edge of out.loops, the edge of the outline as it was given that it is a piece of. A face is measured
		// on that edge's line, the wall's own, and never on a piece's: a piece ends at a notch's rounded points, and
		// a line through those would carry their rounding on to the next notch along the face.
		struct FaceLine {
			Vec2i64 from;
			Vec2i64 to;
		};
		std::vector<std::vector<FaceLine>> faceLines(loops.size());
		for (std::size_t loop = 0; loop < loops.size(); ++loop) {
			for (const RegionEdge& edge : loops[loop]) {
				faceLines[loop].push_back({edge.from, edge.to});
			}
		}

		for (std::size_t notchIndex = 0; notchIndex < notches.size(); ++notchIndex) {
			const OutlineNotch& notch = notches[notchIndex];
			const Point			from = toPoint(notch.from);
			const Point			to = toPoint(notch.to);
			const Point			along = unit(minus(to, from));
			const Point			left{-along.y, along.x};
			// An opening with no thickness (a preset the registry does not hold) has no notch.
			if ((along.x == 0.0 && along.y == 0.0) || notch.openingHalfMm <= 0) {
				continue;
			}

			if (notch.through) {
				// The two edges across the wall at the span's ends: each has both its points over one end.
				const auto overEnd = [&](const Vec2i64& point, Point end) {
					return std::abs(dotOf(minus(toPoint(point), end), along)) <= kJambOverEndMm;
				};
				std::vector<RegionEdge*> jambs;
				for (std::vector<RegionEdge>& loop : out.loops) {
					for (RegionEdge& edge : loop) {
						if (edge.kind == RegionEdgeKind::Wall && edge.index == notch.segment && edge.notch == kNoNotch &&
							((overEnd(edge.from, from) && overEnd(edge.to, from)) || (overEnd(edge.from, to) && overEnd(edge.to, to)))) {
							jambs.push_back(&edge);
						}
					}
				}
				if (jambs.size() == 2) {
					for (RegionEdge* jamb : jambs) {
						jamb->kind = RegionEdgeKind::Jamb;
						jamb->notch = notchIndex;
					}
					out.placed[notchIndex] = 1;
				}
				continue;
			}

			const std::int64_t depthMm = notch.wallHalfMm - notch.openingHalfMm;
			if (depthMm <= 0) {
				continue;
			}
			// On each face, the one Wall edge of the segment that holds the whole span. An edge is on the face when
			// the span's two ends on the centreline are the wall's half thickness from the face's line, on the face's
			// side, within kFaceWithinMm: measured there, each end is off by its own rounding and by how far the
			// line's two ends stand from the face, and by no more however long the wall and however many notches the
			// face already holds. A line laid through the span itself would turn with the rounding of two points a
			// door's width apart and leave a long wall's face by millimetres.
			struct Cut {
				std::size_t				  loop = 0;
				std::size_t				  edge = 0;
				std::array<RegionEdge, 5> pieces;
			};
			const auto cutOn = [&](double side) -> std::optional<Cut> {
				for (std::size_t loop = 0; loop < out.loops.size(); ++loop) {
					for (std::size_t edgeIndex = 0; edgeIndex < out.loops[loop].size(); ++edgeIndex) {
						const RegionEdge& edge = out.loops[loop][edgeIndex];
						if (edge.kind != RegionEdgeKind::Wall || edge.index != notch.segment) {
							continue;
						}
						const FaceLine& line = faceLines[loop][edgeIndex];
						const Point		start = toPoint(line.from);
						const Point		run = minus(toPoint(line.to), start);
						const double	lengthSquared = dotOf(run, run);
						if (lengthSquared <= 0.0) {
							continue;
						}
						const double length = std::sqrt(lengthSquared);
						// The distance is the whole one to the line, not its part across the wall: the wall's end is
						// square to the face and far from both points, and only a line along the wall passes both at
						// the half thickness on one side.
						const auto wallHalf = static_cast<double>(notch.wallHalfMm);
						const auto passesAtTheFace = [&](Point centre) {
							const Point toward = minus(plus(start, run, dotOf(minus(centre, start), run) / lengthSquared), centre);
							return dotOf(toward, left) * side > 0.0 && std::abs(std::sqrt(dotOf(toward, toward)) - wallHalf) <= kFaceWithinMm;
						};
						if (!passesAtTheFace(from) || !passesAtTheFace(to)) {
							continue;
						}
						// Along the face's line: the span, and the piece of the face this edge is, which runs the
						// line's way and must hold the span clear of both its ends.
						const auto alongLine = [&](Point point) { return dotOf(minus(point, start), run) / lengthSquared; };
						double	   first = alongLine(from);
						double	   second = alongLine(to);
						if (first > second) {
							std::swap(first, second);
						}
						const Vec2i64 spanFrom = rounded(plus(start, run, first));
						const Vec2i64 spanTo = rounded(plus(start, run, second));
						if (first <= alongLine(toPoint(edge.from)) || second >= alongLine(toPoint(edge.to)) || spanFrom == edge.from ||
							spanTo == edge.to || spanFrom == spanTo) {
							continue;
						}
						// Inward is toward the centreline, square to the face's line.
						const Point	  acrossEdge{-run.y / length, run.x / length};
						const double  inward = dotOf(acrossEdge, left) * side > 0.0 ? -1.0 : 1.0;
						const Vec2i64 innerFrom = rounded(plus(toPoint(spanFrom), acrossEdge, inward * static_cast<double>(depthMm)));
						const Vec2i64 innerTo = rounded(plus(toPoint(spanTo), acrossEdge, inward * static_cast<double>(depthMm)));
						Cut			  cut{.loop = loop, .edge = edgeIndex, .pieces = {}};
						cut.pieces[0] = {.from = edge.from, .to = spanFrom, .index = edge.index};
						cut.pieces[1] = {.from = spanFrom, .to = innerFrom, .index = edge.index, .kind = RegionEdgeKind::Jamb, .notch = notchIndex};
						cut.pieces[2] = {.from = innerFrom, .to = innerTo, .index = edge.index, .kind = RegionEdgeKind::Leaf, .notch = notchIndex};
						cut.pieces[3] = {.from = innerTo, .to = spanTo, .index = edge.index, .kind = RegionEdgeKind::Jamb, .notch = notchIndex};
						cut.pieces[4] = {.from = spanTo, .to = edge.to, .index = edge.index};
						return cut;
					}
				}
				return std::nullopt;
			};
			const std::optional<Cut> oneFace = cutOn(1.0);
			const std::optional<Cut> otherFace = cutOn(-1.0);
			if (!oneFace.has_value() || !otherFace.has_value()) {
				continue;
			}
			std::array<Cut, 2> cuts{*oneFace, *otherFace};
			// The later edge of a loop first, so the earlier cut's place holds.
			if (cuts[0].loop == cuts[1].loop && cuts[0].edge < cuts[1].edge) {
				std::swap(cuts[0], cuts[1]);
			}
			std::vector<std::vector<RegionEdge>> notched = out.loops;
			for (const Cut& cut : cuts) {
				std::vector<RegionEdge>& loop = notched[cut.loop];
				loop[cut.edge] = cut.pieces[0];
				loop.insert(loop.begin() + static_cast<std::ptrdiff_t>(cut.edge) + 1, cut.pieces.begin() + 1, cut.pieces.end());
			}
			// Each loop a cut went into is checked once: the two faces of a wall in the open are one loop.
			const bool bothInOneLoop = cuts[0].loop == cuts[1].loop;
			const bool simple = isSimple(loopPoints(notched[cuts[0].loop])).pass &&
								(bothInOneLoop || isSimple(loopPoints(notched[cuts[1].loop])).pass);
			if (simple) {
				out.loops = std::move(notched);
				out.placed[notchIndex] = 1;
				// A cut's five pieces lie along the line its edge did, in the order the loops took them.
				for (const Cut& cut : cuts) {
					std::vector<FaceLine>& lines = faceLines[cut.loop];
					const FaceLine		   line = lines[cut.edge];
					lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(cut.edge) + 1, cut.pieces.size() - 1, line);
				}
			}
		}
		return out;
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

		// The segments at each graph vertex, in rising order, so an edge finds its neighbours without a pass over
		// every segment.
		std::map<Vec2i64, std::vector<std::size_t>> segmentsAt;
		for (std::size_t segment = 0; segment < segments.size(); ++segment) {
			segmentsAt[segments[segment].a].push_back(segment);
			if (segments[segment].b != segments[segment].a) {
				segmentsAt[segments[segment].b].push_back(segment);
			}
		}

		std::vector<std::vector<std::int64_t>> tapers;
		tapers.reserve(loops.size());
		for (const std::vector<RegionEdge>& loop : loops) {
			std::vector<std::int64_t> loopTapers;
			loopTapers.reserve(loop.size());
			for (const RegionEdge& edge : loop) {
				if (edge.kind == RegionEdgeKind::Seam || edge.kind == RegionEdgeKind::Leaf) {
					loopTapers.push_back(0);
					continue;
				}
				if (edge.kind == RegionEdgeKind::Jamb) {
					// A jamb lies on no band's end: it keeps its wall's taper.
					loopTapers.push_back(taperMm[edge.index]);
					continue;
				}
				const WallSegment&		 own = segments[edge.index];
				// The edge's own segment first, then its neighbours at either end in rising order.
				std::vector<std::size_t> candidates{edge.index};
				for (const Vec2i64& vertex : {own.a, own.b}) {
					for (const std::size_t other : segmentsAt.at(vertex)) {
						if (other != edge.index) {
							candidates.push_back(other);
						}
					}
				}
				std::sort(candidates.begin() + 1, candidates.end());
				candidates.erase(std::unique(candidates.begin() + 1, candidates.end()), candidates.end());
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
					for (const std::size_t segment : segmentsAt.at(vertex)) {
						largest = std::max(largest, taperMm[segment]);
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
		const auto continues = [](const RegionEdge& first, std::int64_t firstValue, const RegionEdge& second, std::int64_t secondValue) {
			const Point firstAlong = minus(toPoint(first.to), toPoint(first.from));
			const Point secondAlong = minus(toPoint(second.to), toPoint(second.from));
			return first.kind == second.kind && first.across == second.across && firstValue == secondValue && dotOf(firstAlong, secondAlong) > 0.0 &&
				   distanceFromLine(first.from, second.to, first.to) <= kOnLineMm;
		};
		// Joined until no two neighbours are one line, at the cost of the loop's edges once. Each edge is put after the
		// kept ones, moved down in place, and the last two kept are joined while they are one line: a join lengthens
		// an edge, so the pair it makes with the one before it is tried again, and a pair that did not join is left
		// only while neither of its edges changes. `standing` counts the loop's edges as they stand, the kept and
		// those to come.
		std::size_t first = 0;
		std::size_t kept = 0;
		std::size_t standing = loop.size();
		const auto	joinLastTwo = [&]() {
			 bool joined = false;
			 while (kept - first >= 2 && standing > 3 && continues(loop[kept - 2], perEdge[kept - 2], loop[kept - 1], perEdge[kept - 1])) {
				 loop[kept - 2].to = loop[kept - 1].to;
				 --kept;
				 --standing;
				 joined = true;
			 }
			 return joined;
		};
		for (std::size_t edge = 0; edge < loop.size(); ++edge) {
			loop[kept] = loop[edge];
			perEdge[kept] = perEdge[edge];
			++kept;
			joinLastTwo();
		}
		// Round the loop's start the same way: the last edge takes the first while they are one line, and each time it
		// does, the pair it makes with the one before it is tried again.
		for (bool joined = true; joined;) {
			joined = false;
			if (standing > 3 && continues(loop[kept - 1], perEdge[kept - 1], loop[first], perEdge[first])) {
				loop[kept - 1].to = loop[first].to;
				++first;
				--standing;
				joined = true;
			}
			joined = joinLastTwo() || joined;
		}
		loop.erase(loop.begin() + static_cast<std::ptrdiff_t>(kept), loop.end());
		loop.erase(loop.begin(), loop.begin() + static_cast<std::ptrdiff_t>(first));
		perEdge.erase(perEdge.begin() + static_cast<std::ptrdiff_t>(kept), perEdge.end());
		perEdge.erase(perEdge.begin(), perEdge.begin() + static_cast<std::ptrdiff_t>(first));
	}

	Ring joinCollinearEdges(const Ring& ring) {
		const std::size_t		  count = ring.size();
		std::vector<RegionEdge>	  loop(count);
		std::vector<std::int64_t> perEdge(count, 0);
		for (std::size_t index = 0; index < count; ++index) {
			loop[index] = {.from = ring[index], .to = ring[(index + 1) % count]};
		}
		joinCollinearEdges(loop, perEdge);
		Ring joined;
		joined.reserve(loop.size());
		for (const RegionEdge& edge : loop) {
			joined.push_back(edge.from);
		}
		return joined;
	}

} // namespace geometry
