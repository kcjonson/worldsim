#include "PaintedArea.h"

#include "RingBoolean.h"

#include "../arrangement/SnapRounding.h"
#include "../core/BoxTree.h"
#include "../core/DirectionTable.h"
#include "../core/Int128.h"
#include "../core/IntegerDivision.h"
#include "../offset/WallOffset.h" // simplifyRing
#include "../predicates/Predicates.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <iterator>
#include <tuple>
#include <utility>

namespace geometry {

	namespace {

		constexpr std::size_t											kCircleSides = 32;
		constexpr std::int64_t											kDirectionScale = std::int64_t{1} << 30;
		constexpr std::array<std::array<std::int64_t, 2>, kCircleSides> kDirections = directionTable<kCircleSides>(kDirectionScale);

		// The outline may stray from the brush's true sweep by this much, or a 200th of the brush's width if that is more.
		constexpr std::int64_t kLeastToleranceMm = 5;
		constexpr std::int64_t kWidthsPerTolerance = 200;
		// A pixel counts for no more ground than this share of the brush's width, or far out a narrow brush would paint gaps in.
		constexpr std::int64_t kWidthsPerPixel = 20;
		// Bare ground between two passes up to this share of the brush's width is a miss.
		constexpr std::int64_t kWidthsPerMiss = 10;

		// Whether a ring's area over half its length, which for a strip is its width, is under `widthMm`.
		bool narrowerThan(const Ring& ring, std::int64_t widthMm) {
			double around = 0.0;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const Vec2i64 run = ring[(corner + 1) % ring.size()] - ring[corner];
				around += std::sqrt(dot(run, run).toDouble());
			}
			return signedAreaDoubled(ring).magnitude().toDouble() < static_cast<double>(widthMm) * around;
		}

		Ring withoutStraightCorners(const Ring& ring) {
			Ring			  bent;
			const std::size_t count = ring.size();
			for (std::size_t corner = 0; corner < count; ++corner) {
				if (orientation(ring[(corner + count - 1) % count], ring[corner], ring[(corner + 1) % count]) != Orientation::Collinear) {
					bent.push_back(ring[corner]);
				}
			}
			return bent;
		}

		std::size_t pointCount(const RegionPolygon& region) {
			std::size_t count = region.outer.size();
			for (const Ring& hole : region.holes) {
				count += hole.size();
			}
			return count;
		}

