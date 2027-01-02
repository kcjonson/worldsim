// Built floors that touch become one floor, and the walls on them one graph (ConstructionWorld::mergeTouching). The walls
// that meet across the old line are the ones SeamClosure.h closes there while the floors are two: each closure is made
// real, by walls that share a corner, and with the floors one there is no seam left to close.

#include "ConstructionValidator.h"
#include "ConstructionWorld.h"

#include "FloorShape.h"
#include "MergeCheck.h"
#include "OpeningGeometry.h"
#include "SeamClosure.h"
#include "SnapGuidesDetail.h"
#include "StructureFrame.h"
#include "WallJoin.h"

#include <boolean/RingBoolean.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>
#include <set>
#include <tuple>
#include <utility>

namespace construction {

	namespace {

		using geometry::Vec2d;
		using geometry::Vec2i64;

		Vec2d asDouble(const Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		double dotOf(const Vec2d& first, const Vec2d& second) {
			return first.x * second.x + first.y * second.y;
		}

		double crossOf(const Vec2d& first, const Vec2d& second) {
			return first.x * second.y - first.y * second.x;
		}

		double distanceBetween(const Vec2i64& from, const Vec2i64& to) {
			const Vec2d run = world::differenceMillimeters(from, to);
			return std::hypot(run.x, run.y);
		}

		// The infinite line through a wall, for measuring along it in millimetres.
		struct Line {
			Vec2i64 origin;
			Vec2d	way{1.0, 0.0};

			Line(const Vec2i64& from, const Vec2i64& to)
				: origin(from) {
				const Vec2d	 run = world::differenceMillimeters(from, to);
				const double length = std::hypot(run.x, run.y);
				way = {run.x / length, run.y / length};
			}

			[[nodiscard]] double  along(const Vec2i64& point) const { return dotOf(world::differenceMillimeters(origin, point), way); }
			[[nodiscard]] double  off(const Vec2i64& point) const { return std::abs(crossOf(way, world::differenceMillimeters(origin, point))); }
			[[nodiscard]] Vec2i64 at(double distance) const { return world::rounded(origin, {way.x * distance, way.y * distance}); }

			// Where the line through `from` and `to` crosses this one, measured along this one; nullopt when the two
			// are parallel but for the millimetres their ends were rounded to.
			[[nodiscard]] std::optional<double> crossing(const Vec2i64& from, const Vec2i64& to) const { return crossing(Line(from, to)); }
			[[nodiscard]] std::optional<double> crossing(const Line& other) const {
				constexpr double kLeastSine = 0.001;
				const double	 sine = crossOf(way, other.way);
				if (std::abs(sine) < kLeastSine) {
					return std::nullopt;
				}
				return crossOf(world::differenceMillimeters(origin, other.origin), other.way) / sine;
			}
		};

		// How far apart two walls' joins on a third must be to leave some of it between them: more than two flush walls either
		// side of a line are.
		double joinRoom(std::int64_t half, std::int64_t otherHalf) {
			return static_cast<double>(half + otherHalf + 2 * snap_guides::kFlushInsetSafetyMm + kSeamSlackMm);
		}

		// How far off the rectangle's own directions an edge can run and still be taken by its side. Floors kilometres apart
		// face up to about a degree apart at the last latitude built on; further turned, a side drawn square is meant so.
		constexpr double kMostTurnTakenDegrees = 3.0;

		// How near two built floors count as touching. Those drawn at the touch tolerance are a little further apart once a merge
		// has rounded the corners of one, and nothing else is placed so near.
		constexpr std::int64_t kBuiltTouchMm = kFoundationTouchToleranceMm + kRoundingMm;

		bool touchOnceBuilt(const geometry::RegionRings& floor, const geometry::RegionRings& other) {
			return geometry::regionsTouch(floor, other, kFoundationTouchToleranceMm) || geometry::regionsTouch(floor, other, kBuiltTouchMm);
		}

		// The furthest a wall's end is taken off its line to join another. Less than the centre lines of two thicknesses differ
		// by when both lie flush with one edge (25 mm at least), so that such walls stay flush and a short wall joins them.
		constexpr double kMostOffLineMm = 20.0;

		// Every step of a whole millimetre or two each way, the shortest first: how far a point is put aside for what the
		// rounding of a move or a merge did to it.
		const std::vector<Vec2i64>& smallSteps() {
			static const std::vector<Vec2i64> steps = [] {
				std::vector<Vec2i64> every;
				for (std::int64_t x = -kRoundingMm; x <= kRoundingMm; ++x) {
					for (std::int64_t y = -kRoundingMm; y <= kRoundingMm; ++y) {
						every.push_back({x, y});
					}
				}
				std::ranges::stable_sort(every, {}, [](const Vec2i64& step) { return step.x * step.x + step.y * step.y; });
				return every;
			}();
			return steps;
		}

		// `point`, or the place nearest it within a small step, where `holds`.
		template <typename Holds>
		std::optional<Vec2i64> besideWhere(const Vec2i64& point, const Holds& holds) {
			for (const Vec2i64& step : smallSteps()) {
				if (holds(point + step)) {
					return point + step;
				}
			}
			return std::nullopt;
		}

		// Two outlines that touch, given each other's corners along the line they share: a corner of one within the touch
		// tolerance of one of the other is put on it, and one that near an edge of the other becomes a corner of the other
		// too, moved out to that edge if it was inside: a wall flush with the edge needs all the ground there is.
		// Two structures' floors were rounded in different numbers, so the line they share is one to a millimetre or two.
		// They come back in an order of their own, so that the answer is the same whichever is named first, and which corner
		// goes to which edge is settled before any moves, or one put on an edge could take that edge out of another's reach.
		std::pair<geometry::RegionPolygon, geometry::RegionPolygon>
		welded(const geometry::RegionRings& floor, const geometry::RegionRings& added) {
			using Rings = std::vector<geometry::Ring>; // the outer first
			Rings	   one(floor.begin(), floor.end());
			Rings	   other(added.begin(), added.end());
			const auto sorted = [](const Rings& rings) {
				std::vector<Vec2i64> corners;
				for (const geometry::Ring& ring : rings) {
					corners.insert(corners.end(), ring.begin(), ring.end());
				}
				std::ranges::sort(corners);
				return corners;
			};
			if (sorted(other) < sorted(one)) {
				std::swap(one, other);
			}
			const auto near = [](const Vec2i64& first, const Vec2i64& second) {
				return geometry::dot(first - second, first - second) <=
					   geometry::Int128::product(kBuiltTouchMm, kBuiltTouchMm);
			};
			// The first corner of `rings` that near `point`.
			const auto cornerBy = [&near](const Rings& rings, const Vec2i64& point) -> const Vec2i64* {
				for (const geometry::Ring& ring : rings) {
					if (const auto on = std::ranges::find_if(ring, [&](const Vec2i64& corner) { return near(point, corner); }); on != ring.end()) {
						return &*on;
					}
				}
				return nullptr;
			};
			struct Rest {
				std::size_t ring = 0;
				std::size_t corner = 0;
				std::size_t edgeRing = 0; // of the other outline
				std::size_t edge = 0;
			};
			const auto restsOn = [&cornerBy](const Rings& points, const Rings& edges) {
				std::vector<Rest> rests;
				for (std::size_t ring = 0; ring < points.size(); ++ring) {
					for (std::size_t corner = 0; corner < points[ring].size(); ++corner) {
						const Vec2i64& point = points[ring][corner];
						if (cornerBy(edges, point) != nullptr) {
							continue;
						}
						std::optional<Rest> nearest;
						double				least = std::numeric_limits<double>::max();
						for (std::size_t edgeRing = 0; edgeRing < edges.size(); ++edgeRing) {
							const geometry::Ring& along = edges[edgeRing];
							for (std::size_t edge = 0; edge < along.size(); ++edge) {
								const Vec2i64& start = along[edge];
								const Vec2i64& end = along[(edge + 1) % along.size()];
								if (!geometry::withinDistanceOfSegment(point, start, end, kBuiltTouchMm)) {
									continue;
								}
								if (const double off = Line(start, end).off(point); off < least) {
									least = off;
									nearest = Rest{ring, corner, edgeRing, edge};
								}
							}
						}
						if (nearest) {
							rests.push_back(*nearest);
						}
					}
				}
				return rests;
			};
			const std::vector<Rest> oneOnOther = restsOn(one, other);
			const std::vector<Rest> otherOnOne = restsOn(other, one);
			for (geometry::Ring& ring : one) {
				for (Vec2i64& corner : ring) {
					if (const Vec2i64* on = cornerBy(other, corner)) {
						corner = *on;
					}
				}
			}

			const auto moveOut = [](Rings& points, const Rings& edges, const std::vector<Rest>& rests) {
				const geometry::RegionRings ground(edges.front(), std::span(edges).subspan(1));
				const auto					outside = [&ground](const Vec2i64& place) {
					 return geometry::pointInRegion(place, ground) != geometry::PointInPolygon::Inside;
				};
				for (const Rest& rest : rests) {
					if (Vec2i64& point = points[rest.ring][rest.corner]; !outside(point)) {
						const geometry::Ring& along = edges[rest.edgeRing];
						const Line			  line(along[rest.edge], along[(rest.edge + 1) % along.size()]);
						point = besideWhere(line.at(line.along(point)), outside).value_or(point);
					}
				}
			};
			moveOut(one, other, oneOnOther);
			moveOut(other, one, otherOnOne);

			const auto withCorners = [](const Rings& edges, const Rings& points, const std::vector<Rest>& rests) {
				geometry::RegionPolygon result;
				for (std::size_t edgeRing = 0; edgeRing < edges.size(); ++edgeRing) {
					const geometry::Ring& along = edges[edgeRing];
					geometry::Ring		  ring;
					for (std::size_t edge = 0; edge < along.size(); ++edge) {
						const Vec2i64&		 start = along[edge];
						const Vec2i64&		 end = along[(edge + 1) % along.size()];
						std::vector<Vec2i64> onEdge;
						for (const Rest& rest : rests) {
							if (rest.edgeRing == edgeRing && rest.edge == edge) {
								onEdge.push_back(points[rest.ring][rest.corner]);
							}
						}
						std::ranges::sort(onEdge, [&](const Vec2i64& first, const Vec2i64& second) {
							return geometry::dot(first - start, end - start) < geometry::dot(second - start, end - start);
						});
						ring.push_back(start);
						ring.insert(ring.end(), onEdge.begin(), onEdge.end());
					}
					// Two corners put on one, or a corner moved out to where another is.
					ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
					while (ring.size() > 1 && ring.front() == ring.back()) {
						ring.pop_back();
					}
					if (edgeRing == 0) {
						result.outer = std::move(ring);
					} else if (ring.size() >= 3) {
						result.holes.push_back(std::move(ring));
					}
				}
				return result;
			};
			return {withCorners(one, other, otherOnOne), withCorners(other, one, oneOnOther)};
		}

		// withoutStraightCorners' work on `target`, one ring of `region`.
		template <typename Holds>
		void straightenRing(
			geometry::Ring&										target,
			const geometry::RegionPolygon&						region,
			const std::vector<const geometry::RegionPolygon*>& touched,
			const Holds&										holds
		) {
			const geometry::Ring	 ring = target;
			const std::size_t		 count = ring.size();
			std::vector<std::size_t> kept(count);
			std::iota(kept.begin(), kept.end(), std::size_t{0});
			for (std::size_t corner = 0; corner < kept.size() && kept.size() > 3;) {
				const std::size_t before = kept[(corner + kept.size() - 1) % kept.size()];
				const std::size_t after = kept[(corner + 1) % kept.size()];
				bool			  straight = true;
				bool			  outward = false;
				// Every corner taken out along this run so far, so that they don't add up.
				for (std::size_t between = (before + 1) % count; straight && between != after; between = (between + 1) % count) {
					outward = outward || geometry::orientation(ring[before], ring[between], ring[after]) == geometry::Orientation::CounterClockwise;
					straight = geometry::withinDistanceOfSegment(ring[between], ring[before], ring[after], kRoundingMm);
				}
				if (!straight) {
					++corner;
					continue;
				}
				const Vec2i64 taken = target[corner];
				target.erase(target.begin() + static_cast<std::ptrdiff_t>(corner));
				const bool touches = std::ranges::all_of(touched, [&region](const geometry::RegionPolygon* other) {
					return geometry::regionsTouch(region, *other, kFoundationTouchToleranceMm);
				});
				if (touches && (!outward || holds(region))) {
					kept.erase(kept.begin() + static_cast<std::ptrdiff_t>(corner));
				} else {
					target.insert(target.begin() + static_cast<std::ptrdiff_t>(corner), taken);
					++corner;
				}
			}
		}

		// `region` without the corners two floors had at the ends of the line they shared, where the outline
		// now runs straight on but for the rounding of their corners. One goes only if the outline without it still touches each
		// of `beside` it did, which may lean on it at the whole touch tolerance, and one that stands out from the straight only
		// if it still `holds` what is on the floor: a wall flush there has kFlushInsetSafetyMm to spare at most.
		template <typename Holds>
		geometry::RegionPolygon
		withoutStraightCorners(geometry::RegionPolygon region, const std::vector<geometry::RegionPolygon>& beside, const Holds& holds) {
			std::vector<const geometry::RegionPolygon*> touched;
			for (const geometry::RegionPolygon& other : beside) {
				if (geometry::regionsTouch(region, other, kFoundationTouchToleranceMm)) {
					touched.push_back(&other);
				}
			}
			straightenRing(region.outer, region, touched, holds);
			for (geometry::Ring& hole : region.holes) {
				straightenRing(hole, region, touched, holds);
			}
			return region;
		}

		// The corners of `floor` a union took out for standing under a millimetre out from the straight, which would add up
		// over one merge after another.
		void putBackCorners(geometry::RegionPolygon& outline, const geometry::RegionPolygon& floor) {
			// True once the corner's place is settled, on the ring or in it.
			const auto settledOn = [](geometry::Ring& ring, const Vec2i64& corner) {
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					const Vec2i64& start = ring[edge];
					const Vec2i64& end = ring[(edge + 1) % ring.size()];
					if (corner == start || corner == end) {
						return true;
					}
					if (geometry::withinDistanceOfSegment(corner, start, end, geometry::kBooleanSimplifyEpsMm) &&
						geometry::orientation(start, corner, end) == geometry::Orientation::CounterClockwise) {
						ring.insert(ring.begin() + static_cast<std::ptrdiff_t>(edge) + 1, corner);
						return true;
					}
				}
				return false;
			};
			for (const geometry::Ring& ring : geometry::RegionRings(floor)) {
				for (const Vec2i64& corner : ring) {
					if (!settledOn(outline.outer, corner)) {
						static_cast<void>(std::ranges::any_of(outline.holes, [&](geometry::Ring& hole) { return settledOn(hole, corner); }));
					}
				}
			}
		}

