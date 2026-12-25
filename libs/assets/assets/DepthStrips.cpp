#include "assets/DepthStrips.h"

#include "assets/PartsAsset.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <numeric>
#include <utility>

namespace assets {

	namespace {

		constexpr float	 kInfinity = std::numeric_limits<float>::infinity();
		constexpr float	 kNoOverlap = 1.0e-6F;
		constexpr size_t kNoRun = std::numeric_limits<size_t>::max();

		/// How far apart two y values computed at `y` metres from the pivot can be and still be one: a float there
		/// steps by up to its size times epsilon, and an edge's y at an x rounds a few steps. A wall graph reaches
		/// hundreds of metres from its origin, where a step is past any fixed small distance.
		float roundingAt(float y) {
			constexpr float kSteps = 8.0F;
			return kNoOverlap + kSteps * std::numeric_limits<float>::epsilon() * std::abs(y);
		}

		/// A collider edge: southern when its ring lies north of it.
		struct ColliderEdge {
			StripEdge edge;
			bool	  south = false;
		};

		/// An occupant's piece in a band, in the interval holding the middle of the piece, with its y range.
		struct Cell {
			size_t interval = 0;
			size_t occupant = 0; ///< into the occupants given
			float  minY = 0.0F;
			float  maxY = 0.0F;
		};

		/// A strip while the cut is being made: a run of one interval in each of consecutive bands.
		struct Run {
			size_t								  firstBand = 0;
			size_t								  lastBand = 0;
			StripInterval						  lastInterval;
			float								  leastAnchor = 0.0F;
			float								  greatestAnchor = 0.0F;
			float								  greatestBack = -kInfinity;
			float								  minY = kInfinity;
			float								  maxY = -kInfinity;
			std::map<size_t, std::vector<size_t>> bandsByOccupant;
		};

		/// The y range of a convex polygon between two x values.
		std::pair<float, float> yRangeBetween(const std::vector<glm::vec2>& ring, float minX, float maxX) {
			float	   low = kInfinity;
			float	   high = -kInfinity;
			const auto take = [&](float y) {
				low = std::min(low, y);
				high = std::max(high, y);
			};
			for (const glm::vec2& point : ring) {
				if (point.x >= minX && point.x <= maxX) {
					take(point.y);
				}
			}
			for (const float x : {minX, maxX}) {
				const auto [top, bottom] = ySpanAt(ring, x);
				if (top <= bottom) {
					take(top);
					take(bottom);
				}
			}
			return {low, high};
		}

		std::pair<float, float> xRangeOf(const std::vector<glm::vec2>& ring) {
			const auto [lowest, highest] = std::minmax_element(ring.begin(), ring.end(), [](glm::vec2 left, glm::vec2 right) { return left.x < right.x; });
			return {lowest->x, highest->x};
		}

		float doubledAreaOf(const std::vector<glm::vec2>& ring) {
			float doubledArea = 0.0F;
			for (size_t i = 0; i < ring.size(); ++i) {
				doubledArea += ring[i].x * ring[(i + 1) % ring.size()].y - ring[(i + 1) % ring.size()].x * ring[i].y;
			}
			return doubledArea;
		}

		/// The collider's rings as edges, and every ring vertex's x. Each ring is a solid of its own, wound either way;
		/// with `loops` they are the boundary loops of one shape, the shape on the same side of every loop, so a hole
		/// winds against the loop around it and the rings' areas sum to the shape's.
		std::vector<ColliderEdge> colliderEdges(std::span<const std::vector<glm::vec2>> rings, bool loops, std::vector<float>& vertexX) {
			std::vector<ColliderEdge> edges;
			float					  shapeArea = 0.0F;
			for (const std::vector<glm::vec2>& ring : rings) {
				shapeArea += doubledAreaOf(ring);
			}
			for (const std::vector<glm::vec2>& ring : rings) {
				const float doubledArea = loops ? shapeArea : doubledAreaOf(ring);
				for (const glm::vec2& point : ring) {
					vertexX.push_back(point.x);
				}
				for (size_t i = 0; i < ring.size(); ++i) {
					const StripEdge edge{ring[i], ring[(i + 1) % ring.size()]};
					// The ring lies to the left of travel turned by +90 degrees, (-along.y, along.x), times the winding's sign.
					const float along = edge.to.x - edge.from.x;
					edges.push_back({edge, (doubledArea >= 0.0F ? along : -along) < 0.0F});
				}
			}
			return edges;
		}

