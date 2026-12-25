#include "SeenGround.h"

#include "../core/IntegerDivision.h"
#include "../predicates/Predicates.h"
#include "SnappedOutline.h"
#include "Spots.h"

#include <math/DeterministicMath.h>

#include <glm/common.hpp>
#include <glm/ext/vector_int3_sized.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <tuple>

namespace geometry::globe {

	namespace det_math = foundation::det_math;

	namespace {

		constexpr auto kMillimeters = static_cast<double>(kMillimetersPerMeter);

		std::vector<Place> placesOf(const Frame& frame, std::span<const Vec2i64> ring) {
			std::vector<Place> places;
			places.reserve(ring.size());
			std::ranges::transform(ring, std::back_inserter(places), [&](const Vec2i64& point) { return frame.toPlace(point); });
			return places;
		}

		bool turnsOneWay(const Ring& ring) {
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const Vec2i64& next = ring[(corner + 1) % ring.size()];
				if (orientation(ring[corner], next, ring[(corner + 2) % ring.size()]) == Orientation::Clockwise) {
					return false;
				}
			}
			return true;
		}

		// Where the line from zero along `way` meets an edge, from 0 to 1 along it: once for a crossing, and at both of the
		// edge's ends for one that runs along it.
		void meetings(const glm::dvec2& way, const glm::dvec2& start, const glm::dvec2& end, std::vector<double>& out) {
			const auto cross = [](const glm::dvec2& first, const glm::dvec2& second) {
				return first.x * second.y - first.y * second.x;
			};
			const glm::dvec2 edge = end - start;
			const double	 turn = cross(way, edge);
			const double	 squared = glm::dot(way, way);
			// Less than 2 mm aside at both ends, it runs along: any crossing is then between them.
			const double startAside = cross(way, start);
			const double endAside = cross(way, end);
			if (constexpr double kAside = 2.0; std::max(std::abs(startAside), std::abs(endAside)) <= kAside * std::sqrt(squared)) {
				for (const glm::dvec2& at : {start, end}) {
					const double along = glm::dot(at, way) / squared;
					if (along > 0.0 && along < 1.0) {
						out.push_back(along);
					}
				}
				return;
			}
			if ((startAside > 0.0 && endAside > 0.0) || (startAside < 0.0 && endAside < 0.0)) {
				return;
			}
			const double along = cross(start, edge) / turn;
			if (along > 0.0 && along < 1.0) {
				out.push_back(along);
			}
		}

		// Seen ground and shapes that wait, flat in one frame in millimetres round an outline, for asking whether they hold it
		// together. No mesh is made of them: an outline is held when no edge of what is seen has unseen ground beyond it inside
		// the outline.
		class SeenTogether {
		  public:
			// Holds every edge that can matter to the outline.
			static constexpr std::int64_t kReachMillimeters = 16;

			SeenTogether(const Planet& planet, const PatchableMesh& ground, std::span<const Place> corners)
				: ground(ground),
				  frame(planet, middleOf(planet, corners)),
				  outline(flatOf(corners)) {}

			void addGround(std::span<const Segment> segments) {
				for (const Segment& segment : segments) {
					// Its left seen from above is right by the flat tests, so what isn't seen is where addEdge takes it to be.
					addEdge(flat(segment.start), flat(segment.end));
				}
			}

			void addWaiting(const SeenShape& shape) {
				const FlatRing& ring = shapes.emplace_back(flatOf(placesOf(shape.frame, shape.outline)));
				for (std::size_t corner = 0; corner < ring.corners.size(); ++corner) {
					addEdge(ring.next(corner), ring.corners[corner]);
				}
			}

			bool holdOutline() const {
				for (const FlatLine& edge : edges) {
					const double length = glm::distance(edge.from, edge.to);
					for (const auto& [first, last] : deepStretches(edge)) {
						if (length > 0.0 && isOpen(edge, first * length, last * length)) {
							return false;
						}
					}
				}
				return isSeenInside();
			}