		// The one outline of two that touch, with every corner either had on it.
		geometry::BooleanResult unionOfWelded(const geometry::RegionRings& floor, const geometry::RegionRings& added) {
			const auto welds = welded(floor, added);
			const auto& [first, second] = welds;
			geometry::BooleanResult merged = geometry::unionRegions(first, second);
			if (merged.ok()) {
				// Ground the two close round has a corner well off one of them. A hole without one is the gap their
				// rounding left in the line they share.
				std::erase_if(merged.region.holes, [&welds](const geometry::Ring& hole) {
					return std::ranges::all_of(hole, [&welds](const Vec2i64& corner) {
						return geometry::vertexTouchesRegion(corner, welds.first, kBuiltTouchMm) &&
							   geometry::vertexTouchesRegion(corner, welds.second, kBuiltTouchMm);
					});
				});
				putBackCorners(merged.region, first);
				putBackCorners(merged.region, second);
			}
			return merged;
		}

		// How a rectangle is turned to face as a neighbour does: about `pivot`, until its first side runs along `way`.
		struct RectangleTurn {
			Vec2i64 pivot;
			Vec2d	way;
		};

		// The turn that lays the side of `ring` drawn along the longest stretch of a neighbour's edge in that edge's line, holes'
		// edges too (`neighbours` is every ring of each): none
		// where a side already lies along one. Without `turns`, only one that closes a gap of at most kFloorGapClosedMm.
		RectangleTurn turnBeside(const geometry::Ring& ring, const std::vector<geometry::Ring>& neighbours, bool turns) {
			const RectangleTurn asDrawn{ring[0], Line(ring[0], ring[1]).way};
			const double		leastCosine = std::cos(kMostTurnTakenDegrees * std::numbers::pi / 180.0);
			RectangleTurn		best = asDrawn;
			double				longest = static_cast<double>(kFloorGapClosedMm);
			for (const geometry::Ring& other : neighbours) {
				for (std::size_t index = 0; index < other.size(); ++index) {
					const Vec2i64& start = other[index];
					const Vec2i64& end = other[(index + 1) % other.size()];
					const Line	   edge(start, end);
					for (std::size_t side = 0; side < ring.size(); ++side) {
						const Vec2i64& from = ring[side];
						const Vec2i64& to = ring[(side + 1) % ring.size()];
						const Vec2d	   way = Line(from, to).way;
						// Every ring keeps its floor on its left, so floors either side of a line run along it opposite ways.
						const double cosine = -dotOf(way, edge.way);
						const double off = std::max(edge.off(from), edge.off(to));
						const auto [low, high] = std::minmax({edge.along(from), edge.along(to)});
						const double beside = std::min(high, distanceBetween(start, end)) - std::max(low, 0.0);
						if (cosine < leastCosine || beside <= static_cast<double>(kFloorGapClosedMm)) {
							continue;
						}
						if (off <= static_cast<double>(kFoundationTouchToleranceMm)) {
							return asDrawn;
						}
						const Vec2i64& pivot = edge.off(from) <= edge.off(to) ? from : to;
						if (beside <= longest || (off > static_cast<double>(kFloorGapClosedMm) && !turns) ||
							!geometry::withinDistanceOfSegment(pivot, start, end, kFloorGapClosedMm)) {
							continue;
						}
						longest = beside;
						const double sine = -crossOf(way, edge.way);
						best = {pivot, {asDrawn.way.x * cosine - asDrawn.way.y * sine, asDrawn.way.x * sine + asDrawn.way.y * cosine}};
					}
				}
			}
			return best;
		}

		// `ring` so turned, each side then slid to meet a neighbour's corner or edge at most kFloorGapClosedMm from it, or
		// from where one of its corners was drawn: turned about the corner by one neighbour, the far side leaves the other the
		// pointer had it on. A side near more than one takes the nearest, so one that already meets a neighbour stays.
		geometry::Ring slidOnto(const geometry::Ring& ring, const RectangleTurn& turn, const std::vector<geometry::Ring>& neighbours) {
			constexpr auto kReach = static_cast<double>(kFloorGapClosedMm);
			const Vec2d	   drawnWay = Line(ring[0], ring[1]).way;
			const auto	   across = [](const Vec2d& way) { return Vec2d{-way.y, way.x}; };
			const auto	   read = [&](const Vec2i64& point, const Vec2d& way) {
				const Vec2d offset = world::differenceMillimeters(turn.pivot, point);
				return Vec2d{dotOf(offset, way), dotOf(offset, across(way))};
			};
			// The sides in the rectangle's own directions, from the pivot.
			const Vec2d low = read(ring[0], drawnWay);
			const Vec2d high = read(ring[2], drawnWay);
			if (std::min(high.x - low.x, high.y - low.y) <= 2.0 * kReach) {
				return ring;
			}
			struct Side {
				double				  at;
				std::array<double, 2> drawn; // where its corners were drawn
				std::optional<double> met;
				double				  off = kReach;
				void				  meet(double place) {
					 const double by = std::min({std::abs(place - at), std::abs(place - drawn[0]), std::abs(place - drawn[1])});
					 if (by < off || (by == off && !met)) {
						 met = place;
						 off = by;
					 }
				}
				[[nodiscard]] double placed() const { return met.value_or(at); }
			};
			std::array<Vec2d, 4> drawn;
			std::ranges::transform(ring, drawn.begin(), [&](const Vec2i64& corner) { return read(corner, turn.way); });
			Side west{low.x, {drawn[0].x, drawn[3].x}, {}};
			Side east{high.x, {drawn[1].x, drawn[2].x}, {}};
			Side south{low.y, {drawn[0].y, drawn[1].y}, {}};
			Side north{high.y, {drawn[2].y, drawn[3].y}, {}};
			for (const geometry::Ring& other : neighbours) {
				std::vector<Vec2d> points;
				for (const Vec2i64& point : other) {
					points.push_back(read(point, turn.way));
				}
				for (const Vec2d& point : points) {
					const bool level = point.y >= low.y - kReach && point.y <= high.y + kReach;
					const bool within = point.x >= low.x - kReach && point.x <= high.x + kReach;
					for (Side* const side : {&west, &east}) {
						if (level) {
							side->meet(point.x);
						}
					}
					for (Side* const side : {&south, &north}) {
						if (within) {
							side->meet(point.y);
						}
					}
				}
				for (std::size_t index = 0; index < points.size(); ++index) {
					const Vec2d& start = points[index];
					const Vec2d& end = points[(index + 1) % points.size()];
					const bool	 alongX = std::abs(end.x - start.x) > std::abs(end.y - start.y);
					for (Side* const one : {&west, &east}) {
						for (Side* const two : {&south, &north}) {
							// Where the edge passes this corner, on the side of the rectangle that runs along it.
							const double share = alongX ? (one->at - start.x) / (end.x - start.x) : (two->at - start.y) / (end.y - start.y);
							if (share < 0.0 || share > 1.0) {
								continue;
							}
							if (alongX) {
								two->meet(start.y + share * (end.y - start.y));
							} else {
								one->meet(start.x + share * (end.x - start.x));
							}
						}
					}
				}
			}
			geometry::Ring placed;
			for (const auto& [x, y] : {std::pair{&west, &south}, std::pair{&east, &south}, std::pair{&east, &north}, std::pair{&west, &north}}) {
				const Vec2d up = across(turn.way);
				placed.push_back(world::rounded(
					turn.pivot, {turn.way.x * x->placed() + up.x * y->placed(), turn.way.y * x->placed() + up.y * y->placed()}
				));
			}
			return placed;
		}

		// `ring`, a rectangle, with each side that a neighbour's edge leaves by no more than kFloorGapClosedMm laid in that
		// edge's line: between two that face a hair apart, no rectangle meets both.
		geometry::Ring laidAlong(const geometry::Ring& ring, const std::vector<geometry::Ring>& neighbours) {
			constexpr auto kReach = static_cast<double>(kFloorGapClosedMm);
			constexpr auto kTouch = static_cast<double>(kFoundationTouchToleranceMm);
			std::vector<Line> sides;
			bool			  laid = false;
			for (std::size_t index = 0; index < ring.size(); ++index) {
				const Vec2i64& from = ring[index];
				const Vec2i64& to = ring[(index + 1) % ring.size()];
				const Line	   side(from, to);
				const double   length = distanceBetween(from, to);
				Line		   along = side;
				double		   longest = kReach;
				for (const geometry::Ring& other : neighbours) {
					for (std::size_t edge = 0; edge < other.size(); ++edge) {
						const Vec2i64& start = other[edge];
						const Vec2i64& end = other[(edge + 1) % other.size()];
						const auto [low, high] = std::minmax(side.along(start), side.along(end));
						const double beside = std::min(high, length) - std::max(low, 0.0);
						const Line	 line(end, start);
						const double off = std::max(line.off(from), line.off(to));
						if (dotOf(line.way, side.way) > 0.0 && beside > longest && off <= kReach) {
							longest = beside;
							along = off > kTouch ? line : side;
						}
					}
				}
				laid = laid || !(along.origin == side.origin);
				sides.push_back(along);
			}
			if (!laid) {
				return ring;
			}
			geometry::Ring placed;
			for (std::size_t index = 0; index < sides.size(); ++index) {
				const Line& before = sides[(index + sides.size() - 1) % sides.size()];
				placed.push_back(before.at(*before.crossing(sides[index])));
			}
			return placed;
		}

	} // namespace

	bool sharesGround(const geometry::RegionRings& floor, const geometry::RegionRings& other) {
		if (!geometry::ringsInteriorOverlap(floor, other)) {
			return false;
		}
		const auto [first, second] = welded(floor, other);
		return geometry::ringsInteriorOverlap(first, second);
	}

	geometry::BooleanResult ConstructionWorld::unionOfTouching(
		const geometry::RegionRings& floor, const geometry::RegionRings& added, const std::vector<geometry::RegionPolygon>& beside
	) {
		geometry::BooleanResult merged = unionOfWelded(floor, added);
		if (merged.ok()) {
			merged.region = withoutStraightCorners(std::move(merged.region), beside, [](const geometry::RegionRings&) { return true; });
		}
		return merged;
	}

	// The joining of the walls of two floors about to be one. Works on the store's own graph, in one structure's numbers.
	class ConstructionWorld::WallJoiner {
	  public:
		WallJoiner(ConstructionWorld& world, const SiteStates& sites, Merged& changes, ReplacedWalls& replaced, std::set<SegmentId>& joining, geometry::RegionPolygon outline)
			: outline(std::move(outline)),
			  world(world),
			  sites(sites),
			  changes(changes),
			  replaced(replaced),
			  joining(joining) {}

		// Makes every closure between a wall on `into` and one on `from` real, each between two walls as they stand now once.
		void join(FoundationId into, FoundationId from) {
			const StructureId structure = world.find(into)->structure;
			// By the walls and ends there are now, all that a join puts in being one: each has a new id, and so would never be
			// done with.
			const VertexId	firstNewEnd = world.nextVertexId_;
			const SegmentId firstNewWall = world.nextSegmentId_;
			std::set<std::tuple<SegmentId, SegmentId, VertexId>> done;
			const auto keyOf = [this, firstNewEnd, firstNewWall](const SeamClosure& closure) {
				const auto wallOf = [this, firstNewWall](SegmentId id) {
					const SegmentId before = wallBefore(id);
					return before < firstNewWall ? before : kInvalidSegment;
				};
				return std::tuple(wallOf(closure.wall), wallOf(closure.partner), closure.end < firstNewEnd ? closure.end : kInvalidVertex);
			};
			const auto between = [this, into, from](const SeamClosure& closure) {
				const WallSegment* wall = world.getSegment(closure.wall);
				const WallSegment* partner = world.getSegment(closure.partner);
				return wall != nullptr && partner != nullptr && wall->hostFoundation != partner->hostFoundation &&
					   (wall->hostFoundation == into || wall->hostFoundation == from) &&
					   (partner->hostFoundation == into || partner->hostFoundation == from);
			};
			// Walls side by side first, so that no end is joined to a wall about to go, and all that are so now: joining one
			// pair turns the walls that meet it, by enough that another pair would no longer be seen to be.
			for (const SeamClosure& closure : seamClosures(world, *world.structureOfFoundation(into), SeamWalls::Every)) {
				if (closure.shape == SeamClosureShape::BackToBack && between(closure)) {
					done.insert(keyOf(closure));
					makeOneOf(closure.wall, closure.partner, into);
					world.piecesChanged();
				}
			}
			while (true) {
				const std::vector<SeamClosure> closures = seamClosures(world, *world.structureOfFoundation(into), SeamWalls::Every);
				const SeamClosure*			   next = nullptr;
				for (const SeamClosure& closure : closures) {
					if (!between(closure) || done.contains(keyOf(closure))) {
						continue;
					}
					if (next == nullptr || (closure.shape == SeamClosureShape::BackToBack && next->shape != SeamClosureShape::BackToBack)) {
						next = &closure;
					}
				}
				if (next == nullptr) {
					return;
				}
				done.insert(keyOf(*next));
				switch (next->shape) {
					case SeamClosureShape::BackToBack:
						makeOneOf(next->wall, next->partner, into);
						break;
					case SeamClosureShape::EndToWallSide:
						runOnto(next->end, run(next->partner));
						break;
					case SeamClosureShape::EndToEnd:
						joinEnds(next->end, next->partnerEnd, structure);
						break;
					case SeamClosureShape::CornerToCorner:
						link(next->end, next->partnerEnd);
						break;
				}
				world.piecesChanged();
			}
		}