		bool crosses(const StripEdge& edge, float x) {
			return (edge.from.x - x) * (edge.to.x - x) < 0.0F;
		}

		/// Two edges are one line across a band, to rounding.
		bool coincide(const StripEdge& left, const StripEdge& right, float minX, float maxX) {
			return std::abs(left.yAt(minX) - right.yAt(minX)) <= roundingAt(left.yAt(minX)) &&
				   std::abs(left.yAt(maxX) - right.yAt(maxX)) <= roundingAt(left.yAt(maxX));
		}

		/// The collider's intervals between two x values with no collider vertex between them, north to south.
		std::vector<StripInterval> intervalsBetween(const std::vector<ColliderEdge>& edges, float minX, float maxX) {
			const float										   middle = (minX + maxX) * 0.5F;
			std::vector<std::pair<float, const ColliderEdge*>> crossing;
			for (const ColliderEdge& entry : edges) {
				if (crosses(entry.edge, middle)) {
					crossing.emplace_back(entry.edge.yAt(middle), &entry);
				}
			}
			// By y, then by the edge's place in the collider: equal keys have one order whatever the sort does with them.
			std::sort(crossing.begin(), crossing.end(), [](const auto& left, const auto& right) {
				return left.first != right.first ? left.first < right.first : left.second < right.second;
			});
			std::vector<StripInterval> intervals;
			const StripEdge*		   open = nullptr;
			for (size_t first = 0; first < crossing.size();) {
				// Edges that are one line across the band sort in no order that means anything (their keys tie, or differ
				// by rounding), so they are taken together. A northern and a southern one cancel: the two sides of a spike
				// or a slit of no thickness, or two solids touching, with no interval between them and whatever is open
				// above them still open. What is left over is the line's one side. A group's first edge is in it whatever
				// its numbers are, so every group takes an edge.
				const StripEdge& line = crossing[first].second->edge;
				const StripEdge* north = nullptr;
				const StripEdge* south = nullptr;
				int				 sides = 0;
				do {
					const ColliderEdge& entry = *crossing[first].second;
					if (entry.south) {
						south = south != nullptr ? south : &entry.edge;
						--sides;
					} else {
						north = north != nullptr ? north : &entry.edge;
						++sides;
					}
					++first;
				} while (first < crossing.size() && coincide(line, crossing[first].second->edge, minX, maxX));
				if (sides > 0) {
					open = north;
				} else if (sides < 0 && open != nullptr) {
					intervals.push_back(
						{.north = *open,
						 .south = *south,
						 .anchor = std::max(south->yAt(minX), south->yAt(maxX)),
						 .rise = std::abs(south->yAt(maxX) - south->yAt(minX))}
					);
					open = nullptr;
				}
			}
			return intervals;
		}

		/// The gap between an interval and the next one south of it, at x.
		float gapAt(const StripInterval& north, const StripInterval& south, float x) {
			return south.north.yAt(x) - north.south.yAt(x);
		}

		/// How far in y an outline `halfWidth` either side of an edge reaches across it: the half width over the edge's
		/// cosine. An edge spanning a band always runs some way in x; one so near vertical that its reach passes any
		/// collider (its cosine under kNearVertical) reaches across everything, so a gap beside it is always joined,
		/// which is right: the band it spans is then far narrower than the outline.
		float reachAcross(const StripEdge& edge, float halfWidth) {
			constexpr float kNearVertical = 1.0e-6F;
			const glm::vec2 along = edge.to - edge.from;
			const float		length = std::hypot(along.x, along.y);
			const float		cosine = length > 0.0F ? std::abs(along.x) / length : 0.0F;
			if (halfWidth <= 0.0F) {
				return 0.0F; // no outline joins anything
			}
			return cosine < kNearVertical ? kInfinity : halfWidth / cosine;
		}

		/// Two neighbouring intervals' facing edges are closer than the outline's whole width, measured across the gap,
		/// while their vertical gap is under this: each edge's outline reaches its half width across it, which in y is
		/// the more the steeper the edge. For parallel edges it is a perpendicular distance under twice the half width.
		float joinGap(const StripInterval& north, const StripInterval& south, float halfWidth) {
			return reachAcross(north.south, halfWidth) + reachAcross(south.north, halfWidth);
		}

		/// The narrowest band a wall's side is cut into: a third of a pixel at the finest detail level.
		constexpr float kLeastWallBandMeters = 0.002F;