		  private:
			// A gap less wide than this between two seen parts isn't noticed: edges are a millimetre or two from where they were
			// drawn, so two that meet can lie that far apart.
			static constexpr double kGapMillimeters = 3.0;
			static constexpr double kShortestGap = 4.0;

			struct FlatRing {
				std::vector<glm::dvec2> corners;
				glm::dvec2				low;
				glm::dvec2				high;

				const glm::dvec2& next(std::size_t corner) const { return corners[corner + 1 == corners.size() ? 0 : corner + 1]; }

				bool boxMeets(const glm::dvec2& otherLow, const glm::dvec2& otherHigh) const {
					return low.x <= otherHigh.x && otherLow.x <= high.x && low.y <= otherHigh.y && otherLow.y <= high.y;
				}

				bool holds(const glm::dvec2& spot) const {
					if (!boxMeets(spot, spot)) {
						return false;
					}
					bool inside = false;
					for (std::size_t corner = 0; corner < corners.size(); ++corner) {
						const glm::dvec2& from = corners[corner];
						const glm::dvec2& to = next(corner);
						if ((from.y > spot.y) != (to.y > spot.y) &&
							spot.x < from.x + (to.x - from.x) * (spot.y - from.y) / (to.y - from.y)) {
							inside = !inside;
						}
					}
					return inside;
				}
			};

			static Place middleOf(const Planet& planet, std::span<const Place> corners) {
				glm::dvec3 sum(0.0);
				for (const Place& corner : corners) {
					sum += glm::dvec3(directionOf(corner));
				}
				return placeToward(planet, sum);
			}

			glm::dvec2 flat(const Place& place) const { return frame.toMeters(place) * kMillimeters; }

			FlatRing flatOf(std::span<const Place> places) const {
				FlatRing ring;
				ring.corners.reserve(places.size());
				std::ranges::transform(places, std::back_inserter(ring.corners), [this](const Place& place) { return flat(place); });
				ring.low = ring.high = ring.corners.front();
				for (const glm::dvec2& corner : ring.corners) {
					ring.low = glm::min(ring.low, corner);
					ring.high = glm::max(ring.high, corner);
				}
				return ring;
			}

			// Seen on the right by the flat tests' turn from `from` to `to`.
			void addEdge(const glm::dvec2& from, const glm::dvec2& to) {
				constexpr glm::dvec2 kReach(static_cast<double>(kReachMillimeters));
				if (outline.boxMeets(glm::min(from, to) - kReach, glm::max(from, to) + kReach)) {
					edges.push_back({from, to});
				}
			}

			bool isSeen(const glm::dvec2& spot) const {
				return std::ranges::any_of(shapes, [&](const FlatRing& shape) { return shape.holds(spot); }) ||
					   ground.locate(frame.toPlace(spot / kMillimeters)) >= 0;
			}

			// The parts of a line, from 0 to 1 along it, inside the outline and further from its edge than the strip that may be
			// missing.
			std::vector<std::pair<double, double>> deepStretches(const FlatLine& line) const {
				constexpr double					   kSlack = PatchableMesh::kCoverSlackMillimeters;
				std::vector<std::pair<double, double>> deep;
				const glm::dvec2					   low = glm::min(line.from, line.to) - kSlack;
				const glm::dvec2					   high = glm::max(line.from, line.to) + kSlack;
				if (!outline.boxMeets(low, high)) {
					return deep;
				}
				std::vector<std::pair<double, double>> shallow;
				for (std::size_t corner = 0; corner < outline.corners.size(); ++corner) {
					const FlatLine	 side{outline.corners[corner], outline.next(corner)};
					const glm::dvec2 sideLow = glm::min(side.from, side.to);
					const glm::dvec2 sideHigh = glm::max(side.from, side.to);
					if (sideLow.x > high.x || sideHigh.x < low.x || sideLow.y > high.y || sideHigh.y < low.y) {
						continue;
					}
					if (const auto stretch = stretchNear(line, side, kSlack); stretch.first <= stretch.second) {
						shallow.push_back(stretch);
					}
				}
				shallow.emplace_back(1.0, 1.0);
				std::ranges::sort(shallow);
				double reached = 0.0;
				for (const auto& [first, last] : shallow) {
					if (first > reached && outline.holds(line.from + (line.to - line.from) * ((reached + first) / 2.0))) {
						deep.emplace_back(reached, first);
					}
					reached = std::max(reached, last);
				}
				return deep;
			}