		// One wall where two run on in one line from a corner a merge made: the ends such a wall was drawn to have nothing
		// else at them. Both must be built, or neither, so it is tried again as walls are finished.
		void straighten() {
			takeOutBends();
			std::vector<VertexId> joints;
			for (Vertex& vertex : world.vertices_) {
				if (vertex.madeByMerge) {
					joints.push_back(vertex.id);
				}
			}
			for (const VertexId joint : joints) {
				straightenAt(joint);
			}
		}

		// Two walls that closed a seam before the merges and now stand on one floor, joined where the merges left them apart: a
		// wall joined to a neighbour a little off its line has moved from a third one's end.
		void joinAgain(const SeamClosure& closure, Vec2i64 at, Vec2i64 partnerAt) {
			SegmentId wall = world.standsFor(closure.wall, at, replaced);
			SegmentId partner = world.standsFor(closure.partner, partnerAt, replaced);
			if (wall == kInvalidSegment || partner == kInvalidSegment || wall == partner ||
				world.getSegment(wall)->hostFoundation != world.getSegment(partner)->hostFoundation) {
				return;
			}
			const auto nearestEnd = [this](SegmentId id, const Vec2i64& place) {
				const WallSegment& segment = *world.getSegment(id);
				return distanceBetween(positionOf(segment.v0), place) <= distanceBetween(positionOf(segment.v1), place) ? segment.v0 : segment.v1;
			};
			const double room = joinRoom(halfThicknessMm(*world.getSegment(wall)), halfThicknessMm(*world.getSegment(partner)));
			VertexId	 end = nearestEnd(wall, at);
			VertexId	 partnerEnd = nearestEnd(partner, partnerAt);
			// The one whose end is still there is run on to the other: a longer wall may stand for the one that closed it.
			if (distanceBetween(positionOf(end), at) > 2.0 * room) {
				std::swap(wall, partner);
				std::swap(end, partnerEnd);
				std::swap(at, partnerAt);
			}
			if (distanceBetween(positionOf(end), at) > 2.0 * room || joinedWithin(end, partnerEnd, 4.0 * room)) {
				return;
			}
			outline = world.find(world.getSegment(wall)->hostFoundation)->region().copy();
			if (distanceBetween(positionOf(partnerEnd), partnerAt) <= 2.0 * room) {
				link(end, partnerEnd);
			} else if (world.segmentsOfVertex(end).size() == 1) {
				runOnto(end, run(partner));
			}
			world.piecesChanged();
		}

		// The short walls that join others stand where they join two that do.
		void buildLinks() {
			leaveOutNeedless();
			// A plan cut to no more than a join's length is one of them.
			for (const auto& [gone, by] : replaced) {
				std::ranges::copy_if(by.by, std::inserter(joining, joining.end()), [&](SegmentId id) { return isShort(id) && !isBuilt(*world.getSegment(id)); });
			}
			// And one an earlier merge put in, now that the walls it joins are built.
			for (const WallSegment& wall : world.segments()) {
				if (wall.madeByMerge && !isBuilt(wall)) {
					joining.insert(wall.id);
				}
			}
			// What a wall put in since gave way to stands for it.
			std::vector<SegmentId> pieces(joining.begin(), joining.end());
			joining.clear();
			std::set<SegmentId> links;
			for (std::size_t index = 0; index < pieces.size(); ++index) {
				if (const WallSegment* piece = world.getSegment(pieces[index]); piece != nullptr) {
					if (!isBuilt(*piece)) {
						links.insert(piece->id);
					}
				} else if (const auto gone = replaced.find(pieces[index]); gone != replaced.end()) {
					std::ranges::copy_if(gone->second.by, std::back_inserter(pieces), [&](SegmentId id) { return isShort(id) || world.getSegment(id) == nullptr; });
				}
			}
			// Those between walls that stand first. One that leads to a plan waits for it, unless two that stand would be
			// left apart until then.
			standBetween(links, false);
			standBetween(links, true);
		}

	  private:
		// The walls that run on from one another in a line, on one floor, and their vertices, in order along `line`.
		struct Run {
			Line									 line;
			std::vector<std::pair<double, VertexId>> vertices;
			std::vector<SegmentId>					 walls;
			std::int64_t							 half = 0;

			[[nodiscard]] double low() const { return vertices.front().first; }
			[[nodiscard]] double high() const { return vertices.back().first; }
		};

		[[nodiscard]] const Vec2i64& positionOf(VertexId vertex) const { return world.getVertex(vertex)->millimeters; }

		[[nodiscard]] double lengthOf(const WallSegment& wall) const { return distanceBetween(positionOf(wall.v0), positionOf(wall.v1)); }

		static VertexId otherEnd(const WallSegment& wall, VertexId end) { return wall.v0 == end ? wall.v1 : wall.v0; }

		// Whether two walls that meet at `shared` are in one line: the shorter's far end is on the longer's, since a short
		// wall's own line, millimetres off at its ends, says little of what is metres away.
		[[nodiscard]] bool inOneLine(const WallSegment& first, const WallSegment& second, VertexId shared) const {
			const bool		   firstLonger = lengthOf(first) >= lengthOf(second);
			const WallSegment& longer = firstLonger ? first : second;
			const WallSegment& shorter = firstLonger ? second : first;
			const Line		   line(positionOf(longer.v0), positionOf(longer.v1));
			return line.off(positionOf(otherEnd(shorter, shared))) <= static_cast<double>(kSeamSlackMm);
		}

		[[nodiscard]] Run run(SegmentId of) const {
			const WallSegment&		 wall = *world.getSegment(of);
			std::vector<SegmentId>	 walls{of};
			std::set<VertexId>		 seen{wall.v0, wall.v1};
			std::array<VertexId, 2> ends{wall.v0, wall.v1};
			// Each wall is set against the one before it, and the whole against the line from end to end: a wall a few centimetres
			// long is in line with both of two that bend there.
			const auto straightTo = [&](VertexId far, VertexId start) {
				const Line line(positionOf(start), positionOf(far));
				return std::ranges::all_of(seen, [&](VertexId vertex) { return line.off(positionOf(vertex)) <= kMostOffLineMm; });
			};
			for (VertexId& end : ends) {
				const VertexId& start = &end == &ends[0] ? ends[1] : ends[0];
				SegmentId		last = of;
				for (bool further = true; further;) {
					further = false;
					for (const SegmentId id : world.getVertex(end)->segments) {
						const WallSegment& next = *world.getSegment(id);
						const VertexId	   far = otherEnd(next, end);
						if (next.hostFoundation != wall.hostFoundation || seen.contains(far) || !inOneLine(*world.getSegment(last), next, end) ||
							!straightTo(far, start)) {
							continue;
						}
						seen.insert(far);
						walls.push_back(id);
						last = id;
						end = far;
						further = true;
						break;
					}
				}
			}
			Run result{.line = Line(positionOf(ends[0]), positionOf(ends[1])), .vertices = {}, .walls = std::move(walls), .half = halfThicknessMm(wall)};
			for (const VertexId vertex : seen) {
				result.vertices.emplace_back(result.line.along(positionOf(vertex)), vertex);
			}
			std::ranges::sort(result.vertices);
			return result;
		}

		// `run` measured along `line` instead.
		[[nodiscard]] Run along(const Line& line, Run run) const {
			run.line = line;
			for (auto& [distance, vertex] : run.vertices) {
				distance = line.along(positionOf(vertex));
			}
			std::ranges::sort(run.vertices);
			return run;
		}

		// The wall of `run` that `distance` along its line falls on, the nearest where it is past them all.
		[[nodiscard]] SegmentId wallAt(const Run& run, double distance) const {
			SegmentId nearest = kInvalidSegment;
			double	  least = std::numeric_limits<double>::max();
			for (const SegmentId id : run.walls) {
				const WallSegment& wall = *world.getSegment(id);
				const auto [low, high] = std::minmax({run.line.along(positionOf(wall.v0)), run.line.along(positionOf(wall.v1))});
				const double gap = std::max({0.0, low - distance, distance - high});
				if (gap < least) {
					least = gap;
					nearest = id;
				}
			}
			return nearest;
		}

		[[nodiscard]] Vec2i64 middleOf(SegmentId id) const {
			const WallSegment& wall = *world.getSegment(id);
			return Line(positionOf(wall.v0), positionOf(wall.v1)).at(lengthOf(wall) * 0.5);
		}

		// Whether the wall is no longer than a join.
		[[nodiscard]] bool isShort(SegmentId id) const {
			const WallSegment* piece = world.getSegment(id);
			return piece != nullptr && lengthOf(*piece) <= 2.0 * joinRoom(halfThicknessMm(*piece), halfThicknessMm(*piece));
		}

		// Takes out again what this merge put in to a corner no other wall is at any longer, where short walls join all it
		// leads to without it. One that takes the place of a wall that stood stays, or that wall would be taken back.
		void leaveOutNeedless() {
			// What stands for those, through walls put in and replaced again since.
			std::vector<SegmentId> takesOver;
			for (const WallHandover& handover : changes.handovers) {
				if (handover.reason == WallHandover::Reason::PutInAfresh && handover.fromBuilt) {
					takesOver.push_back(handover.gone);
				}
			}
			for (std::size_t index = 0; index < takesOver.size(); ++index) {
				if (const auto gone = replaced.find(takesOver[index]); gone != replaced.end()) {
					for (const SegmentId id : gone->second.by) {
						if (std::ranges::find(takesOver, id) == takesOver.end()) {
							takesOver.push_back(id);
						}
					}
				}
			}
			const auto takesOverBuilt = [&takesOver](SegmentId id) { return std::ranges::find(takesOver, id) != takesOver.end(); };
			for (const SegmentId link : std::vector<SegmentId>(changes.links)) {
				const WallSegment* wall = world.getSegment(link);
				if (wall == nullptr) {
					continue;
				}
				for (const VertexId corner : {wall->v0, wall->v1}) {
					const std::vector<SegmentId> here = world.segmentsOfVertex(corner);
					const VertexId				 first = otherEnd(*world.getSegment(here.front()), corner);
					if (!std::ranges::all_of(here, [&](SegmentId id) {
							const WallSegment& other = *world.getSegment(id);
							return std::ranges::find(changes.links, id) != changes.links.end() && !isBuilt(other) && !takesOverBuilt(id) &&
								   joinedByShort(first, otherEnd(other, corner), [corner](const WallSegment& way) {
									   return way.v0 != corner && way.v1 != corner && (way.madeByMerge || isBuilt(way));
								   });
						})) {
						continue;
					}
					for (const SegmentId id : here) {
						std::erase(changes.links, id);
						joining.erase(id);
						erase(id);
					}
					world.piecesChanged();
					break;
				}
			}
		}

		// Whether short walls that `by` takes run from one corner to the other.
		[[nodiscard]] bool joinedByShort(VertexId from, VertexId to, const auto& by) const {
			std::vector<VertexId> reached{from};
			for (std::size_t index = 0; index < reached.size(); ++index) {
				for (const SegmentId id : world.getVertex(reached[index])->segments) {
					const WallSegment& wall = *world.getSegment(id);
					const VertexId	   end = otherEnd(wall, reached[index]);
					if (isShort(id) && by(wall) && std::ranges::find(reached, end) == reached.end()) {
						reached.push_back(end);
					}
				}
			}
			return std::ranges::find(reached, to) != reached.end();
		}

		// Finishes the chains of `links` that join two corners where a wall stands, without what leads off them to one where
		// none does. `pastPlans`, a chain runs on past the corners other walls are at, and only joins what no short wall does.
		void standBetween(std::set<SegmentId>& links, bool pastPlans) {
			const auto wallAtEnd = [&](VertexId end, bool standing) {
				return std::ranges::any_of(world.getVertex(end)->segments, [&](SegmentId id) {
					return !links.contains(id) && (!standing || isBuilt(*world.getSegment(id)));
				});
			};
			std::set<SegmentId>	   waiting = links;
			std::vector<SegmentId> finished;
			while (!waiting.empty()) {
				std::vector<SegmentId> chain{*waiting.begin()};
				waiting.erase(waiting.begin());
				for (std::size_t index = 0; index < chain.size(); ++index) {
					for (const VertexId end : {world.getSegment(chain[index])->v0, world.getSegment(chain[index])->v1}) {
						if (pastPlans || !wallAtEnd(end, false)) {
							std::ranges::copy_if(world.getVertex(end)->segments, std::back_inserter(chain), [&](SegmentId id) { return waiting.erase(id) > 0; });
						}
					}
				}
				const auto leadsNowhere = [&](SegmentId id) {
					const WallSegment& piece = *world.getSegment(id);
					return std::ranges::any_of(std::array{piece.v0, piece.v1}, [&](VertexId end) {
						return !wallAtEnd(end, true) && std::ranges::none_of(world.getVertex(end)->segments, [&](SegmentId other) {
							return other != id && std::ranges::find(chain, other) != chain.end();
						});
					});
				};
				for (auto loose = std::ranges::find_if(chain, leadsNowhere); loose != chain.end(); loose = std::ranges::find_if(chain, leadsNowhere)) {
					chain.erase(loose);
				}
				std::vector<VertexId> standing;
				for (const SegmentId id : chain) {
					for (const VertexId end : {world.getSegment(id)->v0, world.getSegment(id)->v1}) {
						if (wallAtEnd(end, true) && std::ranges::find(standing, end) == standing.end()) {
							standing.push_back(end);
						}
					}
				}
				const auto apart = [&](VertexId end) { return end != standing.front() && !(pastPlans && joinedByShort(standing.front(), end, &isBuilt)); };
				if (std::ranges::any_of(standing, apart)) {
					std::ranges::copy(chain, std::back_inserter(finished));
				}
			}
			for (const SegmentId id : finished) {
				links.erase(id);
				world.findSegment(id)->state = FoundationState::Built;
				world.piecesChanged();
				if (std::ranges::find(changes.links, id) == changes.links.end()) {
					changes.finished.push_back(id);
				}
			}
		}