		/// Bands: boundaries at every collider vertex x and wherever the gap between two intervals reaches their join gap,
		/// each span split evenly into the fewest bands no wider than depthStripWidthMeters across which no southern edge
		/// rises by more than depthStripRiseMeters, or as many as leave each `leastWidth` wide if that is fewer; and each
		/// band's intervals, two neighbours whose gap is under their join gap across the band taken as one with the
		/// southern one's anchor.
		std::vector<StripBand>
		bandsOf(const std::vector<ColliderEdge>& edges, std::vector<float> vertexX, float halfWidth, float leastWidth, const ViewConfig& config) {
			constexpr float kSameX = 1.0e-5F;
			std::sort(vertexX.begin(), vertexX.end());
			vertexX.erase(std::unique(vertexX.begin(), vertexX.end(), [](float left, float right) { return right - left < kSameX; }), vertexX.end());
			std::vector<float> boundaries;
			for (size_t span = 0; span + 1 < vertexX.size(); ++span) {
				const float from = vertexX[span];
				const float to = vertexX[span + 1];
				boundaries.push_back(from);
				const std::vector<StripInterval> intervals = intervalsBetween(edges, from, to);
				std::vector<float>				 cuts;
				for (size_t i = 0; i + 1 < intervals.size(); ++i) {
					const float join = joinGap(intervals[i], intervals[i + 1], halfWidth);
					const float atFrom = gapAt(intervals[i], intervals[i + 1], from) - join;
					const float atTo = gapAt(intervals[i], intervals[i + 1], to) - join;
					// The gap is straight across the span, so it reaches the join gap at one x at most; with no crossing
					// inside the span the whole span is joined or none of it.
					if ((atFrom < 0.0F) != (atTo < 0.0F)) {
						const float x = from + (to - from) * atFrom / (atFrom - atTo);
						if (std::isfinite(x) && x - from > kSameX && to - x > kSameX) {
							cuts.push_back(x);
						}
					}
				}
				std::sort(cuts.begin(), cuts.end());
				boundaries.insert(boundaries.end(), cuts.begin(), cuts.end());
			}
			if (!vertexX.empty()) {
				boundaries.push_back(vertexX.back());
			}
			std::vector<StripBand> bands;
			for (size_t span = 0; span + 1 < boundaries.size(); ++span) {
				const float from = boundaries[span];
				const float to = boundaries[span + 1];
				const float width = to - from;
				const float middle = (from + to) * 0.5F;
				float		steepest = 0.0F;
				for (const ColliderEdge& entry : edges) {
					if (entry.south && crosses(entry.edge, middle)) {
						steepest = std::max(steepest, std::abs((entry.edge.to.y - entry.edge.from.y) / (entry.edge.to.x - entry.edge.from.x)));
					}
				}
				// The slack keeps a span that is a whole number of bands (a 3 m bench, twelve 0.25 m bands) from taking one more.
				constexpr double kSlack = 1.0e-4;
				const double	 byWidth = std::ceil(static_cast<double>(width) / config.depthStripWidthMeters - kSlack);
				const double	 byRise = std::ceil(static_cast<double>(width) * steepest / config.depthStripRiseMeters - kSlack);
				const double	 byLeast = std::floor(static_cast<double>(width) / leastWidth);
				const auto		 count = static_cast<size_t>(std::max({1.0, byWidth, std::min(byRise, byLeast)}));
				for (size_t i = 0; i < count; ++i) {
					StripBand band;
					band.minX = from + width * static_cast<float>(i) / static_cast<float>(count);
					band.maxX = i + 1 == count ? to : from + width * static_cast<float>(i + 1) / static_cast<float>(count);
					band.intervals = intervalsBetween(edges, band.minX, band.maxX);
					// Facing edges closer than the outline's whole width across the gap: their outlines can meet on the screen,
					// and nothing can stand between them, so the two sides are one strip, sorted from the south. Between
					// kept cuts the gap is on one side of the join gap throughout, so the band's middle decides, with no
					// slack, and it agrees with the cuts even where a cut a hair from a span end was dropped.
					const float middleX = (band.minX + band.maxX) * 0.5F;
					for (size_t index = 0; index + 1 < band.intervals.size();) {
						StripInterval&		 north = band.intervals[index];
						const StripInterval& south = band.intervals[index + 1];
						if (gapAt(north, south, middleX) < joinGap(north, south, halfWidth)) {
							north = {.north = north.north, .south = south.south, .anchor = south.anchor, .rise = south.rise};
							band.intervals.erase(band.intervals.begin() + static_cast<std::ptrdiff_t>(index) + 1);
						} else {
							++index;
						}
					}
					bands.push_back(std::move(band));
				}
			}
			return bands;
		}

