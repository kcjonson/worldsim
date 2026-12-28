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
		  touchMm(args.touchMm),
		  maxPoints(args.maxPoints),
		  anchor(press),
		  last(press) {
		assert(args.widthMm > 0 && args.touchMm >= 0 && args.maxPoints >= kCircleSides / 2);
		const std::int64_t toleranceMm = std::max(kLeastToleranceMm, args.widthMm / kWidthsPerTolerance);
		outlineToleranceMm = toleranceMm / 2;
		pathToleranceMm = std::max(toleranceMm - outlineToleranceMm, std::min(args.pixelMm, args.widthMm / kWidthsPerPixel));
		// Two passes side by side can each stray by the path's tolerance, so a gap under twice that may be one the player
		// never left. It is also what keeps the outline from crossing itself: with every gap wider than this, simplifying, which
		// moves each side by no more than the path's tolerance, leaves more than touchMm.
		gapMm = 2 * pathToleranceMm + touchMm;
		for (const Vec2i64& corner : brush) {
			painted.outer.push_back(press + corner);
		}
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
		std::erase_if(joined.holes, [this](const Ring& hole) { return narrowerThan(hole, gapMm); });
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