		// The corner at `at` on a wall, its end where that is as near as rounding puts it.
		VertexId split(SegmentId wall, const Vec2i64& at) {
			for (const VertexId end : {world.getSegment(wall)->v0, world.getSegment(wall)->v1}) {
				if (distanceBetween(positionOf(end), at) <= static_cast<double>(kRoundingMm)) {
					return end;
				}
			}
			std::vector<SegmentId> pieces;
			const Vec2i64		   middle = middleOf(wall);
			const VertexId		   vertex = world.splitSegmentAt(wall, at, pieces);
			for (const SegmentId piece : pieces) {
				pieceOf[piece] = wall;
			}
			// The pieces of one put in cost nobody anything either.
			if (const auto link = std::ranges::find(changes.links, wall); link != changes.links.end()) {
				changes.links.erase(link);
				changes.links.insert(changes.links.end(), pieces.begin(), pieces.end());
			}
			replaced[wall] = {middle, std::move(pieces)};
			return vertex;
		}

		// The wall that the joining has split `piece` off, or `piece` itself.
		[[nodiscard]] SegmentId wallBefore(SegmentId piece) const {
			for (auto of = pieceOf.find(piece); of != pieceOf.end(); of = pieceOf.find(piece)) {
				piece = of->second;
			}
			return piece;
		}

		// The entity a wall's materials are held by, and how much of what it holds is this wall's: all of it, or its length's
		// share where a split has yet to be given entities.
		[[nodiscard]] std::pair<ecs::EntityID, double> materialsOf(const WallSegment& wall) const {
			if (wall.entity != ecs::kInvalidEntity) {
				return {wall.entity, 1.0};
			}
			double all = 0.0;
			for (const WallSegment& piece : world.segments_) {
				if (piece.entity == ecs::kInvalidEntity && piece.splitFrom == wall.splitFrom) {
					all += lengthOf(piece);
				}
			}
			return {wall.splitFrom, lengthOf(wall) / all};
		}

		// What `wall`, about to go, holds goes to the wall `stands`, or for one put in afresh to whichever that proves to be.
		void handOver(const WallSegment& wall, const WallSegment* stands, WallHandover::Reason reason) {
			const auto [entity, share] = materialsOf(wall);
			const ecs::EntityID keeper = stands != nullptr ? materialsOf(*stands).first : ecs::kInvalidEntity;
			if (reason == WallHandover::Reason::RunsOn && keeper == ecs::kInvalidEntity) {
				reason = WallHandover::Reason::PutInAfresh; // a short wall of this merge, which has no entity yet
			}
			if (entity != keeper && entity != ecs::kInvalidEntity) {
				changes.handovers.push_back(
					{.reason = reason,
					 .gone = wall.id,
					 .from = entity,
					 .into = keeper,
					 .share = share,
					 .fromBuilt = isBuilt(wall),
					 .intoBuilt = stands != nullptr && isBuilt(*stands),
					 .middle = world.structureFrame(wall.structure).point(middleOf(wall.id))}
				);
			}
		}

		// Takes `gone` out of the graph, `into` standing for it: what it cost goes with it, and any opening on it to the same
		// place on the ground, in `into` or in whichever wall of `beside` is there.
		void replace(SegmentId gone, SegmentId into, WallHandover::Reason reason, const Run* beside = nullptr) {
			const WallSegment&	  wall = *world.getSegment(gone);
			const Vec2i64		  start = positionOf(wall.v0);
			const Line			  from(start, positionOf(wall.v1));
			const double		  length = lengthOf(wall);
			handOver(wall, world.getSegment(into), reason);
			replaced[gone] = {middleOf(gone), {into}};
			for (Opening& opening : world.openings_) {
				if (opening.segment == gone) {
					const Vec2i64 center = from.at(length * static_cast<double>(opening.t));
					opening.segment = beside != nullptr ? wallAt(*beside, beside->line.along(center)) : into;
					const WallSegment& host = *world.getSegment(opening.segment);
					opening.t = static_cast<float>(std::clamp(Line(positionOf(host.v0), positionOf(host.v1)).along(center) / lengthOf(host), 0.0, 1.0));
				}
			}
			erase(gone);
		}

		void erase(SegmentId id) {
			const WallSegment& wall = *world.getSegment(id);
			const VertexId	   v0 = wall.v0;
			const VertexId	   v1 = wall.v1;
			std::erase_if(world.segments_, [id](const WallSegment& segment) { return segment.id == id; });
			for (const VertexId vertex : {v0, v1}) {
				world.removeAdjacency(vertex, id);
				world.pruneVertexIfOrphan(vertex);
			}
		}

		// `wall`'s end at `end` put at `target` instead, its openings left where they are on the ground.
		void moveEnd(SegmentId id, VertexId end, VertexId target) {
			WallSegment&   wall = *world.findSegment(id);
			const VertexId far = otherEnd(wall, end);
			const double   before = lengthOf(wall);
			const bool	   fromFar = wall.v0 == far;
			(fromFar ? wall.v1 : wall.v0) = target;
			wall.lineStart = positionOf(wall.v0);
			wall.lineEnd = positionOf(wall.v1);
			const double after = lengthOf(wall);
			for (Opening& opening : world.openings_) {
				if (opening.segment == id) {
					const double t = static_cast<double>(opening.t);
					const double distance = (fromFar ? t : 1.0 - t) * before / after;
					opening.t = static_cast<float>(std::clamp(fromFar ? distance : 1.0 - distance, 0.0, 1.0));
				}
			}
			world.removeAdjacency(end, id);
			world.addAdjacency(target, id);
		}

		// Whether `wall` still stands where it does, but for its length, when its end at `end` is put at `to`.
		[[nodiscard]] bool runsTo(const WallSegment& wall, VertexId end, const Vec2i64& to) const {
			const Line line(positionOf(otherEnd(wall, end)), positionOf(end));
			return line.along(to) > 0.0 && line.off(to) <= kMostOffLineMm;
		}

		// Every wall at `from` ends at `target` instead, and `from` goes. Where that would turn one, all stay and a short
		// wall joins the two.
		void fuse(VertexId from, VertexId target) {
			if (from == target) {
				return;
			}
			std::vector<SegmentId> walls = world.segmentsOfVertex(from);
			const auto			   isLink = [this](SegmentId id) { return world.getSegment(id)->madeByMerge; };
			if (!std::ranges::all_of(walls, [&](SegmentId id) {
					const WallSegment& wall = *world.getSegment(id);
					const Vec2i64&	   far = positionOf(otherEnd(wall, from));
					const Vec2i64&	   to = positionOf(target);
					return otherEnd(wall, from) == target || isLink(id) ||
						   (runsTo(wall, from, to) && (staysOnFloor(wall, far, to) || !staysOnFloor(wall, far, positionOf(from))));
				})) {
				link(from, target);
				return;
			}
			// A short wall of a merge that would turn is put in afresh.
			std::vector<VertexId>			 linked;
			std::map<SegmentId, VertexId> afresh;
			for (const SegmentId id : walls) {
				if (const VertexId far = otherEnd(*world.getSegment(id), from); isLink(id) && far != target && !runsTo(*world.getSegment(id), from, positionOf(target))) {
					linked.push_back(far);
				}
			}
			if (linked.size() == walls.size()) {
				link(from, target);
				return;
			}
			std::erase_if(walls, [&](SegmentId id) {
				if (std::ranges::find(linked, otherEnd(*world.getSegment(id), from)) == linked.end()) {
					return false;
				}
				handOver(*world.getSegment(id), nullptr, WallHandover::Reason::PutInAfresh);
				replaced[id] = {middleOf(id), {}};
				afresh[id] = otherEnd(*world.getSegment(id), from);
				erase(id);
				return true;
			});
			// A wall between the two goes last, when the others are at `target` to stand for it.
			std::ranges::stable_partition(walls, [&](SegmentId id) { return otherEnd(*world.getSegment(id), from) != target; });
			for (const SegmentId id : walls) {
				const VertexId far = otherEnd(*world.getSegment(id), from);
				SegmentId	   twin = kInvalidSegment;
				for (const SegmentId other : world.getVertex(target)->segments) {
					if (other != id && (far == target || otherEnd(*world.getSegment(other), target) == far)) {
						twin = other;
						break;
					}
				}
				if (twin != kInvalidSegment) {
					replace(id, twin, WallHandover::Reason::RunsOn);
				} else if (far != target) {
					moveEnd(id, from, target);
				}
			}
			world.pruneVertexIfOrphan(from);
			world.findVertex(target)->madeByMerge = true;
			for (const VertexId far : linked) {
				if (world.getVertex(far) != nullptr) {
					link(far, target);
				}
			}
			for (const auto& [id, far] : afresh) {
				replaced[id].by = world.segmentsOfVertex(world.getVertex(far) != nullptr ? far : target);
			}
		}

		// Whether `wall` run from `from` to `to` is on the floor but for the rounding, which keepWallsOn mends.
		[[nodiscard]] bool staysOnFloor(const WallSegment& wall, const Vec2i64& from, const Vec2i64& to) const {
			return bandContainedInRing(from, to, halfThicknessMm(wall) - kRoundingMm, outline);
		}

		// The lone wall ending at `end` takes the corner. Where the outline turns outward at the old line, a wall drawn to
		// the corner would reach over the edge, so the corner moves to where the wall's own line meets one of its walls,
		// or a short wall joins the two where the corner's other walls can't follow.
		void fuseOntoCorner(VertexId end, VertexId corner, StructureId structure) {
			const std::vector<SegmentId> walls = world.segmentsOfVertex(end);
			if (walls.size() == 1 && !world.getSegment(walls.front())->madeByMerge) {
				const WallSegment& wall = *world.getSegment(walls.front());
				const Vec2i64&	   far = positionOf(otherEnd(wall, end));
				const auto		   onFloor = [&](const Vec2i64& to) { return staysOnFloor(wall, far, to); };
				if (!onFloor(positionOf(corner))) {
					const Line			   line(far, positionOf(end));
					std::optional<Vec2i64> moved;
					// Past the corner on one wall's line and a hair beside another wall there, it is that other's line the two meet at.
					const auto besideAnother = [&](SegmentId id, const Vec2i64& place) {
						const auto from = [&](SegmentId wall) { return Line(positionOf(corner), positionOf(otherEnd(*world.getSegment(wall), corner))); };
						return from(id).along(place) < 0.0 && std::ranges::any_of(world.getVertex(corner)->segments, [&](SegmentId other) {
							const Line along = from(other);
							return other != id && along.along(place) > 0.0 && along.off(place) <= kMostOffLineMm;
						});
					};
					for (const SegmentId id : world.getVertex(corner)->segments) {
						const std::optional<double> crossing =
							line.crossing(positionOf(otherEnd(*world.getSegment(id), corner)), positionOf(corner));
						if (crossing && onFloor(line.at(*crossing)) && !besideAnother(id, line.at(*crossing)) &&
							(!moved || distanceBetween(positionOf(corner), line.at(*crossing)) < distanceBetween(positionOf(corner), *moved))) {
							moved = line.at(*crossing);
						}
					}
					if (moved) {
						const std::vector<SegmentId>& there = world.getVertex(corner)->segments;
						const SegmentId				  under = wallUnderEnd(world, world.structureFrame(structure), *moved);
						if ((under == kInvalidSegment || std::ranges::find(there, under) != there.end()) &&
							std::ranges::all_of(there, [&](SegmentId id) { return runsTo(*world.getSegment(id), corner, *moved); })) {
							const VertexId place = world.findOrCreateVertex(structure, *moved);
							fuse(corner, place);
							corner = place;
						} else {
							const VertexId place = vertexOn(*moved, structure);
							fuse(end, place);
							link(corner, place);
							return;
						}
					}
				}
			}
			fuse(end, corner);
		}

		// Half the thickness of the thickest wall at `vertex`.
		[[nodiscard]] std::int64_t halfAt(VertexId vertex) const {
			std::int64_t half = 0;
			for (const SegmentId id : world.getVertex(vertex)->segments) {
				half = std::max(half, halfThicknessMm(*world.getSegment(id)));
			}
			return half;
		}

		// The walls ending at `end` run on to the walls of `run` and join them there: a wall alone straight on, to where it
		// meets them, and more than one, or one so nearly along them that it would meet them far off, square across. An end
		// that comes within a join's room of a corner of the run takes the corner.
		void runOnto(VertexId end, const Run& run) {
			const std::vector<SegmentId> walls = world.segmentsOfVertex(end);
			const Vec2i64				 from = positionOf(end);
			double						 distance = run.line.along(from);
			if (walls.size() == 1 && !world.getSegment(walls.front())->madeByMerge) {
				const Vec2i64 far = positionOf(otherEnd(*world.getSegment(walls.front()), end));
				const double  straightOn = run.line.crossing(far, from).value_or(distance);
				if (std::abs(straightOn - distance) <= 2.0 * joinRoom(halfAt(end), run.half)) {
					distance = straightOn;
				}
			}
			distance = std::clamp(distance, run.low(), run.high());
			const auto nearest = std::ranges::min_element(run.vertices, {}, [distance](const auto& vertex) { return std::abs(vertex.first - distance); });
			// Where its walls can't follow to the corner, and short ones already lead round to it, nothing would fill the
			// ground between: the end goes straight on instead.
			const Vec2i64 straight = run.line.at(distance);
			const auto	  follows = [&](const Vec2i64& to) {
				   return std::ranges::all_of(walls, [&](SegmentId id) { return world.getSegment(id)->madeByMerge || runsTo(*world.getSegment(id), end, to); });
			};
			const Vec2i64 corner = positionOf(nearest->second);
			const bool	  takesCorner = std::abs(nearest->first - distance) <= joinRoom(halfAt(end), halfAt(nearest->second));
			const bool	  ledRound = takesCorner && !follows(corner) && follows(straight) && end != nearest->second &&
								  joinedWithin(end, nearest->second, 2.0 * distanceBetween(from, corner));
			if (takesCorner && !ledRound) {
				fuseOntoCorner(end, nearest->second, world.getVertex(end)->structure);
			} else {
				fuse(end, split(wallAt(run, distance), run.line.at(distance)));
			}
		}