			// Whether what is seen ends at a part of an edge: just beyond it, there is a stretch that isn't seen. What is only a gap
			// where two seen parts meet has more of it beyond, or to both sides.
			bool isOpen(const FlatLine& edge, double first, double last) const {
				const glm::dvec2	along = glm::normalize(edge.to - edge.from);
				const glm::dvec2	beyond = glm::dvec2(-along.y, along.x) * kGapMillimeters;
				const glm::dvec2	start = edge.from + beyond + along * (first - kShortestGap);
				const double		length = last - first + 2.0 * kShortestGap;
				const glm::dvec2	way = along * length;
				std::vector<double> met{0.0, 1.0};
				for (const FlatLine& other : edges) {
					meetings(way, other.from - start, other.to - start, met);
				}
				std::ranges::sort(met);
				double unseenFrom = 0.0;
				for (std::size_t at = 0; at + 1 < met.size(); ++at) {
					const double from = met[at] * length;
					const double to = met[at + 1] * length;
					if (from == to) {
						continue;
					}
					if (isSeen(start + along * ((from + to) / 2.0))) {
						unseenFrom = to;
					} else if (to - unseenFrom > kShortestGap && to > kShortestGap && unseenFrom < length - kShortestGap) {
						return true;
					}
				}
				return false;
			}

			// For an outline no open edge runs through, so that each part of it between two necks too narrow to count is all seen,
			// but for gaps, or not at all. Every such part has some of itself a little way in from an edge.
			bool isSeenInside() const {
				constexpr double kIn = PatchableMesh::kCoverSlackMillimeters + 1.0;
				bool			 any = false;
				for (std::size_t corner = 0; corner < outline.corners.size(); ++corner) {
					const FlatLine side{outline.corners[corner], outline.next(corner)};
					if (side.from == side.to) {
						continue;
					}
					const glm::dvec2 along = glm::normalize(side.to - side.from);
					for (const glm::dvec2& in : {glm::dvec2(-along.y, along.x), glm::dvec2(along.y, -along.x)}) {
						const FlatLine line{side.from + in * kIn, side.to + in * kIn};
						for (const auto& [first, last] : deepStretches(line)) {
							any = true;
							if (!isSeenNear(line, first, last, in)) {
								return false;
							}
						}
					}
				}
				return any;
			}

			// Whether any of a few spots on a stretch, or further in from it, is seen: one alone can fall in a gap.
			bool isSeenNear(const FlatLine& line, double first, double last, const glm::dvec2& in) const {
				const glm::dvec2 from = line.from + (line.to - line.from) * first;
				const glm::dvec2 to = line.from + (line.to - line.from) * last;
				for (const double share : {0.5, 0.25, 0.75}) {
					const glm::dvec2 spot = from + (to - from) * share;
					if (isSeen(spot)) {
						return true;
					}
					const FlatLine inward{spot, spot + in * (kGapMillimeters + 1.0)};
					if (const auto deep = deepStretches(inward);
						!deep.empty() && deep.front() == std::pair(0.0, 1.0) && isSeen(inward.to)) {
						return true;
					}
				}
				return false;
			}

			const PatchableMesh&  ground;
			Frame				  frame;
			FlatRing			  outline;
			std::vector<FlatRing> shapes;
			std::vector<FlatLine> edges;
		};