		/// Each occupant meets a band in one convex piece, which lies in one interval. By band, in the occupants' order.
		std::vector<std::vector<Cell>> cellsOf(std::span<const StripOccupant> occupants, const std::vector<StripBand>& bands, float pad) {
			std::vector<std::vector<Cell>> cells(bands.size());
			for (size_t occupant = 0; occupant < occupants.size(); ++occupant) {
				const std::vector<glm::vec2>& ring = occupants[occupant].ring;
				if (ring.empty()) {
					continue;
				}
				// The outline reaches pad past the footprint's x ends, and each band that reach meets takes the occupant's
				// triangles there in its own strip, drawn in order with whatever covers that band.
				const auto [lowest, highest] = xRangeOf(ring);
				for (size_t band = 0; band < bands.size(); ++band) {
					const float from = band == 0 ? lowest - pad : std::max(bands[band].minX, lowest - pad);
					const float to = band + 1 == bands.size() ? highest + pad : std::min(bands[band].maxX, highest + pad);
					if (to - from <= kNoOverlap || bands[band].intervals.empty()) {
						continue;
					}
					// Past the footprint's end, the interval its edge touches: the one nearest the middle of the footprint's
					// y span at its end x, the northern of two equally near.
					const float x = std::clamp((from + to) * 0.5F, lowest, highest);
					const auto [top, bottom] = ySpanAt(ring, x);
					const float y = (top + bottom) * 0.5F;
					size_t		best = 0;
					float		bestDistance = kInfinity;
					for (size_t index = 0; index < bands[band].intervals.size(); ++index) {
						const StripInterval& interval = bands[band].intervals[index];
						const float			 distance = std::max({interval.north.yAt(x) - y, y - interval.south.yAt(x), 0.0F});
						if (distance < bestDistance) {
							bestDistance = distance;
							best = index;
						}
					}
					// The outline reaches pad past the footprint in any direction, so across a steep edge it reaches further
					// than pad in y: the footprint's y range is taken over the piece widened by pad, then padded.
					const auto [minY, maxY] = yRangeBetween(ring, from - pad, to + pad);
					cells[band].push_back({.interval = best, .occupant = occupant, .minY = minY - occupants[occupant].liftMeters - pad, .maxY = maxY + pad});
				}
			}
			return cells;
		}