		// Two ends that face each other across the line. One at a corner stays, and the other goes to it. Two free ends meet
		// where their lines cross, or halfway where they run on from one another, and a short wall joins two set too far
		// aside for that.
		void joinEnds(VertexId first, VertexId second, StructureId structure) {
			if (world.segmentsOfVertex(second).size() > 1) {
				fuseOntoCorner(first, second, structure);
				return;
			}
			const WallSegment&	 firstWall = *world.getSegment(world.segmentsOfVertex(first).front());
			const WallSegment&	 secondWall = *world.getSegment(world.segmentsOfVertex(second).front());
			const Vec2i64		 one = positionOf(first);
			const Vec2i64		 other = positionOf(second);
			const Vec2i64		 firstFar = positionOf(otherEnd(firstWall, first));
			const Vec2i64		 secondFar = positionOf(otherEnd(secondWall, second));
			const Vec2d			 across = world::differenceMillimeters(one, other);
			std::vector<Vec2i64> places{world::rounded(one, {across.x * 0.5, across.y * 0.5}), other, one};
			const Line			 line(firstFar, one);
			if (const std::optional<double> crossing = line.crossing(secondFar, other); crossing && *crossing > 0.0) {
				const Vec2i64 corner = line.at(*crossing);
				const double  reach = 2.0 * joinRoom(halfThicknessMm(firstWall), halfThicknessMm(secondWall));
				if (distanceBetween(corner, one) <= reach && distanceBetween(corner, other) <= reach) {
					places.insert(places.begin(), corner);
				}
			}
			// Both ends together stray no further than one may, or walls of two thicknesses would meet halfway, neither flush.
			const auto strays = [](const Vec2i64& far, const Vec2i64& end, const Vec2i64& place) { return Line(far, end).off(place); };
			const auto meets = [&](const Vec2i64& place) {
				return strays(firstFar, one, place) + strays(secondFar, other, place) <= kMostOffLineMm && runsTo(firstWall, first, place) &&
					   runsTo(secondWall, second, place) && staysOnFloor(firstWall, firstFar, place) && staysOnFloor(secondWall, secondFar, place);
			};
			const auto meeting = std::ranges::find_if(places, meets);
			if (meeting == places.end()) {
				link(first, second);
				return;
			}
			const VertexId corner = world.findOrCreateVertex(structure, *meeting);
			fuse(first, corner);
			fuse(second, corner);
		}

		// Joins `from` and `to` by a short wall like the thinnest at either, or by two round a corner of the outline that
		// turns inward between them, flush with it as a wall drawn round it is.
		void link(VertexId from, VertexId to) {
			const double apart = distanceBetween(positionOf(from), positionOf(to));
			if (joinedWithin(from, to, 2.0 * apart)) {
				return;
			}
			const WallSegment* thinnest = nullptr;
			for (const VertexId end : {from, to}) {
				for (const SegmentId id : world.getVertex(end)->segments) {
					const WallSegment* wall = world.getSegment(id);
					if (thinnest == nullptr || halfThicknessMm(*wall) < halfThicknessMm(*thinnest)) {
						thinnest = wall;
					}
				}
			}
			WallSegment like = *thinnest;
			like.state = FoundationState::Blueprint;
			const Vec2i64	   fromAt = positionOf(from);
			const Vec2i64	   toAt = positionOf(to);
			const std::int64_t half = halfThicknessMm(like);
			const auto		   onFloor = [&](const Vec2i64& start, const Vec2i64& end) {
				return bandContainedInRing(start, end, half - kRoundingMm, outline);
			};
			if (!onFloor(fromAt, toAt)) {
				const double reach = 2.0 * joinRoom(halfAt(from), halfAt(to));
				const geometry::RegionRings rings = outline;
				for (std::size_t ring = 0; ring < rings.size(); ++ring) {
					for (std::size_t corner = 0; corner < rings[ring].size(); ++corner) {
						if (distanceBetween(rings[ring][corner], fromAt) > reach || distanceBetween(rings[ring][corner], toAt) > reach) {
							continue;
						}
						const Vec2i64 round = outerFaceFlushCorner(rings, ring, corner, half);
						if (round != fromAt && round != toAt && onFloor(fromAt, round) && onFloor(round, toAt)) {
							const VertexId middle = bendAt(round, from, to, onFloor);
							// Joined round the corner by short walls already, there is no room for more between those and the edge.
							if (middle != kInvalidVertex || !joinedWithin(from, to, 3.0 * apart)) {
								const VertexId bend = middle != kInvalidVertex ? middle : vertexOn(round, world.getVertex(from)->structure);
								linkStraight(from, bend, like);
								linkStraight(bend, to, like);
							}
							return;
						}
					}
				}
			}
			linkStraight(from, to, like);
		}

		// Where a short wall between two ends bends: at `place`, or on a wall at one of them that runs by it. None where it
		// would leave the floor on its way there.
		VertexId bendAt(const Vec2i64& place, VertexId from, VertexId to, const auto& onFloor) {
			for (const VertexId end : {from, to}) {
				for (const SegmentId id : world.segmentsOfVertex(end)) {
					const WallSegment& wall = *world.getSegment(id);
					const Line		   line(positionOf(wall.v0), positionOf(wall.v1));
					const double	   distance = line.along(place);
					if (line.off(place) > static_cast<double>(kFloorGapClosedMm)) {
						continue;
					}
					for (const VertexId near : {wall.v0, wall.v1}) {
						if (near != end && distanceBetween(positionOf(near), place) <= static_cast<double>(kFloorGapClosedMm)) {
							return near;
						}
					}
					if (distance > 0.0 && distance < lengthOf(wall)) {
						const Vec2i64 foot = line.at(distance);
						return onFloor(positionOf(from), foot) && onFloor(foot, positionOf(to)) ? split(id, foot) : kInvalidVertex;
					}
				}
			}
			return vertexOn(place, world.getVertex(from)->structure);
		}

		// The corner of the graph at `place`, a wall it rests on split there.
		VertexId vertexOn(const Vec2i64& place, StructureId structure) {
			const SegmentId under = wallUnderEnd(world, world.structureFrame(structure), place);
			return under != kInvalidSegment ? split(under, place) : world.findOrCreateVertex(structure, place);
		}

		// The corner nearest `from` that a wall from there to `to` would pass within touching, further from both than a closed gap;
		// kInvalidVertex when there is none.
		[[nodiscard]] VertexId cornerBetween(VertexId from, VertexId to) const {
			constexpr auto kClosed = static_cast<double>(kFloorGapClosedMm);
			const Line	   line(positionOf(from), positionOf(to));
			const double   length = distanceBetween(positionOf(from), positionOf(to));
			VertexId	   nearest = kInvalidVertex;
			double		   least = length - kClosed;
			for (const Vertex& corner : world.vertices_) {
				const double distance = line.along(corner.millimeters);
				if (corner.structure == world.getVertex(from)->structure && distance > kClosed && distance < least &&
					line.off(corner.millimeters) <= static_cast<double>(kFoundationTouchToleranceMm)) {
					least = distance;
					nearest = corner.id;
				}
			}
			return nearest;
		}

		// By way of a corner it would pass: past it, it would run into the walls there.
		void linkStraight(VertexId from, VertexId to, const WallSegment& like) {
			if (const VertexId between = from == to ? kInvalidVertex : cornerBetween(from, to); between != kInvalidVertex) {
				linkStraight(from, between, like);
				linkStraight(between, to, like);
				return;
			}
			if (from == to || std::ranges::any_of(world.getVertex(from)->segments, [&](SegmentId id) { return otherEnd(*world.getSegment(id), from) == to; })) {
				return;
			}
			// Two short walls that would cross share a corner there. Clear of every end, so that each part is shorter than the whole.
			const Line line(positionOf(from), positionOf(to));
			for (const WallSegment& other : world.segments_) {
				if (other.structure != like.structure || !(other.madeByMerge || isShort(other.id)) ||
					geometry::intersectSegments(positionOf(from), positionOf(to), positionOf(other.v0), positionOf(other.v1)).relation !=
						geometry::SegmentRelation::ProperCrossing) {
					continue;
				}
				const std::optional<double> crossing = line.crossing(positionOf(other.v0), positionOf(other.v1));
				if (!crossing || std::ranges::any_of(std::array{from, to, other.v0, other.v1}, [&](VertexId end) {
						return distanceBetween(positionOf(end), line.at(*crossing)) <= static_cast<double>(kRoundingMm);
					})) {
					continue;
				}
				const VertexId shared = split(other.id, line.at(*crossing));
				linkStraight(from, shared, like);
				linkStraight(shared, to, like);
				return;
			}
			WallSegment wall = like;
			wall.id = world.nextSegmentId_++;
			wall.v0 = from;
			wall.v1 = to;
			wall.lineStart = positionOf(from);
			wall.lineEnd = positionOf(to);
			wall.entity = ecs::kInvalidEntity;
			wall.splitFrom = ecs::kInvalidEntity;
			wall.madeByMerge = true;
			const SegmentId id = wall.id;
			world.segments_.push_back(std::move(wall));
			world.addAdjacency(from, id);
			world.addAdjacency(to, id);
			changes.links.push_back(id);
			joining.insert(id);
		}

		// How much of a run between two places is ordered down, how much is built, and how much the work on the rest comes to.
		struct Standing {
			double orderedDown = 0.0;
			double built = 0.0;
			double begun = 0.0;
		};

		[[nodiscard]] Standing standing(const Run& run, double low, double high) const {
			Standing result;
			for (const SegmentId id : run.walls) {
				const WallSegment& wall = *world.getSegment(id);
				const auto [from, to] = std::minmax({run.line.along(positionOf(wall.v0)), run.line.along(positionOf(wall.v1))});
				const double length = std::max(0.0, std::min(to, high) - std::max(from, low));
				if (sites.wallOrderedDown(wall)) {
					result.orderedDown += length;
				} else if (isBuilt(wall)) {
					result.built += length;
				} else {
					result.begun += length * sites.wallProgress(wall);
				}
			}
			return result;
		}

		// Two walls side by side along the line become one: a floor's walls keep a way through between them or touch
		// (building-construction, Wall Constraints), and these do neither. The one kept is the one more of which
		// is built and not ordered down, then the one less of which is: a wall ordered down gives way, as if it had come down
		// before the floors joined. Then the one further along, then the one that runs the whole of the other, then the
		// thicker, then the older floor's. The other goes from where they are side by side, and what met it there runs on to
		// the one kept.
		void makeOneOf(SegmentId wall, SegmentId partner, FoundationId older) {
			Run	   kept = run(wall);
			Run	   gone = run(partner);
			Line   line = kept.line;
			gone = along(line, std::move(gone));
			const double room = joinRoom(kept.half, gone.half);
			const double low = std::max(kept.low(), gone.low());
			const double high = std::min(kept.high(), gone.high());
			// As far as one wall's inset corner is from the other's, and the rounding.
			if (high - low <= room) {
				joinCorners(kept, gone, room);
				return;
			}
			const auto	 pokesOut = [&](const Run& run) { return run.low() < low - room || run.high() > high + room; };
			const auto	 better = [&](const Run& first, const Run& second) {
				  const Standing firstStands = standing(first, low, high);
				  const Standing secondStands = standing(second, low, high);
				  if (std::abs(firstStands.built - secondStands.built) > room) {
					  return firstStands.built > secondStands.built;
				  }
				  if (std::abs(firstStands.orderedDown - secondStands.orderedDown) > room) {
					  return firstStands.orderedDown < secondStands.orderedDown;
				  }
				  // To the millimetre of wall, so that no rounding of the work decides.
				  if (std::abs(firstStands.begun - secondStands.begun) > 1.0) {
					  return firstStands.begun > secondStands.begun;
				  }
				  if (pokesOut(first) != pokesOut(second)) {
					  return pokesOut(first);
				  }
				  if (first.half != second.half) {
					  return first.half > second.half;
				  }
				  return world.getSegment(first.walls.front())->hostFoundation == older;
			};
			if (!better(kept, gone)) {
				std::swap(kept, gone);
				line = Line(positionOf(kept.vertices.front().second), positionOf(kept.vertices.back().second));
				kept = along(line, std::move(kept));
				gone = along(line, std::move(gone));
			}

			// Where the wall that goes runs on past the one kept, it is cut level with that one's end, and a short piece joins
			// the two there.
			using Cut = std::optional<std::pair<double, VertexId>>;
			Cut lowCut;
			Cut highCut;
			for (Cut* const side : {&lowCut, &highCut}) {
				const bool	 atLow = side == &lowCut;
				const auto	 end = atLow ? kept.vertices.front() : kept.vertices.back();
				const double past = atLow ? kept.low() - gone.low() : gone.high() - kept.high();
				if (past <= room) {
					continue;
				}
				const double at = end.first;
				const auto	 nearest = std::ranges::min_element(gone.vertices, {}, [at](const auto& vertex) { return std::abs(vertex.first - at); });
				VertexId	 cut = nearest->second;
				if (std::abs(nearest->first - at) > room) {
					const SegmentId of = wallAt(gone, at);
					const WallSegment& cutWall = *world.getSegment(of);
					const Line		   cutLine(positionOf(cutWall.v0), positionOf(cutWall.v1));
					// Level with the end, or as little further in as keeps the piece that joins them on the floor.
					const double inward = (at < (low + high) * 0.5 ? 1.0 : -1.0) * (dotOf(line.way, cutLine.way) < 0.0 ? -1.0 : 1.0);
					const double level = cutLine.along(positionOf(end.second));
					double		 offset = 0.0;
					while (offset < room && !bandContainedInRing(positionOf(end.second), cutLine.at(level + inward * offset), kept.half, outline)) {
						offset += 1.0;
					}
					cut = split(of, cutLine.at(level + inward * (offset < room ? offset : 0.0)));
					// Further in, it may be at a corner there already, and nothing is split.
					if (world.getSegment(of) == nullptr) {
						std::erase(gone.walls, of);
						std::ranges::copy(replaced.at(of).by, std::back_inserter(gone.walls));
						gone.vertices.emplace_back(line.along(positionOf(cut)), cut);
						std::ranges::sort(gone.vertices);
					}
				}
				*side = {line.along(positionOf(cut)), cut};
			}
			const double from = lowCut ? lowCut->first : -std::numeric_limits<double>::max();
			const double to = highCut ? highCut->first : std::numeric_limits<double>::max();

			for (const SegmentId id : gone.walls) {
				const WallSegment& piece = *world.getSegment(id);
				const double	   middle = (line.along(positionOf(piece.v0)) + line.along(positionOf(piece.v1))) * 0.5;
				if (middle > from && middle < to) {
					replace(id, wallAt(kept, middle), WallHandover::Reason::SideBySide, &kept);
				}
			}
			for (const auto& [distance, vertex] : gone.vertices) {
				if (world.getVertex(vertex) == nullptr || distance < from || distance > to) {
					continue;
				}
				const bool atLow = lowCut && lowCut->second == vertex;
				if (atLow || (highCut && highCut->second == vertex)) {
					link(vertex, atLow ? kept.vertices.front().second : kept.vertices.back().second);
				} else {
					runOnto(vertex, kept);
				}
				kept = asItStands(std::move(kept));
			}
		}