		// The rings with every edge cut where it crosses or passes another's corner, in one pass whatever the edges, so that the
		// union after it has nothing to round. The arrangement alone can take thousands of passes over two edges a millimetre
		// apart, which is what two strokes side by side make.
		std::vector<Ring> cutWhereTheyMeet(const std::vector<Ring>& rings) {
			std::vector<SnapSegment> edges;
			for (const Ring& ring : rings) {
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					edges.push_back({ring[corner], ring[(corner + 1) % ring.size()]});
				}
			}
			const std::vector<Vec2i64> hot = hotPoints(edges);
			const SnappedChains		   chains = snapToHotPoints(edges, hot);
			std::vector<Ring>		   cut;
			cut.reserve(rings.size());
			std::size_t edge = 0;
			for (const Ring& ring : rings) {
				Ring& out = cut.emplace_back();
				for (std::size_t corner = 0; corner < ring.size(); ++corner, ++edge) {
					const auto chain = chains.chain(edge);
					for (std::size_t link = 0; link + 1 < chain.size(); ++link) {
						out.push_back(hot[chain[link]]);
					}
				}
			}
			return cut;
		}

		// A run of a ring's corners to leave out: those after `from` and before `to`, which one edge then joins.
		struct ShortCut {
			std::size_t from = 0;
			std::size_t to = 0;
			std::size_t dropped = 0;
			// Twice the area between the run and the new edge, below zero where the edge takes ground in.
			Int128		areaDoubled;
			std::size_t pocketFrom = 0; // the run's corners that go round the pocket it closes
			std::size_t pocketTo = 0;
		};

		enum class NearCorners : std::uint8_t {
			OverBareGround, // only where the ground between the corner and the edge isn't painted
			All,
		};

		// Shuts the ring wherever one of its corners is within `withinMm` of an edge it is no end of, by running an edge
		// straight from that corner to the far end of the edge it is near. No corner is ever added, so it ends. A slit goes in
		// one cut, from its mouth, since the longest run is taken first. Returns the pockets shut in that are at least
		// `visibleMm` wide.
		std::vector<Ring> shutGaps(Ring& ring, std::int64_t withinMm, NearCorners which, std::int64_t visibleMm) {
			std::vector<Ring> pockets;
			for (bool shut = true; shut && ring.size() > 3;) {
				shut = false;
				const std::size_t count = ring.size();
				const auto		  after = [count](std::size_t corner) {
					   return (corner + 1) % count;
				};

				std::vector<TreeBox> boxes;
				std::vector<Int128>	 sweptBefore(count + 1);
				boxes.reserve(count);
				for (std::size_t edge = 0; edge < count; ++edge) {
					const Vec2i64& start = ring[edge];
					const Vec2i64& end = ring[after(edge)];
					boxes.push_back(
						{static_cast<double>(std::min(start.x, end.x)),
						 static_cast<double>(std::min(start.y, end.y)),
						 static_cast<double>(std::max(start.x, end.x)),
						 static_cast<double>(std::max(start.y, end.y))}
					);
					sweptBefore[edge + 1] = sweptBefore[edge] + cross(start, end);
				}
				const BoxTree edges(std::move(boxes));

				const auto areaDoubled = [&](std::size_t from, std::size_t to) {
					const Int128 along =
						to > from ? sweptBefore[to] - sweptBefore[from] : sweptBefore[count] - sweptBefore[from] + sweptBefore[to];
					return along + cross(ring[to], ring[from]);
				};
				std::vector<ShortCut> cuts;
				for (std::size_t corner = 0; corner < count; ++corner) {
					const auto	  x = static_cast<double>(ring[corner].x);
					const auto	  y = static_cast<double>(ring[corner].y);
					const auto	  reach = static_cast<double>(withinMm);
					const TreeBox around{x - reach, y - reach, x + reach, y + reach};
					edges.each(around, [&](std::size_t edge) {
						const std::size_t next = after(edge);
						if (corner == edge || corner == next || !withinDistanceOfSegment(ring[corner], ring[edge], ring[next], withinMm)) {
							return;
						}
						// The edge splits the ring in two at the corner. The painted body is on one side, and the other is the gap.
						const ShortCut	onward{corner, next, (edge + count - corner) % count, areaDoubled(corner, next), corner, edge};
						const ShortCut	back{edge, corner, (corner + count - next) % count, areaDoubled(edge, corner), next, corner};
						const ShortCut& gap = onward.areaDoubled < back.areaDoubled ? onward : back;
						if ((which == NearCorners::OverBareGround && gap.areaDoubled.sign() > 0) || count - gap.dropped < 3) {
							return;
						}
						cuts.push_back(gap);
					});
				}
				std::sort(cuts.begin(), cuts.end(), [](const ShortCut& left, const ShortCut& right) {
					return std::tie(right.dropped, left.from, left.pocketFrom) < std::tie(left.dropped, right.from, right.pocketFrom);
				});

				// The runs come longest first, so one that meets a run already taken has an end in it.
				std::vector<bool> taken(count, false);
				std::vector<bool> dropped(count, false);
				std::size_t		  left = count;
				for (const ShortCut& cut : cuts) {
					if (taken[cut.from] || taken[cut.to] || left - cut.dropped < 3) {
						continue;
					}
					Ring pocket;
					for (std::size_t corner = cut.pocketFrom;; corner = after(corner)) {
						pocket.push_back(ring[corner]);
						if (corner == cut.pocketTo) {
							break;
						}
					}
					if (cut.areaDoubled.sign() < 0 && !narrowerThan(pocket, visibleMm)) {
						pockets.push_back(std::move(pocket));
					}
					taken[cut.from] = true;
					taken[cut.to] = true;
					for (std::size_t corner = after(cut.from); corner != cut.to; corner = after(corner)) {
						taken[corner] = true;
						dropped[corner] = true;
					}
					left -= cut.dropped;
					shut = true;
				}
				if (shut) {
					Ring kept;
					kept.reserve(left);
					for (std::size_t corner = 0; corner < count; ++corner) {
						if (!dropped[corner]) {
							kept.push_back(ring[corner]);
						}
					}
					ring = std::move(kept);
				}
			}
			return pockets;
		}

		// The way across bare ground from one edge of a ring square to another, no longer than a miss is wide.
		struct Crossing {
			struct End {
				std::size_t edge = 0;
				double		along = 0.0; // the ring, from its first corner
				Vec2i64		point;
			};
			End from;
			End to;
		};

		// Where the bare ground on a ring's right is no wider than a miss.
		struct NarrowGround {
			std::vector<double>	  lengthBefore; // each corner, and the whole way round at the end
			std::vector<Crossing> crossings;	// at the ends of each stretch of two edges that face
			// Along the ring, a place in each stretch with no edge across from it where the ground is too wide to be a slit's end
			// or its bend.
			std::vector<double> open;
			BoxTree				edges;
		};

		NarrowGround narrowGround(const Ring& ring, std::int64_t missMm) {
			const std::size_t count = ring.size();
			const auto		  miss = static_cast<double>(missMm);
			struct Edge {
				double x = 0.0; // its start, from the ring's first corner
				double y = 0.0;
				double length = 0.0;
				double alongX = 0.0;
				double alongY = 0.0;
			};
			NarrowGround		 out;
			std::vector<Edge>	 edges;
			std::vector<TreeBox> boxes;
			edges.reserve(count);
			boxes.reserve(count);
			out.lengthBefore.reserve(count + 1);
			out.lengthBefore.push_back(0.0);
			for (std::size_t corner = 0; corner < count; ++corner) {
				const Vec2i64 start = ring[corner] - ring[0];
				const Vec2i64 run = ring[(corner + 1) % count] - ring[corner];
				const auto	  x = static_cast<double>(start.x);
				const auto	  y = static_cast<double>(start.y);
				const auto	  runX = static_cast<double>(run.x);
				const auto	  runY = static_cast<double>(run.y);
				const double  length = std::hypot(runX, runY);
				edges.push_back({x, y, length, length > 0.0 ? runX / length : 0.0, length > 0.0 ? runY / length : 0.0});
				boxes.push_back({std::min(x, x + runX), std::min(y, y + runY), std::max(x, x + runX), std::max(y, y + runY)});
				out.lengthBefore.push_back(out.lengthBefore.back() + length);
			}
			out.edges = BoxTree(boxes);

			std::vector<std::pair<double, double>> faced;
			for (std::size_t index = 0; index < count; ++index) {
				const Edge&	   edge = edges[index];
				const TreeBox& box = boxes[index];
				out.edges.each({box.lowX - miss, box.lowY - miss, box.highX + miss, box.highY + miss}, [&](std::size_t other) {
					const Edge&	 across = edges[other];
					const double turn = edge.alongX * across.alongX + edge.alongY * across.alongY;
					if (turn >= 0.0) {
						return; // the two sides of a slit run opposite ways
					}
					const double fromX = edge.x - across.x;
					const double fromY = edge.y - across.y;
					const double alongStart = fromX * across.alongX + fromY * across.alongY;
					const double awayStart = fromX * across.alongY - fromY * across.alongX; // to its right, the bare side
					const double awayPerMm = edge.alongX * across.alongY - edge.alongY * across.alongX;
					double		 low = 0.0;
					double		 high = edge.length;
					const auto	 keepWithin = [&](double start, double perMm, double most) {
						  if (perMm == 0.0) {
							  high = start < 0.0 || start > most ? -1.0 : high;
							  return;
						  }
						  const double atNone = -start / perMm;
						  const double atMost = (most - start) / perMm;
						  low = std::max(low, std::min(atNone, atMost));
						  high = std::min(high, std::max(atNone, atMost));
					};
					keepWithin(alongStart, turn, across.length);
					keepWithin(awayStart, awayPerMm, miss);
					if (low >= high) {
						return;
					}
					faced.emplace_back(out.lengthBefore[index] + low, out.lengthBefore[index] + high);
					const auto endOn = [&](std::size_t on, double at) {
						const Edge& its = edges[on];
						return Crossing::End{
							.edge = on,
							.along = out.lengthBefore[on] + at,
							.point = ring[0] + Vec2i64{std::llround(its.x + its.alongX * at), std::llround(its.y + its.alongY * at)},
						};
					};
					for (const double at : {low, high}) {
						out.crossings.push_back({endOn(index, at), endOn(other, std::clamp(alongStart + turn * at, 0.0, across.length))});
					}
				});
			}

			// A slit's blunt end and the outside of its bends have nothing across from them, but no room for a circle much wider
			// than the slit: round a square bend one is 1.17 times as wide.
			constexpr double kWidthsAtABend = 1.2;
			constexpr double kCirclesPerMiss = 4.0;
			const double	 radius = miss * kWidthsAtABend / 2.0;
			const double	 around = out.lengthBefore.back();
			const auto		 hasRoom = [&](double along) {
				  const auto		after = std::upper_bound(out.lengthBefore.begin(), out.lengthBefore.end() - 1, along);
				  const auto		index = static_cast<std::size_t>(after - out.lengthBefore.begin()) - 1;
				  const Edge&		edge = edges[index];
				  const double		at = along - out.lengthBefore[index];
				  const double		middleX = edge.x + edge.alongX * at + edge.alongY * radius; // touching the edge on its right
				  const double		middleY = edge.y + edge.alongY * at - edge.alongX * radius;
				  // The edges beside this one, on a round side, come a little nearer.
				  const double		clear = 0.97 * radius;
				  bool				fits = true;
				  out.edges.each({middleX - clear, middleY - clear, middleX + clear, middleY + clear}, [&](std::size_t other) {
					  const Edge&  its = edges[other];
					  const double fromX = middleX - its.x;
					  const double fromY = middleY - its.y;
					  const double nearest = std::clamp(fromX * its.alongX + fromY * its.alongY, 0.0, its.length);
					  fits = fits && std::hypot(fromX - its.alongX * nearest, fromY - its.alongY * nearest) >= clear;
				  });
				  return fits;
			};
			const auto addOpen = [&](double from, double length) {
				if (length <= 0.0) {
					return;
				}
				const double circles = std::ceil(length * kCirclesPerMiss / miss);
				for (double circle = 0.5; circle < circles; circle += 1.0) {
					const double along = std::fmod(from + length * circle / circles, around);
					if (hasRoom(along)) {
						out.open.push_back(along);
						return;
					}
				}
			};
			if (faced.empty()) {
				addOpen(0.0, around);
				return out;
			}
			std::sort(faced.begin(), faced.end());
			double reached = faced.front().second;
			for (const auto& [from, to] : faced) {
				addOpen(reached, from - reached);
				reached = std::max(reached, to);
			}
			addOpen(reached, faced.front().first + around - reached);
			return out;
		}

		// Whether the bare ground inside a hole is no wider than a miss anywhere.
		bool isMissThroughout(const Ring& hole, std::int64_t missMm) {
			return narrowerThan(hole, missMm) && narrowGround(hole, missMm).open.empty();
		}

		// Paints in every slit that is open at one end, from as far out as it is no wider than a miss. One that widens further in
		// is painted in only past there: shut at its mouth, it would be a hole.
		void fillMisses(Ring& ring, std::int64_t missMm) {
			// As deep as it is wide. Anything shallower is a dent in the edge, or its bend.
			constexpr double kLeastWayRound = 3.0;

			const NarrowGround narrow = narrowGround(ring, missMm);
			if (narrow.crossings.empty()) {
				return;
			}
			const std::size_t	count = ring.size();
			const double		around = narrow.lengthBefore.back();
			std::vector<Int128> sweptBefore(count + 1);
			for (std::size_t edge = 0; edge < count; ++edge) {
				sweptBefore[edge + 1] = sweptBefore[edge] + cross(ring[edge] - ring[0], ring[(edge + 1) % count] - ring[0]);
			}
			const auto wayOn = [around](double from, double to) { return to >= from ? to - from : to - from + around; };
			// Twice what the ring takes in going on from one end to the other and straight back: below zero, bare ground.
			const auto areaDoubled = [&](const Crossing::End& from, const Crossing::End& to) {
				const Vec2i64	  start = from.point - ring[0];
				const Vec2i64	  end = to.point - ring[0];
				const std::size_t first = (from.edge + 1) % count;
				Int128			  whole = sweptBefore[to.edge] - sweptBefore[first];
				if (to.edge < first) {
					whole = whole + sweptBefore[count];
				}
				return cross(start, ring[first] - ring[0]) + whole + cross(ring[to.edge] - ring[0], end) + cross(end, start);
			};

			struct Slit {
				Crossing mouth; // the ring goes round the slit from one end to the other
				double	 length = 0.0;
			};
			std::vector<Slit> slits;
			for (const Crossing& crossing : narrow.crossings) {
				Slit slit{.mouth = crossing};
				if (areaDoubled(slit.mouth.from, slit.mouth.to).sign() >= 0) {
					std::swap(slit.mouth.from, slit.mouth.to);
					if (areaDoubled(slit.mouth.from, slit.mouth.to).sign() >= 0) {
						continue;
					}
				}
				slit.length = wayOn(slit.mouth.from.along, slit.mouth.to.along);
				const Vec2i64 over = slit.mouth.to.point - slit.mouth.from.point;
				const double  mouthMm = std::sqrt(dot(over, over).toDouble());
				const bool	  widens = std::any_of(narrow.open.begin(), narrow.open.end(), [&](double open) {
					   return wayOn(slit.mouth.from.along, open) < slit.length;
				   });
				if (mouthMm > 0.0 && slit.length >= kLeastWayRound * mouthMm && !widens) {
					slits.push_back(slit);
				}
			}
			std::sort(slits.begin(), slits.end(), [](const Slit& left, const Slit& right) {
				return std::tie(right.length, left.mouth.from.along) < std::tie(left.length, right.mouth.from.along);
			});

			const auto crossesPaint = [&](const Crossing& mouth) {
				const Vec2i64 from = mouth.from.point - ring[0];
				const Vec2i64 to = mouth.to.point - ring[0];
				bool		  crosses = false;
				narrow.edges.each(
					{static_cast<double>(std::min(from.x, to.x)),
					 static_cast<double>(std::min(from.y, to.y)),
					 static_cast<double>(std::max(from.x, to.x)),
					 static_cast<double>(std::max(from.y, to.y))},
					[&](std::size_t edge) {
						const Vec2i64& start = ring[edge];
						const Vec2i64& end = ring[(edge + 1) % count];
						const auto	   splits = [](const Vec2i64& a, const Vec2i64& b, const Vec2i64& one, const Vec2i64& other) {
							const Orientation left = orientation(a, b, one);
							const Orientation right = orientation(a, b, other);
							return left != Orientation::Collinear && right != Orientation::Collinear && left != right;
						};
						crosses = crosses || (edge != mouth.from.edge && edge != mouth.to.edge &&
											  splits(mouth.from.point, mouth.to.point, start, end) &&
											  splits(start, end, mouth.from.point, mouth.to.point));
					}
				);
				return crosses;
			};

			// Longest first, so a slit goes in one from its mouth, and what is left of it overlaps that.
			std::vector<Slit> filled;
			for (const Slit& slit : slits) {
				const bool overlaps = std::any_of(filled.begin(), filled.end(), [&](const Slit& taken) {
					return wayOn(taken.mouth.from.along, slit.mouth.from.along) <= taken.length ||
						   wayOn(slit.mouth.from.along, taken.mouth.from.along) <= slit.length;
				});
				if (!overlaps && !crossesPaint(slit.mouth)) {
					filled.push_back(slit);
				}
			}
			if (filled.empty()) {
				return;
			}
			std::sort(filled.begin(), filled.end(), [](const Slit& left, const Slit& right) {
				return left.mouth.from.along < right.mouth.from.along;
			});

			std::vector<bool> within(count, false);
			for (const Slit& slit : filled) {
				for (std::size_t corner = (slit.mouth.from.edge + 1) % count;; corner = (corner + 1) % count) {
					within[corner] = true;
					if (corner == slit.mouth.to.edge) {
						break;
					}
				}
			}
			Ring	   smooth;
			const auto add = [&smooth](const Vec2i64& point) {
				if (smooth.empty() || smooth.back() != point) {
					smooth.push_back(point);
				}
			};
			auto next = filled.begin();
			for (std::size_t corner = 0; corner < count; ++corner) {
				if (!within[corner]) {
					add(ring[corner]);
				}
				for (; next != filled.end() && next->mouth.from.edge == corner; ++next) {
					add(next->mouth.from.point);
					add(next->mouth.to.point);
				}
			}
			if (smooth.size() > 1 && smooth.front() == smooth.back()) {
				smooth.pop_back();
			}
			// A mouth's ends are whole millimetres, so they can lie a hair off their edges.
			if (isSimple(smooth).pass) {
				ring = std::move(smooth);
			}
		}

	} // namespace

	Ring brushOutline(BrushShape shape, std::int64_t widthMm) {
		if (shape == BrushShape::Square) {
			const std::int64_t half = widthMm / 2;
			return {{-half, -half}, {half, -half}, {half, half}, {-half, half}};
		}
		const auto scaled = [widthMm](std::int64_t direction) {
			return floorDiv(direction * widthMm + kDirectionScale, 2 * kDirectionScale);
		};
		Ring circle;
		circle.reserve(kCircleSides);
		for (const auto& [cosine, sine] : kDirections) {
			circle.emplace_back(scaled(cosine), scaled(sine));
		}
		return circle;
	}

	PaintedArea::PaintedArea(const PaintedAreaArgs& args, const Vec2i64& press)
		: brush(brushOutline(args.shape, args.widthMm)),
		  widthMm(args.widthMm),
		  touchMm(args.touchMm),
		  maxPoints(args.maxPoints),
		  anchor(press),
		  last(press) {
		assert(args.widthMm > 0 && args.touchMm >= 0 && args.maxPoints >= 3);
		const std::int64_t toleranceMm = std::max(kLeastToleranceMm, widthMm / kWidthsPerTolerance);
		outlineToleranceMm = toleranceMm / 2;
		leastPathToleranceMm = toleranceMm - outlineToleranceMm;
		// Keeps the outline from crossing itself: with every gap wider than this, simplifying, which moves each side by no more
		// than half of it, leaves more than touchMm.
		gapMm = 2 * leastPathToleranceMm + touchMm;
		// Two passes side by side can each stray by the path's tolerance, so a gap of twice that may be one the player never left.
		static_assert(2 * kWidthsPerMiss <= kWidthsPerPixel);
		missMm = std::max(gapMm, widthMm / kWidthsPerMiss);
		setPixel(args.pixelMm);
		for (const Vec2i64& corner : brush) {
			painted.outer.push_back(press + corner);
		}
	}

	void PaintedArea::setPixel(std::int64_t pixelMm) {
		pathToleranceMm = std::max(leastPathToleranceMm, std::min(pixelMm, widthMm / kWidthsPerPixel));
	}

	RegionPolygon PaintedArea::paintedTo(const Vec2i64& point) const {
		// The hull of a convex brush in two places is what it covers going straight from one to the other.
		std::vector<Vec2i64> corners;
		corners.reserve(2 * brush.size());
		for (const Vec2i64& corner : brush) {
			corners.push_back(anchor + corner);
			corners.push_back(point + corner);
		}
		std::vector<Ring> rings{painted.outer};
		rings.insert(rings.end(), painted.holes.begin(), painted.holes.end());
		rings.push_back(convexHull(std::move(corners)));

		std::vector<RegionPolygon> pieces = unionOfFills({cutWhereTheyMeet(rings)}, OutlineDetail::Exact);
		// The sweep overlaps what it starts from by the whole brush, so any other piece is a sliver that rounding cut off.
		RegionPolygon joined =
			std::move(*std::max_element(pieces.begin(), pieces.end(), [](const RegionPolygon& left, const RegionPolygon& right) {
				return signedAreaDoubled(left.outer) < signedAreaDoubled(right.outer);
			}));
		std::erase_if(joined.holes, [this](const Ring& hole) { return narrowerThan(hole, gapMm) || isMissThroughout(hole, missMm); });
		joined.outer = withoutStraightCorners(joined.outer);
		for (Ring& hole : joined.holes) {
			hole = withoutStraightCorners(hole);
		}
		return joined;
	}

	void PaintedArea::moveTo(const Vec2i64& point) {
		if (full || point == last) {
			return;
		}
		// Of the segment and not its line, or a stroke that doubles back would lose its far end.
		const bool straight = std::all_of(sinceAnchor.begin(), sinceAnchor.end(), [&](const Vec2i64& passed) {
			return withinDistanceOfSegment(passed, anchor, point, pathToleranceMm);
		});
		if (!straight) {
			RegionPolygon joined = paintedTo(last);
			if (pointCount(joined) > 2 * maxPoints) {
				full = true;
				last = anchor;
				return;
			}
			painted = std::move(joined);
			anchor = last;
			sinceAnchor.clear();
		}
		last = point;
		sinceAnchor.push_back(point);
		sinceAnchor = convexHull(std::move(sinceAnchor));
	}

	PaintedOutline PaintedArea::outline() const {
		RegionPolygon	  shown = last == anchor ? painted : paintedTo(last);
		PaintedOutline	  out{.holes = std::move(shown.holes)};
		fillMisses(shown.outer, missMm);
		std::vector<Ring> pockets = shutGaps(shown.outer, gapMm, NearCorners::OverBareGround, gapMm);
		out.holes.insert(out.holes.end(), std::make_move_iterator(pockets.begin()), std::make_move_iterator(pockets.end()));

		out.ring = shown.outer;
		simplifyRing(out.ring, outlineToleranceMm);
		shutGaps(out.ring, touchMm, NearCorners::All, gapMm);
		if (!isSimple(out.ring).pass) {
			out.ring = std::move(shown.outer);
			shutGaps(out.ring, touchMm, NearCorners::All, gapMm);
		}
		out.tooManyPoints = full || out.ring.size() > maxPoints;
		return out;
	}

} // namespace geometry