		/// Strips, merged left to right: a strip joins the run of the strip beside it in the band to its left when each
		/// is the only strip of its band the other's interval touches, the southern edges of both rise by no more than
		/// depthStripMergeMeters across their bands, and the run's anchors with its own spread by no more than
		/// depthStripMergeMeters. Merging so happens only where the southern edge is near flat, never across a peak.
		/// With `cells` an interval holds a strip when a cell lies in it; with none every interval does. Each band's
		/// intervals are given the run they are in.
		std::vector<Run> runsOf(std::vector<StripBand>& bands, const std::vector<std::vector<Cell>>* cells, const ViewConfig& config) {
			const float merge = config.depthStripMergeMeters;
			// More than a point of the boundary shared: two loops meeting at one vertex, a pinch, do not touch.
			const auto touches = [](const StripInterval& left, const StripInterval& right, float x) {
				const float south = std::min(left.south.yAt(x), right.south.yAt(x));
				const float north = std::max(left.north.yAt(x), right.north.yAt(x));
				return south - north > roundingAt(std::max(std::abs(south), std::abs(north)));
			};
			std::vector<Run>	runs;
			std::vector<size_t> previousRuns; // the runs ending in the band before
			for (size_t band = 0; band < bands.size(); ++band) {
				std::vector<size_t> currentRuns;
				std::vector<size_t> intervalRun(bands[band].intervals.size(), kNoRun);
				const float			boundary = bands[band].minX;
				for (size_t index = 0; index < bands[band].intervals.size(); ++index) {
					if (cells != nullptr &&
						std::none_of((*cells)[band].begin(), (*cells)[band].end(), [&](const Cell& cell) { return cell.interval == index; })) {
						continue;
					}
					const StripInterval& interval = bands[band].intervals[index];
					std::vector<size_t>	 touching;
					for (const size_t run : previousRuns) {
						if (touches(runs[run].lastInterval, interval, boundary)) {
							touching.push_back(run);
						}
					}
					bool joined = false;
					if (touching.size() == 1) {
						Run&	   left = runs[touching.front()];
						const auto alsoTouching = std::count_if(bands[band].intervals.begin(), bands[band].intervals.end(), [&](const StripInterval& other) {
							return touches(left.lastInterval, other, boundary);
						});
						const float spread = std::max(left.greatestAnchor, interval.anchor) - std::min(left.leastAnchor, interval.anchor);
						if (alsoTouching == 1 && interval.rise <= merge && left.lastInterval.rise <= merge && spread <= merge) {
							left.lastBand = band;
							left.lastInterval = interval;
							left.leastAnchor = std::min(left.leastAnchor, interval.anchor);
							left.greatestAnchor = std::max(left.greatestAnchor, interval.anchor);
							intervalRun[index] = touching.front();
							currentRuns.push_back(touching.front());
							joined = true;
						}
					}
					if (!joined) {
						runs.push_back(
							{.firstBand = band, .lastBand = band, .lastInterval = interval, .leastAnchor = interval.anchor, .greatestAnchor = interval.anchor}
						);
						intervalRun[index] = runs.size() - 1;
						currentRuns.push_back(runs.size() - 1);
					}
					Run& mine = runs[intervalRun[index]];
					mine.greatestBack = std::max({mine.greatestBack, interval.north.yAt(bands[band].minX), interval.north.yAt(bands[band].maxX)});
				}
				if (cells != nullptr) {
					for (const Cell& cell : (*cells)[band]) {
						Run& run = runs[intervalRun[cell.interval]];
						run.minY = std::min(run.minY, cell.minY);
						run.maxY = std::max(run.maxY, cell.maxY);
						run.bandsByOccupant[cell.occupant].push_back(band);
					}
				} else {
					for (size_t index = 0; index < bands[band].intervals.size(); ++index) {
						const StripInterval& interval = bands[band].intervals[index];
						Run&				 run = runs[intervalRun[index]];
						run.minY = std::min({run.minY, interval.north.yAt(bands[band].minX), interval.north.yAt(bands[band].maxX)});
						run.maxY = std::max(run.maxY, interval.anchor);
					}
				}
				for (size_t index = 0; index < bands[band].intervals.size(); ++index) {
					bands[band].intervals[index].strip = intervalRun[index] == kNoRun ? kNoStrip : static_cast<uint32_t>(intervalRun[index]);
				}
				previousRuns = std::move(currentRuns);
			}
			return runs;
		}

		/// Each run as a strip. An occupant's consecutive bands in it are one piece, cut at the band edges; the first and
		/// last band take everything beyond the collider.
		std::vector<DepthStrip> stripsOf(
			const std::vector<Run>& runs, const std::vector<StripBand>& bands, std::span<const StripOccupant> occupants, float pad
		) {
			std::vector<DepthStrip> strips;
			for (const Run& run : runs) {
				DepthStrip strip;
				strip.anchorLocalY = run.greatestAnchor;
				strip.backLocalY = run.greatestBack;
				strip.minX = bands[run.firstBand].minX - (run.firstBand == 0 ? pad : 0.0F);
				strip.maxX = bands[run.lastBand].maxX + (run.lastBand + 1 == bands.size() ? pad : 0.0F);
				strip.minY = run.minY;
				strip.maxY = run.maxY;
				strip.bandMinX = run.firstBand == 0 ? -kInfinity : bands[run.firstBand].minX;
				strip.bandMaxX = run.lastBand + 1 == bands.size() ? kInfinity : bands[run.lastBand].maxX;
				for (const auto& [occupant, runBands] : run.bandsByOccupant) {
					for (size_t i = 0; i < runBands.size();) {
						size_t last = i;
						while (last + 1 < runBands.size() && runBands[last + 1] == runBands[last] + 1) {
							++last;
						}
						const size_t	   from = runBands[i];
						const size_t	   to = runBands[last];
						StripOccupantPiece piece{
							.occupant = occupants[occupant].id,
							.minX = from == 0 ? -kInfinity : bands[from].minX,
							.maxX = to + 1 == bands.size() ? kInfinity : bands[to].maxX
						};
						// A band with no collider in it (a gap between two bodies) holds no strip, so the outline reaching
						// into it stays with this piece: nothing but outlines reaching from either side is drawn there. Only
						// the body on that side of the gap takes it; an outline that crossed a narrow gap is cut at its edge.
						const auto [extentMin, extentMax] = xRangeOf(occupants[occupant].ring);
						if (from > 0 && bands[from - 1].intervals.empty() && extentMin >= bands[from - 1].minX) {
							piece.minX = std::max(bands[from - 1].minX, extentMin - pad);
							strip.minX = std::min(strip.minX, piece.minX);
						}
						if (to + 1 < bands.size() && bands[to + 1].intervals.empty() && extentMax <= bands[to + 1].maxX) {
							piece.maxX = std::min(bands[to + 1].maxX, extentMax + pad);
							strip.maxX = std::max(strip.maxX, piece.maxX);
						}
						strip.pieces.push_back(piece);
						i = last + 1;
					}
				}
				strips.push_back(std::move(strip));
			}
			return strips;
		}