		[[nodiscard]] bool isAlong(const Line& line, const WallSegment& wall) const {
			constexpr auto kOff = static_cast<double>(kFloorGapClosedMm);
			return line.off(positionOf(wall.v0)) <= kOff && line.off(positionOf(wall.v1)) <= kOff;
		}

		// Two walls side by side for no more than a corner's width are two walls all the same: their nearest ends are joined, if
		// nothing near does it.
		void joinCorners(const Run& first, const Run& second, double room) {
			std::pair<VertexId, VertexId> nearest;
			double						  least = std::numeric_limits<double>::max();
			for (const auto& [distance, one] : first.vertices) {
				for (const auto& [otherDistance, other] : second.vertices) {
					if (const double apart = distanceBetween(positionOf(one), positionOf(other)); apart < least) {
						least = apart;
						nearest = {one, other};
					}
				}
			}
			if (!joinedWithin(nearest.first, nearest.second, 4.0 * room)) {
				link(nearest.first, nearest.second);
			}
		}

		// Whether the graph runs from one corner to the other in no more than `length`. What is planned of the way there is
		// one of the short walls that join the two, then.
		[[nodiscard]] bool joinedWithin(VertexId from, VertexId to, double length) {
			std::map<VertexId, SegmentId> cameBy;
			std::map<VertexId, double> reached{{from, 0.0}};
			std::vector<VertexId>	   next{from};
			while (!next.empty()) {
				const VertexId at = next.back();
				next.pop_back();
				for (const SegmentId id : world.getVertex(at)->segments) {
					const WallSegment& wall = *world.getSegment(id);
					const double	   far = reached.at(at) + lengthOf(wall);
					const VertexId	   end = otherEnd(wall, at);
					if (far <= length && (!reached.contains(end) || far < reached.at(end))) {
						reached[end] = far;
						cameBy[end] = id;
						next.push_back(end);
					}
				}
			}
			if (!reached.contains(to)) {
				return false;
			}
			for (VertexId at = to; at != from; at = otherEnd(*world.getSegment(cameBy.at(at)), at)) {
				if (!isBuilt(*world.getSegment(cameBy.at(at)))) {
					joining.insert(cameBy.at(at));
				}
			}
			return true;
		}

		// `run` as it is now, some of its walls having been split or taken into others.
		[[nodiscard]] Run asItStands(Run run) const {
			std::vector<SegmentId> named = std::move(run.walls);
			std::set<SegmentId>	   standing;
			std::set<VertexId>	   ends;
			while (!named.empty()) {
				const SegmentId id = named.back();
				named.pop_back();
				if (const auto gone = replaced.find(id); gone != replaced.end()) {
					named.insert(named.end(), gone->second.by.begin(), gone->second.by.end());
				} else if (const WallSegment& wall = *world.getSegment(id); isAlong(run.line, wall) && standing.insert(id).second) {
					ends.insert(wall.v0);
					ends.insert(wall.v1);
				}
			}
			run.walls.assign(standing.begin(), standing.end());
			run.vertices.clear();
			for (const VertexId end : ends) {
				run.vertices.emplace_back(run.line.along(positionOf(end)), end);
			}
			std::ranges::sort(run.vertices);
			return run;
		}

		// Short walls of a merge that bent round a corner of the floor run straight once the floor goes on past it.
		void takeOutBends() {
			std::vector<VertexId> bends;
			for (const Vertex& vertex : world.vertices_) {
				if (vertex.segments.size() == 2 && std::ranges::all_of(vertex.segments, [this](SegmentId id) { return world.getSegment(id)->madeByMerge; })) {
					bends.push_back(vertex.id);
				}
			}
			for (const VertexId bend : bends) {
				takeOutBend(bend);
			}
		}

		void takeOutBend(VertexId bend) {
			const Vertex* vertex = world.getVertex(bend);
			if (vertex == nullptr || vertex->segments.size() != 2) {
				return;
			}
			const auto [keeper, goes] = std::minmax({vertex->segments[0], vertex->segments[1]});
			const WallSegment& first = *world.getSegment(keeper);
			const WallSegment& second = *world.getSegment(goes);
			const VertexId	   start = otherEnd(first, bend);
			const VertexId	   end = otherEnd(second, bend);
			const auto alike = [&](const WallSegment& other) {
				return other.madeByMerge && other.state == first.state && other.material == first.material && other.thicknessPreset == first.thicknessPreset &&
					   other.hostFoundation == first.hostFoundation && !sites.wallOrderedDown(other);
			};
			if (start == end || !alike(first) || !alike(second) || cornerBetween(start, end) != kInvalidVertex ||
				!bandContainedInRing(positionOf(start), positionOf(end), halfThicknessMm(first) - kRoundingMm, world.find(first.hostFoundation)->region())) {
				return;
			}
			const auto straight = std::ranges::find_if(world.getVertex(start)->segments, [&](SegmentId id) { return otherEnd(*world.getSegment(id), start) == end; });
			const bool joined = straight != world.getVertex(start)->segments.end();
			if (joined && !alike(*world.getSegment(*straight))) {
				return;
			}
			const auto		  before = std::tuple(world, changes, replaced);
			const StructureId structure = first.structure;
			// One put in by this merge stays, for what was handed to it has nowhere else to go.
			std::vector<SegmentId> walls{keeper, goes};
			if (joined) {
				walls.insert(walls.begin(), *straight);
			}
			const auto		isNew = [&](SegmentId id) { return std::ranges::find(changes.links, id) != changes.links.end(); };
			const auto		newest = std::ranges::find_if(walls, isNew);
			const SegmentId stays = newest != walls.end() ? *newest : walls.front();
			if (stays == keeper || stays == goes) {
				moveEnd(stays, bend, stays == keeper ? end : start);
			}
			std::erase(walls, stays);
			for (const SegmentId id : walls) {
				replace(id, stays, WallHandover::Reason::RunsOn);
				std::erase(changes.links, id);
			}
			world.piecesChanged();
			if (!mergeLosesNothing(std::get<0>(before), world, structure)) {
				std::tie(world, changes, replaced) = before;
			}
		}

		void straightenAt(VertexId joint) {
			Vertex* vertex = world.findVertex(joint);
			if (vertex == nullptr) {
				return;
			}
			if (vertex->segments.size() != 2) {
				vertex->madeByMerge = false;
				return;
			}
			const WallSegment& first = *world.getSegment(std::min(vertex->segments[0], vertex->segments[1]));
			const WallSegment& second = *world.getSegment(std::max(vertex->segments[0], vertex->segments[1]));
			const VertexId	   start = otherEnd(first, joint);
			const VertexId	   end = otherEnd(second, joint);
			const bool		   ringed = std::ranges::any_of(world.getVertex(start)->segments, [&](SegmentId id) {
				return otherEnd(*world.getSegment(id), start) == end;
			});
			const Vec2i64 startAt = positionOf(start);
			const Vec2i64 endAt = positionOf(end);
			if (first.material != second.material || first.thicknessPreset != second.thicknessPreset || first.hostFoundation != second.hostFoundation || start == end || ringed ||
				geometry::dot(startAt - vertex->millimeters, endAt - vertex->millimeters).sign() >= 0 ||
				!geometry::withinDistanceOfSegment(vertex->millimeters, startAt, endAt, kWallJoinToleranceMm) ||
				!bandContainedInRing(startAt, endAt, halfThicknessMm(first), world.find(first.hostFoundation)->region())) {
				vertex->madeByMerge = false;
				return;
			}
			if (first.state != second.state || sites.wallOrderedDown(first) || sites.wallOrderedDown(second)) {
				return;
			}
			const SegmentId keeper = first.id;
			const SegmentId goes = second.id;
			world.findSegment(keeper)->madeByMerge = first.madeByMerge && second.madeByMerge;
			// The keeper is stretched over the other first, so the other's openings land on it.
			moveEnd(keeper, joint, end);
			replace(goes, keeper, WallHandover::Reason::RunsOn);
			world.piecesChanged();
		}

		geometry::RegionPolygon outline; // the floor the two are about to be
		ConstructionWorld& world;
		const SiteStates&  sites;
		Merged&		   changes;
		ReplacedWalls&	   replaced;
		std::set<SegmentId>& joining; // the short walls that join others
		std::map<SegmentId, SegmentId> pieceOf; // each piece of a wall split here, and that wall
	};

	std::vector<std::pair<FoundationId, FoundationId>> ConstructionWorld::builtSideBySide() const {
		struct Placed {
			const Foundation* floor;
			Vec2i64			  low;
			Vec2i64			  high;
		};
		std::vector<Placed> placed;
		for (const Foundation& floor : foundations_) {
			if (floor.state != FoundationState::Built) {
				continue;
			}
			Placed box{&floor, floor.ringMillimeters.front(), floor.ringMillimeters.front()};
			for (const Vec2i64& corner : floor.ringMillimeters) {
				box.low = {std::min(box.low.x, corner.x), std::min(box.low.y, corner.y)};
				box.high = {std::max(box.high.x, corner.x), std::max(box.high.y, corner.y)};
			}
			placed.push_back(box);
		}
		std::ranges::sort(placed, {}, [](const Placed& box) { return std::tuple(box.floor->structure, box.low.x, box.floor->id); });
		std::vector<std::pair<FoundationId, FoundationId>> pairs;
		for (std::size_t first = 0; first < placed.size(); ++first) {
			const Placed& one = placed[first];
			for (std::size_t second = first + 1; second < placed.size(); ++second) {
				const Placed& other = placed[second];
				if (other.floor->structure != one.floor->structure || other.low.x > one.high.x + kBuiltTouchMm) {
					break;
				}
				if (other.low.y <= one.high.y + kBuiltTouchMm && one.low.y <= other.high.y + kBuiltTouchMm &&
					other.floor->material == one.floor->material) {
					const auto [older, younger] = std::minmax(one.floor->id, other.floor->id);
					pairs.emplace_back(younger, older);
				}
			}
		}
		return pairs;
	}

	bool ConstructionWorld::canMerge(const Foundation& older, const Foundation& younger, const SiteStates& sites) const {
		if (younger.mergeTarget != kInvalidFoundation || older.mergeTarget != kInvalidFoundation) {
			return younger.mergeTarget == older.id;
		}
		const auto whole = [&](const Foundation& floor) {
			return pendingExtensionOf(floor.id) == kInvalidFoundation && pendingRemovalOf(floor.id) == kInvalidRemoval && !sites.floorOrderedDown(floor);
		};
		return whole(older) && whole(younger) && touchOnceBuilt(older.region(), younger.region());
	}

	bool ConstructionWorld::merge(FoundationId intoId, FoundationId fromId, const SiteStates& sites, Merged& changes, ReplacedWalls& replaced, std::set<SegmentId>& joining) {
		const Foundation&		into = *find(intoId);
		const Foundation&		from = *find(fromId);
		geometry::BooleanResult merged = unionOfWelded(into.region(), from.region());
		if (!merged.ok()) {
			return false;
		}
		const world::Frame frame = structureFrame(into.structure);
		const bool		   extension = from.mergeTarget == intoId;
		for (const WallSegment& wall : segments_) {
			if (wall.hostFoundation != intoId && wall.hostFoundation != fromId) {
				continue;
			}
			const geometry::RegionRings outline = (wall.hostFoundation == intoId ? into : from).region();
			for (const VertexId id : {wall.v0, wall.v1}) {
				Vertex& vertex = *findVertex(id);
				if (const auto corner = cornerFlushAt(outline, vertex.millimeters, halfThicknessMm(wall)); corner && !vertex.formerCorner) {
					vertex.formerCorner = frame.point(*corner);
				}
			}
		}
		changes.floors.push_back({.into = intoId, .from = fromId, .intoEntity = into.entity, .fromEntity = from.entity, .extension = extension});
		if (!extension) {
			WallJoiner(*this, sites, changes, replaced, joining, merged.region).join(intoId, fromId);
		}
		for (WallSegment& segment : segments_) {
			if (segment.hostFoundation == fromId) {
				segment.hostFoundation = intoId;
			}
		}
		const auto holdsWalls = [&](const geometry::RegionRings& outline) {
			return std::ranges::all_of(segments_, [&](const WallSegment& wall) {
				return wall.hostFoundation != intoId ||
					   bandContainedInRing(getVertex(wall.v0)->millimeters, getVertex(wall.v1)->millimeters, halfThicknessMm(wall), outline);
			});
		};
		std::vector<geometry::RegionPolygon> beside;
		for (const Foundation& floor : foundations_) {
			if (floor.structure == into.structure && floor.id != intoId && floor.id != fromId) {
				beside.push_back(floor.region().copy());
			}
		}
		setRegion(*find(intoId), frame, withoutStraightCorners(std::move(merged.region), beside, holdsWalls));
		std::erase_if(foundations_, [fromId](const Foundation& foundation) { return foundation.id == fromId; });
		keepWallsOn(intoId);
		piecesChanged();
		return true;
	}