		// The cells of a box that the planet's surface passes through, one column of them after another: the rest of a wide box
		// is above the ground or under it.
		template <typename Visit>
		void forEachCellOnGround(const Planet& planet, const SpaceBox& box, const Visit& visit) {
			constexpr auto kCell = static_cast<double>(SeenGround::kCellMillimeters);
			const auto	   cellOf = [](double at) {
				return static_cast<std::int64_t>(std::floor(at / kCell));
			};
			const auto radius = static_cast<double>(planet.radiusMillimeters());
			// The least and the most of a square of what lies between two numbers.
			const auto squares = [](double low, double high) {
				const double most = std::max(low * low, high * high);
				return std::pair(low <= 0.0 && high >= 0.0 ? 0.0 : std::min(low * low, high * high), most);
			};
			const glm::dvec3 low(box.low);
			const glm::dvec3 high(box.high);
			for (std::int64_t y = cellOf(low.y); y <= cellOf(high.y); ++y) {
				const auto [leastY, mostY] =
					squares(std::max(low.y, static_cast<double>(y) * kCell), std::min(high.y, static_cast<double>(y + 1) * kCell));
				for (std::int64_t x = cellOf(low.x); x <= cellOf(high.x); ++x) {
					const auto [leastX, mostX] =
						squares(std::max(low.x, static_cast<double>(x) * kCell), std::min(high.x, static_cast<double>(x + 1) * kCell));
					if (leastX + leastY > (radius + 1.0) * (radius + 1.0)) {
						continue;
					}
					// A millimetre more each way, for what a place is rounded by.
					const double farthest = std::sqrt(std::max(0.0, radius * radius - leastX - leastY)) + 1.0;
					const double nearest = std::sqrt(std::max(0.0, radius * radius - mostX - mostY)) - 1.0;
					std::int64_t next = cellOf(low.z);
					for (const auto& [from, to] : {std::pair(-farthest, -nearest), std::pair(nearest, farthest)}) {
						const std::int64_t last = cellOf(std::min(to, high.z));
						for (next = std::max(next, cellOf(std::max(from, low.z))); next <= last; ++next) {
							visit(glm::i64vec3(x, y, next));
						}
					}
				}
			}
		}

	} // namespace

	SeenShape::SeenShape(const Planet& planet, const Frame& frame, Ring outline)
		: frame(frame),
		  outline(std::move(outline)),
		  box(boxRound(planet, placesOf(frame, this->outline))),
		  isConvex(turnsOneWay(this->outline)) {}

	bool SeenShape::holds(const Place& place) const {
		return pointInPolygon(frame.toMillimeters(place), outline) != PointInPolygon::Outside;
	}

	Ring carried(const Frame& from, const Frame& to, std::span<const Vec2i64> ring) {
		Ring out;
		out.reserve(ring.size());
		std::ranges::transform(ring, std::back_inserter(out), [&](const Vec2i64& point) { return to.toMillimeters(from.toPlace(point)); });
		return out;
	}

	bool SeenGroundInFrame::groundCovers(const Ring& outline) const {
		return mesh.groundCovers(placesOf(frame, outline));
	}

	void SeenGroundInFrame::meshEdgesNear(
		const Vec2i64& low,
		const Vec2i64& high,
		std::vector<std::int32_t>& /*scratch*/,
		std::vector<std::pair<Vec2i64, Vec2i64>>& out
	) const {
		const bool isRead = read.eye == frame.origin() && read.epoch == mesh.epoch() && read.low.x <= low.x && read.low.y <= low.y &&
							read.high.x >= high.x && read.high.y >= high.y;
		if (!isRead) {
			// Enough for the same look with its skirt on.
			constexpr std::int64_t kMore = 2 * kSeenSkirtMm;
			read = {
				.eye = frame.origin(),
				.epoch = mesh.epoch(),
				.low = low - Vec2i64{kMore, kMore},
				.high = high + Vec2i64{kMore, kMore},
				.edges = std::move(read.edges),
			};
			read.edges.clear();
			const std::array<Vec2i64, 4> corners{read.low, Vec2i64{read.high.x, read.low.y}, read.high, Vec2i64{read.low.x, read.high.y}};
			for (const Segment& edge : mesh.meshEdgesNear(boxRound(mesh.globe(), placesOf(frame, corners)))) {
				// Left seen from above is right by the flat tests.
				read.edges.emplace_back(frame.toMillimeters(edge.end), frame.toMillimeters(edge.start));
			}
		}
		out.clear();
		std::ranges::copy_if(read.edges, std::back_inserter(out), [&](const std::pair<Vec2i64, Vec2i64>& edge) {
			const auto& [from, to] = edge;
			return std::max(from.x, to.x) >= low.x && std::min(from.x, to.x) <= high.x && std::max(from.y, to.y) >= low.y &&
				   std::min(from.y, to.y) <= high.y;
		});
	}

	SeenGround::SeenGround(const Planet& planet)
		: planet(planet),
		  ground(planet, {.maxClearanceMillimeters = 1, .onlyGrows = true}) {} // nobody walks on it, so its widths should cost nothing

	bool SeenGround::covers(const SeenShape& shape) {
		return nav::sightShapeCovered(SeenGroundInFrame(ground, shape.frame, edgesRead), shape.outline, {0, 0}, coverScratch);
	}

	nav::SightFrontier SeenGround::frontier(const SeenShape& shape, std::vector<Ring>& pieces) {
		const SeenGroundInFrame seen(ground, shape.frame, edgesRead);
		Vec2i64					low = shape.outline.front();
		Vec2i64					high = low;
		for (const Vec2i64& corner : shape.outline) {
			low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
			high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
		}
		constexpr Vec2i64 kReach{kStraightenMillimeters + kPushMillimeters, kStraightenMillimeters + kPushMillimeters};
		seen.meshEdgesNear(low - kReach, high + kReach, frontierScratch.edgeIds, frontierScratch.meshEdges);
		cornerScratch.clear();
		std::ranges::transform(frontierScratch.meshEdges, std::back_inserter(cornerScratch), [](const auto& edge) { return edge.first; });
		const Ring				 outline = straightened(shape.outline, cornerScratch);
		const nav::SightFrontier found = nav::sightShapeFrontier(seen, outline, {0, 0}, frontierScratch, pieces);
		if (found == nav::SightFrontier::Pieces) {
			runOnAlongSides(pieces, outline, cornerScratch);
		}
		return found;
	}

	PatchReport SeenGround::add(const Frame& frame, std::span<const Ring> pieces) {
		PatchEdits edits;
		for (const Ring& piece : pieces) {
			std::vector<Place>& corners = edits.adds.emplace_back().ring;
			corners = placesOf(frame, piece);
			const SpaceBox box = boxRound(planet, corners).grown(2); // cutting moves an edge
			seenAll = seenAll.has_value() ? seenAll->with(box) : box;
			forEachCellOnGround(planet, box, [&](const glm::i64vec3& cell) {
				const glm::i64vec3 low = cell * kCellMillimeters;
				const SpaceBox	   part{glm::max(box.low, low), glm::min(box.high, low + glm::i64vec3(kCellMillimeters))};
				const auto [held, fresh] = seenIn.try_emplace(Place{cell.x, cell.y, cell.z}, part);
				held->second = held->second.with(part);
			});
		}
		PatchReport report = ground.applyPatch(edits);
		ground.refreshWidths();
		return report;
	}

	bool SeenGround::isSeen(const Place& place, Waiting waiting) const {
		if (holds(place)) {
			return true;
		}
		const SpaceBox spot = boxAt(planet, directionOf(place));
		return std::ranges::any_of(waiting, [&](const SeenShape* shape) { return shape->box.meets(spot) && shape->holds(place); });
	}

	bool SeenGround::isSeen(std::span<const Place> outline, Waiting waiting, std::int64_t* edgesRead) const {
		if (outline.size() < 3) {
			return std::ranges::all_of(outline, [&](const Place& place) { return isSeen(place, waiting); });
		}
		if (!SnappedOutline::canHold(outline)) {
			return false;
		}
		const SpaceBox				  box = boxRound(planet, outline);
		std::vector<const SeenShape*> near;
		for (const SeenShape* shape : waiting) {
			if (!shape->box.meets(box)) {
				continue;
			}
			if (shape->isConvex && std::ranges::all_of(outline, [&](const Place& place) { return shape->holds(place); })) {
				return true;
			}
			near.push_back(shape);
		}
		SeenTogether			   together(planet, ground, outline);
		const std::vector<Segment> edges = ground.meshEdgesNear(box.grown(SeenTogether::kReachMillimeters));
		if (edgesRead != nullptr) {
			*edgesRead += static_cast<std::int64_t>(edges.size());
		}
		together.addGround(edges);
		for (const SeenShape* shape : near) {
			together.addWaiting(*shape);
		}
		return together.holdOutline();
	}

	std::optional<Place> SeenGround::lastSeenToward(const Place& from, const Place& to, Waiting waiting, std::int64_t* edgesRead) const {
		if (isSeen(to, waiting)) {
			return to;
		}
		// In stretches from the far end, each in a frame of its own. No frame holds a line that goes far round, and the box
		// round a long stretch holds much that is nowhere near the line: a line over 6 km of explored ground took six times as
		// long in one.
		constexpr double kStretchMeters = 500.0;
		const glm::dvec3 start = glm::normalize(glm::dvec3(directionOf(from)));
		const glm::dvec3 end = glm::normalize(glm::dvec3(directionOf(to)));
		const double	 angle = det_math::atan2(glm::length(glm::cross(start, end)), glm::dot(start, end));
		const auto		 stretches = static_cast<std::int64_t>(std::ceil(groundDistanceMeters(planet, from, to) / kStretchMeters));
		const auto		 splitAt = [&](std::int64_t split) {
			  if (split == 0 || split == stretches) {
				  return split == 0 ? from : to;
			  }
			  const double part = angle * static_cast<double>(split) / static_cast<double>(stretches);
			  return placeToward(planet, start * det_math::sin(angle - part) + end * det_math::sin(part));
		};
		// None past the farthest seen ground is looked at: a goal can be half the planet off.
		const double	 radius = static_cast<double>(planet.radiusMillimeters());
		const glm::dvec3 standing = start * radius;
		double			 farthest = 0.0;
		const auto		 reach = [&](const SpaceBox& box) {
			  const glm::dvec3 way = glm::max(glm::abs(glm::dvec3(box.low) - standing), glm::abs(glm::dvec3(box.high) - standing));
			  farthest = std::max(farthest, glm::length(way));
		};
		if (seenAll.has_value()) {
			reach(*seenAll);
		}
		for (const SeenShape* shape : waiting) {
			reach(shape->box);
		}
		const double half = std::min(1.0, farthest / (2.0 * radius));
		const double seenAngle = 2.0 * det_math::atan2(half, std::sqrt(1.0 - half * half));
		const auto	 last = std::min(
			  stretches, static_cast<std::int64_t>(std::ceil(seenAngle / angle * static_cast<double>(stretches))) + 1
		  );
		std::vector<double> along;
		for (std::int64_t stretch = last; stretch-- > 0;) {
			const Place	   near = splitAt(stretch);
			const Place	   far = splitAt(stretch + 1);
			const SpaceBox box = boxRound(planet, std::array{near, far}).grown(2);
			if (!anySeenBox(box, waiting)) {
				continue;
			}
			const Frame		 frame(planet, near);
			const glm::dvec2 way = frame.toMeters(far) * kMillimeters;
			along.assign({0.0, 1.0});
			const std::vector<Segment> edges = ground.meshEdgesNear(box);
			if (edgesRead != nullptr) {
				*edgesRead += static_cast<std::int64_t>(edges.size());
			}
			for (const Segment& edge : edges) {
				meetings(way, frame.toMeters(edge.start) * kMillimeters, frame.toMeters(edge.end) * kMillimeters, along);
			}
			for (const SeenShape* shape : waiting) {
				if (!shape->box.meets(box)) {
					continue;
				}
				const std::vector<Place> corners = placesOf(shape->frame, shape->outline);
				for (std::size_t corner = 0; corner < corners.size(); ++corner) {
					meetings(
						way,
						frame.toMeters(corners[corner]) * kMillimeters,
						frame.toMeters(corners[(corner + 1) % corners.size()]) * kMillimeters,
						along
					);
				}
			}
			std::ranges::sort(along);
			// Between two neighbouring meetings all of the line is seen or none of it. The end of a stretch that is can round
			// to a place a hair outside, so it steps back toward the middle.
			const auto placeAt = [&](double share) {
				return frame.toPlace(way * share / kMillimeters);
			};
			const double length = std::sqrt(glm::dot(way, way));
			for (std::size_t at = along.size() - 1; at > 0; --at) {
				const double middle = (along[at - 1] + along[at]) / 2.0;
				if (!isSeen(placeAt(middle), waiting)) {
					continue;
				}
				constexpr int kStepsBack = 8;
				for (int step = 0; step <= kStepsBack && along[at] - step / length > middle; ++step) {
					if (const Place place = placeAt(along[at] - step / length); isSeen(place, waiting)) {
						return place;
					}
				}
				return placeAt(middle);
			}
		}
		return isSeen(from, waiting) ? std::optional(from) : std::nullopt;
	}

	template <typename Visit>
	bool SeenGround::anyBox(const SpaceBox& box, Waiting waiting, const Visit& visit) const {
		const auto cellOf = [](const glm::i64vec3& corner) {
			return glm::i64vec3(
				floorDiv(corner.x, kCellMillimeters), floorDiv(corner.y, kCellMillimeters), floorDiv(corner.z, kCellMillimeters)
			);
		};
		const glm::i64vec3 low = cellOf(box.low);
		const glm::i64vec3 high = cellOf(box.high);
		const glm::dvec3   across(high - low + glm::i64vec3(1));
		if (!seenAll.has_value() || !seenAll->meets(box)) {
			// None of the record is there.
		} else if (across.x * across.y * across.z > static_cast<double>(seenIn.size())) {
			for (const SpaceBox& seen : seenIn | std::views::values) {
				if (seen.meets(box) && visit(seen)) {
					return true;
				}
			}
		} else {
			for (std::int64_t z = low.z; z <= high.z; ++z) {
				for (std::int64_t y = low.y; y <= high.y; ++y) {
					for (std::int64_t x = low.x; x <= high.x; ++x) {
						const auto found = seenIn.find(Place{x, y, z});
						if (found != seenIn.end() && found->second.meets(box) && visit(found->second)) {
							return true;
						}
					}
				}
			}
		}
		return std::ranges::any_of(waiting, [&](const SeenShape* shape) { return shape->box.meets(box) && visit(shape->box); });
	}

	void SeenGround::appendSeenBoxes(const SpaceBox& box, Waiting waiting, std::vector<SpaceBox>& out) const {
		const auto first = static_cast<std::ptrdiff_t>(out.size());
		anyBox(box, waiting, [&out](const SpaceBox& seen) {
			out.push_back(seen);
			return false;
		});
		// A wide box reads the cells in no order of their own.
		std::sort(out.begin() + first, out.end(), [](const SpaceBox& one, const SpaceBox& other) {
			return std::tie(one.low.x, one.low.y, one.low.z, one.high.x, one.high.y, one.high.z) <
				   std::tie(other.low.x, other.low.y, other.low.z, other.high.x, other.high.y, other.high.z);
		});
	}

	bool SeenGround::anySeenBox(const SpaceBox& box, Waiting waiting) const {
		return anyBox(box, waiting, [](const SpaceBox& /*seen*/) { return true; });
	}

	double SeenGround::squareMeters() const {
		double doubled = 0.0;
		for (std::size_t triangle = 0; triangle < ground.triangles().size(); ++triangle) {
			if (!ground.triangleLive(static_cast<std::int32_t>(triangle))) {
				continue;
			}
			const auto&		 corners = ground.triangles()[triangle].v;
			const Frame		 frame(planet, ground.vertices()[corners[0]]);
			const glm::dvec2 second = frame.toMeters(ground.vertices()[corners[1]]);
			const glm::dvec2 third = frame.toMeters(ground.vertices()[corners[2]]);
			doubled += std::abs(second.x * third.y - second.y * third.x);
		}
		return doubled / 2.0;
	}

} // namespace geometry::globe