		bool everyPointFinite(const std::vector<glm::vec2>& ring) {
			return std::all_of(ring.begin(), ring.end(), [](glm::vec2 point) { return std::isfinite(point.x) && std::isfinite(point.y); });
		}

		/// `outlineReachMeters` is how far an occupant's outline reaches past its ring; a collider with no occupants has none.
		StripCut cut(
			std::span<const std::vector<glm::vec2>> colliderRings, const std::span<const StripOccupant>* occupants, float outlineReachMeters,
			const ViewConfig& config
		) {
			StripCut out;
			// A coordinate that is not finite has no band to be in and no order among the edges, so there is no cut.
			if (!std::all_of(colliderRings.begin(), colliderRings.end(), everyPointFinite) ||
				(occupants != nullptr && !std::all_of(occupants->begin(), occupants->end(), [](const StripOccupant& occupant) { return everyPointFinite(occupant.ring); }))) {
				return out;
			}
			std::vector<float> vertexX;
			const std::vector<ColliderEdge> edges = colliderEdges(colliderRings, occupants == nullptr, vertexX);
			if (edges.empty()) {
				return out;
			}
			// A solid with no occupants is a wall's footprint, and the two sides of a gap in one stand at heights of
			// their own: joined into one strip, the taller side behind would paint over the lower one in front. So only
			// a placed item's sides join across a gap narrower than its outline.
			// A long side a hair off north to south rises by metres in each millimetre. Only walls are long enough for its
			// cuts to be too narrow to see, and for their number to fill a chunk.
			out.bands = bandsOf(edges, std::move(vertexX), outlineReachMeters, occupants == nullptr ? kLeastWallBandMeters : 0.0F, config);
			std::vector<DepthStrip> strips;
			if (occupants != nullptr) {
				const std::vector<std::vector<Cell>> cells = cellsOf(*occupants, out.bands, outlineReachMeters);
				strips = stripsOf(runsOf(out.bands, &cells, config), out.bands, *occupants, outlineReachMeters);
			} else {
				strips = stripsOf(runsOf(out.bands, nullptr, config), out.bands, {}, outlineReachMeters);
			}

			// Ascending anchor, ties left to right; the intervals follow their strips.
			std::vector<uint32_t> order(strips.size());
			std::iota(order.begin(), order.end(), 0U);
			std::stable_sort(order.begin(), order.end(), [&](uint32_t left, uint32_t right) {
				return strips[left].anchorLocalY != strips[right].anchorLocalY ? strips[left].anchorLocalY < strips[right].anchorLocalY
																				: strips[left].minX < strips[right].minX;
			});
			std::vector<uint32_t> placeOf(strips.size());
			out.strips.reserve(strips.size());
			for (uint32_t place = 0; place < order.size(); ++place) {
				placeOf[order[place]] = place;
				out.strips.push_back(std::move(strips[order[place]]));
			}
			for (StripBand& band : out.bands) {
				for (StripInterval& interval : band.intervals) {
					if (interval.strip != kNoStrip) {
						interval.strip = placeOf[interval.strip];
					}
				}
			}
			return out;
		}

	} // namespace

	StripCut cutDepthStrips(std::span<const std::vector<glm::vec2>> colliderRings, const ViewConfig& config) {
		return cut(colliderRings, nullptr, 0.0F, config);
	}

	StripCut cutDepthStrips(
		std::span<const std::vector<glm::vec2>> colliderRings, std::span<const StripOccupant> occupants, float outlineReachMeters,
		const ViewConfig& config
	) {
		return cut(colliderRings, &occupants, outlineReachMeters, config);
	}

} // namespace assets