	void ConstructionWorld::keepWallsOn(FoundationId floor) {
		const geometry::RegionRings outline = find(floor)->region();
		const auto					offFloor = [&](const WallSegment& wall) {
			   return !bandContainedInRing(getVertex(wall.v0)->millimeters, getVertex(wall.v1)->millimeters, halfThicknessMm(wall), outline);
		};
		// A step for each end of a wall, the two smallest first.
		static const std::vector<std::pair<Vec2i64, Vec2i64>> shifts = [] {
			std::vector<std::pair<Vec2i64, Vec2i64>> every;
			for (const Vec2i64& startStep : smallSteps()) {
				for (const Vec2i64& endStep : smallSteps()) {
					every.emplace_back(startStep, endStep);
				}
			}
			std::ranges::stable_sort(every, {}, [](const auto& shift) {
				const auto& [first, second] = shift;
				return first.x * first.x + first.y * first.y + second.x * second.x + second.y * second.y;
			});
			return every;
		}();
		for (const WallSegment& wall : segments_) {
			if (wall.hostFoundation != floor || !offFloor(wall)) {
				continue;
			}
			Vertex&		  start = *findVertex(wall.v0);
			Vertex&		  end = *findVertex(wall.v1);
			const Vec2i64 startAt = start.millimeters;
			const Vec2i64 endAt = end.millimeters;
			const auto	  othersOff = [&] {
				 return std::ranges::count_if(segments_, [&](const WallSegment& other) {
					 const bool meets = other.v0 == start.id || other.v1 == start.id || other.v0 == end.id || other.v1 == end.id;
					 return other.id != wall.id && other.hostFoundation == floor && meets && offFloor(other);
				 });
			};
			const auto before = othersOff();
			const bool found = std::ranges::any_of(shifts, [&](const auto& shift) {
				start.millimeters = startAt + shift.first;
				end.millimeters = endAt + shift.second;
				return !offFloor(wall) && othersOff() <= before;
			});
			if (!found) {
				start.millimeters = startAt;
				end.millimeters = endAt;
				continue;
			}
			const world::Frame& frame = structureFrame(wall.structure);
			start.point = frame.point(start.millimeters);
			end.point = frame.point(end.millimeters);
		}
	}

	SegmentId ConstructionWorld::ranInto(SegmentId wall, const std::vector<SegmentId>& links, const ReplacedWalls& replaced) const {
		std::vector<SegmentId> named{wall};
		while (!named.empty()) {
			const auto gone = replaced.find(named.back());
			named.pop_back();
			if (gone == replaced.end()) {
				continue;
			}
			if (std::ranges::find(links, gone->first) != links.end()) {
				return standsFor(gone->first, gone->second.middle, replaced);
			}
			named.insert(named.end(), gone->second.by.begin(), gone->second.by.end());
		}
		return kInvalidSegment;
	}

	Merged ConstructionWorld::mergeTouching(const SiteStates& sites) {
		Merged				changes;
		ReplacedWalls		replaced;
		std::set<SegmentId> joining;
		// Every pair is found before the first merge, which makes no two touch that did not: the one that goes hands its
		// neighbours to the one that stays.
		std::vector<std::pair<FoundationId, FoundationId>> waiting = builtSideBySide();
		while (!waiting.empty()) {
			const auto [younger, older] = waiting.front();
			if (!canMerge(*find(older), *find(younger), sites)) {
				waiting.erase(waiting.begin());
				continue;
			}
			// Worked in a copy of what stands together there, so that the rest of the colony costs nothing.
			const std::set<FoundationId>					   together = withFloorsMeeting({older}, foundations_.size());
			std::vector<std::pair<FoundationId, FoundationId>> pairs;
			// A pair is only near by its boxes, so one with a floor outside is no pair: that floor touches none of these.
			std::erase_if(waiting, [&](const auto& pair) {
				const bool first = together.contains(pair.first);
				const bool second = together.contains(pair.second);
				if (first && second) {
					pairs.push_back(pair);
				}
				return first || second;
			});
			ConstructionWorld part = excerpt(together);
			const std::size_t before = changes.floors.size();
			part.mergeAll(std::move(pairs), sites, changes, replaced, joining);
			if (changes.floors.size() > before) {
				putBack(std::move(part), together);
			}
		}
		WallJoiner joints(*this, sites, changes, replaced, joining, {});
		joints.buildLinks();
		joints.straighten();
		for (const auto& [gone, by] : replaced) {
			if (const SegmentId stands = standsFor(gone, by.middle, replaced); stands != kInvalidSegment) {
				changes.replacedWalls.emplace_back(gone, stands);
			}
		}
		// Only now: a later join may have moved or split the one put in, or built it.
		for (WallHandover& handover : changes.handovers) {
			if (handover.reason == WallHandover::Reason::PutInAfresh) {
				handover.afresh = standsFor(handover.gone, replaced.at(handover.gone).middle, replaced, [&changes](const WallSegment& wall) {
					return std::ranges::find(changes.links, wall.id) != changes.links.end();
				});
				const WallSegment* afresh = getSegment(handover.afresh);
				if (afresh == nullptr) {
					// The one put in may be one wall with an older since, which it ran on into.
					afresh = getSegment(ranInto(handover.gone, changes.links, replaced));
					if (afresh != nullptr) {
						handover.reason = WallHandover::Reason::RunsOn;
						handover.into = afresh->entity != ecs::kInvalidEntity ? afresh->entity : afresh->splitFrom;
					}
				}
				handover.intoBuilt = afresh != nullptr && isBuilt(*afresh);
			}
		}
		return changes;
	}

	std::set<FoundationId> ConstructionWorld::withFloorsMeeting(std::set<FoundationId> floors, std::size_t steps) const {
		std::vector<FoundationId> newest(floors.begin(), floors.end());
		for (std::size_t step = 0; step < steps && !newest.empty(); ++step) {
			for (const FoundationId id : std::exchange(newest, {})) {
				const Foundation& floor = *find(id);
				for (const Foundation& other : foundations_) {
					if (other.structure == floor.structure && !floors.contains(other.id) &&
						gapBetweenBoxes(floor.ringMillimeters, other.ringMillimeters) <= kBuiltTouchMm &&
						bandsCloserThan(floor.region(), other.region(), kBuiltTouchMm + 1)) {
						floors.insert(other.id);
						newest.push_back(other.id);
					}
				}
			}
		}
		return floors;
	}

	ConstructionWorld ConstructionWorld::partNear(const world::Frame& frame, const geometry::Ring& chain, FoundationId host) const {
		std::set<FoundationId> floors;
		for (const Foundation* floor : floorsNear(frame, chain)) {
			floors.insert(floor->id);
		}
		if (find(host) != nullptr) {
			floors.insert(host);
		}
		return excerpt(withFloorsMeeting(std::move(floors), 2));
	}

	ConstructionWorld ConstructionWorld::excerpt(const std::set<FoundationId>& floors) const {
		ConstructionWorld part;
		part.structures_ = structures_;
		part.nextStructureId_ = nextStructureId_;
		part.nextFoundationId_ = nextFoundationId_;
		part.nextRemovalId_ = nextRemovalId_;
		part.nextVertexId_ = nextVertexId_;
		part.nextSegmentId_ = nextSegmentId_;
		part.nextOpeningId_ = nextOpeningId_;
		part.version_ = version_;
		part.doorSettingVersion_ = doorSettingVersion_;
		std::ranges::copy_if(foundations_, std::back_inserter(part.foundations_), [&](const Foundation& floor) { return floors.contains(floor.id); });
		std::ranges::copy_if(removals_, std::back_inserter(part.removals_), [&](const FloorRemoval& removal) { return floors.contains(removal.target); });
		std::ranges::copy_if(segments_, std::back_inserter(part.segments_), [&](const WallSegment& wall) {
			return wall.hostFoundation == kInvalidFoundation || floors.contains(wall.hostFoundation);
		});
		std::set<VertexId> ends;
		for (const WallSegment& wall : part.segments_) {
			ends.insert({wall.v0, wall.v1});
		}
		for (const VertexId end : ends) {
			Vertex& vertex = part.vertices_.emplace_back(*getVertex(end));
			std::erase_if(vertex.segments, [&part](SegmentId wall) { return part.getSegment(wall) == nullptr; });
		}
		std::ranges::copy_if(openings_, std::back_inserter(part.openings_), [&part](const Opening& opening) { return part.getSegment(opening.segment) != nullptr; });
		part.piecesChanged();
		return part;
	}

	void ConstructionWorld::putBack(ConstructionWorld part, const std::set<FoundationId>& floors) {
		std::set<SegmentId> walls;
		std::set<VertexId>	ends;
		for (const WallSegment& wall : segments_) {
			if (wall.hostFoundation == kInvalidFoundation || floors.contains(wall.hostFoundation)) {
				walls.insert(wall.id);
				ends.insert({wall.v0, wall.v1});
			}
		}
		const auto give = [](auto& stored, auto& pieces, const auto& taken) {
			std::erase_if(stored, taken);
			const auto kept = static_cast<std::ptrdiff_t>(stored.size());
			std::ranges::move(pieces, std::back_inserter(stored));
			std::ranges::inplace_merge(stored, stored.begin() + kept, {}, [](const auto& piece) { return piece.id; });
		};
		give(foundations_, part.foundations_, [&](const Foundation& floor) { return floors.contains(floor.id); });
		give(removals_, part.removals_, [&](const FloorRemoval& removal) { return floors.contains(removal.target); });
		give(openings_, part.openings_, [&](const Opening& opening) { return walls.contains(opening.segment); });
		give(segments_, part.segments_, [&](const WallSegment& wall) { return walls.contains(wall.id); });
		give(vertices_, part.vertices_, [&](const Vertex& vertex) { return ends.contains(vertex.id); });
		nextVertexId_ = part.nextVertexId_;
		nextSegmentId_ = part.nextSegmentId_;
		piecesChanged();
	}

	void ConstructionWorld::mergeAll(
		std::vector<std::pair<FoundationId, FoundationId>> pairs, const SiteStates& sites, Merged& changes, ReplacedWalls& replaced, std::set<SegmentId>& joining
	) {
		// What closes the seams between them, and where.
		struct Closed {
			SeamClosure closure;
			Vec2i64		at;
			Vec2i64		partnerAt;
		};
		const StructureId	structure = foundations_.front().structure;
		std::vector<Closed> closed;
		// Those of the walls standing by themselves too: an end with a planned wall at it closes nothing among them all.
		for (const SeamWalls which : {SeamWalls::Built, SeamWalls::Every}) {
			for (SeamClosure& closure : seamClosures(*this, *structureOfFoundation(foundations_.front().id), which)) {
				if (closure.shape != SeamClosureShape::BackToBack && !closure.links.empty()) {
					const Vec2i64	at = getVertex(closure.end)->millimeters;
					const SeamLink& across = closure.links.front();
					const Vec2i64	partnerAt = distanceBetween(across.from, at) > distanceBetween(across.to, at) ? across.from : across.to;
					closed.push_back({std::move(closure), at, partnerAt});
				}
			}
		}
		// Merges the first of `pairs` that can be and that `holds` takes; false when there is none.
		const auto mergeOne = [&](const auto& holds) {
			std::ranges::sort(pairs);
			const auto repeats = std::ranges::unique(pairs);
			pairs.erase(repeats.begin(), repeats.end());
			// Over a copy: a merge undone puts `pairs` back as it was.
			const auto candidates = pairs;
			const auto merged = std::ranges::find_if(candidates, [&](const auto& pair) {
				const auto [younger, older] = pair;
				return canMerge(*find(older), *find(younger), sites) && holds([&, younger, older] {
						   if (!merge(older, younger, sites, changes, replaced, joining)) {
							   return false;
						   }
						   WallJoiner joints(*this, sites, changes, replaced, joining, {});
						   for (const Closed& seam : closed) {
							   joints.joinAgain(seam.closure, seam.at, seam.partnerAt);
						   }
						   joints.buildLinks();
						   return true;
					   });
			});
			if (merged == candidates.end()) {
				return false;
			}
			const FloorMerge& last = changes.floors.back();
			for (auto& [younger, older] : pairs) {
				younger = younger == last.from ? last.into : younger;
				older = older == last.from ? last.into : older;
				if (younger < older) {
					std::swap(younger, older);
				}
			}
			std::erase_if(pairs, [](const auto& pair) { return pair.first == pair.second; });
			return true;
		};
		// Makes a change and keeps it only if `holds` finds nothing lost by it.
		const auto kept = [&](const auto& change, const auto& holds) {
			const auto before = std::tuple(*this, changes, replaced, joining, pairs);
			if (!change()) {
				return false;
			}
			if (holds(std::get<0>(before))) {
				return true;
			}
			std::tie(*this, changes, replaced, joining, pairs) = before;
			return false;
		};
		const auto sound = [&](const ConstructionWorld& before) { return mergeLosesNothing(before, *this, structure); };
		// All of them at once: two joined can leave a gap that the next one's walls close. Where that isn't sound, whichever
		// two are.
		const auto all = [&] {
			while (mergeOne([](const auto& join) { return join(); })) {}
			return true;
		};
		if (!kept(all, sound)) {
			const auto oneByOne = [&](const auto& join) {
				return kept(join, [&](const ConstructionWorld& before) { return changes.floors.back().extension || sound(before); });
			};
			while (mergeOne(oneByOne)) {}
		}
		// Two that have no one outline are as much two as those whose walls won't join.
		for (const auto& [younger, older] : pairs) {
			if (canMerge(*find(older), *find(younger), sites)) {
				changes.keptApart.emplace_back(older, younger);
			}
		}
	}

	std::set<FoundationId> ConstructionWorld::partnersTouching(const std::vector<FoundationId>& about) const {
		std::set<FoundationId> near;
		for (const FoundationId id : about) {
			const Foundation* floor = find(id);
			if (floor == nullptr) {
				continue;
			}
			near.insert(id);
			for (const Foundation& other : foundations_) {
				if (other.structure == floor->structure && geometry::regionsTouch(floor->region(), other.region(), kFoundationTouchToleranceMm)) {
					near.insert(other.id);
				}
			}
		}
		return near;
	}

	bool ConstructionWorld::joinsWhole(const std::vector<FoundationId>& about) const {
		const std::set<FoundationId> near = partnersTouching(about);
		if (near.size() < 2) {
			return true;
		}
		ConstructionWorld built = excerpt(near);
		// A part waiting to be removed is gone by the time its floor can merge, with the walls on it.
		for (const FloorRemoval& removal : std::exchange(built.removals_, {})) {
			for (const SegmentId wall : wallsOutsideOutline(built, removal.target, structureFrame(removal.structure), removal.outlineRegion())) {
				built.removeSegment(wall);
			}
			setRegion(*built.find(removal.target), structureFrame(removal.structure), removal.outlineRegion().copy());
		}
		for (Foundation& floor : built.foundations_) {
			floor.state = FoundationState::Built;
		}
		for (WallSegment& wall : built.segments_) {
			wall.state = FoundationState::Built;
		}
		built.piecesChanged();
		return built.mergeTouching({}).keptApart.empty();
	}

	SegmentId ConstructionWorld::standsFor(
		SegmentId wall, const Vec2i64& place, const ReplacedWalls& replaced, const std::function<bool(const WallSegment&)>& counts
	) const {
		std::vector<SegmentId> named{wall};
		SegmentId			   nearest = kInvalidSegment;
		double				   least = std::numeric_limits<double>::max();
		while (!named.empty()) {
			const SegmentId id = named.back();
			named.pop_back();
			if (const auto further = replaced.find(id); further != replaced.end()) {
				named.insert(named.end(), further->second.by.begin(), further->second.by.end());
			} else if (const WallSegment* standing = getSegment(id); standing != nullptr && counts(*standing)) {
				const Vec2i64& start = getVertex(standing->v0)->millimeters;
				const Vec2i64& end = getVertex(standing->v1)->millimeters;
				const Line	   line(start, end);
				const double   along = std::clamp(line.along(place), 0.0, distanceBetween(start, end));
				if (const double off = distanceBetween(place, line.at(along)); off < least || (off == least && id < nearest)) {
					least = off;
					nearest = id;
				}
			}
		}
		return nearest;
	}

	std::optional<ConstructionWorld::MovedPieces> ConstructionWorld::piecesMoved(StructureId from, StructureId into) const {
		const world::Frame& source = structureFrame(from);
		const world::Frame& target = structureFrame(into);
		MovedPieces			pieces;
		bool				fits = true;
		const auto			outerOf = [](const geometry::RegionRings& moved) -> const geometry::Ring& { return moved.outer(); };
		const auto			take = [&](const auto& stored, auto& out, const auto& pointsOf) {
			 for (const auto& piece : stored) {
				 if (!fits || piece.structure != from) {
					 continue;
				 }
				 auto there = movedToFrame(source, target, pointsOf(piece));
				 fits = there && withinStructureReach(outerOf(*there));
				 if (fits) {
					 out.push_back(std::move(*there));
				 }
			 }
		};
		take(foundations_, pieces.floors, [](const Foundation& foundation) { return foundation.region(); });
		take(removals_, pieces.removed, [](const FloorRemoval& removal) { return removal.pieceRegion(); });
		take(removals_, pieces.left, [](const FloorRemoval& removal) { return removal.outlineRegion(); });
		take(segments_, pieces.lines, [](const WallSegment& wall) { return geometry::Ring{wall.lineStart, wall.lineEnd}; });
		take(vertices_, pieces.corners, [](const Vertex& vertex) { return geometry::Ring{vertex.millimeters}; });
		return fits ? std::optional(std::move(pieces)) : std::nullopt;
	}

	void ConstructionWorld::moveStructure(StructureId from, StructureId into) {
		MovedPieces		   pieces = *piecesMoved(from, into);
		const world::Frame source = structureFrame(from);
		const world::Frame target = structureFrame(into);
		const auto		   give = [&](auto& stored, auto& moved, const auto& put) {
			auto next = moved.begin();
			for (auto& piece : stored) {
				if (piece.structure == from) {
					put(piece, std::move(*next++));
				}
			}
		};
		auto left = pieces.left.begin();
		give(removals_, pieces.removed, [&](FloorRemoval& removal, geometry::RegionPolygon piece) {
			removal.structure = into;
			setRemoval(removal, target, std::move(piece), std::move(*left++));
		});
		std::vector<FoundationId> moved;
		give(foundations_, pieces.floors, [&](Foundation& foundation, geometry::RegionPolygon region) {
			moved.push_back(foundation.id);
			foundation.structure = into;
			setRegion(foundation, target, std::move(region));
			foundation.floorDirection = floorDirectionIn(source, target, foundation.floorDirection);
		});
		give(segments_, pieces.lines, [&](WallSegment& wall, const geometry::Ring& points) {
			wall.structure = into;
			wall.lineStart = points.front();
			wall.lineEnd = points.back();
		});
		give(vertices_, pieces.corners, [&](Vertex& vertex, const geometry::Ring& points) {
			vertex.structure = into;
			vertex.millimeters = points.front();
			vertex.point = target.point(vertex.millimeters);
		});
		std::erase_if(structures_, [from](const Structure& structure) { return structure.id == from; });
		for (const FoundationId floor : moved) {
			keepWallsOn(floor);
		}
	}

	std::vector<const Foundation*> ConstructionWorld::floorsNear(const world::Frame& frame, const geometry::Ring& ring) const {
		constexpr double kSpareMeters = 1.0;
		Vec2i64			 low = ring.front();
		Vec2i64			 high = low;
		for (const Vec2i64& corner : ring) {
			low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
			high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
		}
		std::vector<const Foundation*> near;
		visitPiecesNear(
			frame.point(Vec2i64{std::midpoint(low.x, high.x), std::midpoint(low.y, high.y)}),
			distanceBetween(low, high) / 2.0 / static_cast<double>(geometry::kMillimetersPerMeter) + kSpareMeters,
			[&near](const Foundation* floor, const WallSegment* /*wall*/) {
				if (floor != nullptr) {
					near.push_back(floor);
				}
				return false;
			}
		);
		std::ranges::sort(near, {}, &Foundation::id);
		return near;
	}

	std::optional<ConstructionWorld::Berth>
	ConstructionWorld::berthOf(const world::Frame& frame, const geometry::RegionRings& floor, FoundationId of) const {
		std::set<StructureId> touched;
		if (const Foundation* own = find(of)) {
			touched.insert(own->structure);
		}
		for (const Foundation* other : floorsNear(frame, floor.outer())) {
			if (touched.contains(other->structure)) {
				continue;
			}
			const std::optional<geometry::RegionPolygon> beside = inFrame(frame, *this, *other);
			if (beside && bandsCloserThan(floor, *beside, kFoundationTouchToleranceMm + 1)) {
				touched.insert(other->structure);
			}
		}
		if (touched.empty()) {
			return berthNear(frame, floor);
		}
		const StructureId	 into = *touched.begin();
		std::optional<Berth> berth = berthIn(into, frame, floor);
		touched.erase(into);
		if (!berth || !std::ranges::all_of(touched, [&](StructureId other) { return piecesMoved(other, into).has_value(); })) {
			return std::nullopt;
		}
		berth->gathered.assign(touched.begin(), touched.end());
		return berth;
	}

	geometry::Ring ConstructionWorld::fitted(const world::Frame& frame, geometry::Ring ring, FoundationId of) const {
		const auto within = [](const Vec2i64& first, const Vec2i64& second) { return distanceBetween(first, second) <= kFloorGapClosedMm; };
		std::vector<geometry::RegionPolygon> neighbours;
		for (const Foundation* floor : floorsNear(frame, ring)) {
			const bool							   own = floor->id == of || (of != kInvalidFoundation && floor->mergeTarget == of);
			std::optional<geometry::RegionPolygon> found = own ? std::nullopt : inFrame(frame, *this, *floor);
			if (!found) {
				continue;
			}
			const geometry::RegionRings other = *found;
			for (Vec2i64& corner : ring) {
				const Vec2i64* nearest = nullptr;
				for (const geometry::Ring& outline : other) {
					for (const Vec2i64& point : outline) {
						if (nearest == nullptr || distanceBetween(corner, point) < distanceBetween(corner, *nearest)) {
							nearest = &point;
						}
					}
				}
				if (within(corner, *nearest)) {
					corner = *nearest;
					continue;
				}
				if (geometry::vertexTouchesRegion(corner, other, kFoundationTouchToleranceMm)) {
					continue;
				}
				const auto ontoEdge = [&corner](const geometry::Ring& outline) {
					for (std::size_t edge = 0; edge < outline.size(); ++edge) {
						const Vec2i64& start = outline[edge];
						const Vec2i64& end = outline[(edge + 1) % outline.size()];
						if (geometry::withinDistanceOfSegment(corner, start, end, kFloorGapClosedMm)) {
							const Line line(start, end);
							corner = line.at(line.along(corner));
							return true;
						}
					}
					return false;
				};
				static_cast<void>(std::ranges::any_of(other.begin(), other.end(), ontoEdge));
			}
			neighbours.push_back(std::move(*found));
		}

		// The corners beside an edge as it is drawn. The one farthest off is taken into the outline first and bends the edge,
		// which may bring others onto it or leave one that touched it off it, so the rest are measured again.
		std::vector<Vec2i64> beside;
		for (const geometry::RegionPolygon& neighbour : neighbours) {
			for (const geometry::Ring& outline : geometry::RegionRings(neighbour)) {
				std::ranges::copy_if(outline, std::back_inserter(beside), [&ring](const Vec2i64& point) {
					return geometry::vertexTouchesRing(point, ring, kFloorGapClosedMm);
				});
			}
		}
		while (true) {
			std::erase_if(beside, [&](const Vec2i64& point) {
				return std::ranges::any_of(ring, [&](const Vec2i64& corner) { return within(corner, point); });
			});
			const Vec2i64* farthest = nullptr;
			std::size_t	   bends = 0;
			double		   farthestOff = 0.0;
			for (const Vec2i64& point : beside) {
				if (geometry::vertexTouchesRing(point, ring, kFoundationTouchToleranceMm)) {
					continue;
				}
				std::size_t nearest = 0;
				double		off = std::numeric_limits<double>::max();
				for (std::size_t edge = 0; edge < ring.size(); ++edge) {
					if (const double away = geometry::distanceToSegment(point, ring[edge], ring[(edge + 1) % ring.size()]); away < off) {
						nearest = edge;
						off = away;
					}
				}
				// Two as far off are told apart by where they are, never by which floor was placed first.
				if (farthest == nullptr || std::tie(off, point.x, point.y) > std::tie(farthestOff, farthest->x, farthest->y)) {
					farthest = &point;
					bends = nearest;
					farthestOff = off;
				}
			}
			if (farthest == nullptr) {
				return ring;
			}
			ring.insert(ring.begin() + static_cast<std::ptrdiff_t>(bends) + 1, *farthest);
		}
	}

	geometry::Ring ConstructionWorld::fittedRectangle(const world::Frame& frame, geometry::Ring ring, bool turns) const {
		std::vector<geometry::Ring> neighbours;
		for (const Foundation* floor : floorsNear(frame, ring)) {
			if (std::optional<geometry::RegionPolygon> other = inFrame(frame, *this, *floor)) {
				neighbours.push_back(std::move(other->outer));
				std::ranges::move(other->holes, std::back_inserter(neighbours));
			}
		}
		return laidAlong(slidOnto(ring, turnBeside(ring, neighbours, turns), neighbours), neighbours);
	}

	JoinedOutline ConstructionWorld::joinedOutline(
		const world::Frame& frame, const geometry::RegionRings& region, const std::string& material, FoundationId of
	) const {
		// The floors not yet part of the outline that come near it, as they will be: a part waiting to be removed is gone by
		// the time its floor can merge.
		std::set<FoundationId> taken{of};
		const auto			   othersNear = [&](const geometry::Ring& outline) {
			std::vector<std::pair<FoundationId, geometry::RegionPolygon>> others;
			for (const Foundation* floor : floorsNear(frame, outline)) {
				if (taken.contains(floor->id) || floor->material != material) {
					continue;
				}
				const FloorRemoval* removal = getRemoval(pendingRemovalOf(floor->id));
				if (removal == nullptr) {
					if (std::optional<geometry::RegionPolygon> other = inFrame(frame, *this, *floor)) {
						others.emplace_back(floor->id, std::move(*other));
					}
				} else if (std::optional<RemovalInFrame> left = inFrame(frame, *this, *removal)) {
					others.emplace_back(floor->id, std::move(left->outline));
				}
			}
			return others;
		};
		JoinedOutline joined{.region = region.copy()};
		geometry::ensureCounterClockwise(joined.region.outer);
		// One that would meet the outline at a corner a later one stands on waits for that one, as the built floors do.
		for (bool grew = true; grew;) {
			grew = false;
			joined.noOneOutline = false;
			const auto							 others = othersNear(joined.region.outer);
			std::vector<geometry::RegionPolygon> beside;
			for (const auto& [floor, other] : others) {
				beside.push_back(other);
			}
			for (const auto& [floor, other] : others) {
				if (!geometry::regionsTouch(joined.region, other, kFoundationTouchToleranceMm)) {
					continue;
				}
				geometry::BooleanResult merged = unionOfTouching(joined.region, other, beside);
				if (!merged.ok()) {
					joined.noOneOutline = joined.noOneOutline || merged.status == geometry::BooleanStatus::PinchVertex;
					continue;
				}
				joined.region = std::move(merged.region);
				joined.withOthers = true;
				joined.others.push_back(floor);
				grew = true;
				taken.insert(floor);
			}
		}
		return joined;
	}

} // namespace construction
