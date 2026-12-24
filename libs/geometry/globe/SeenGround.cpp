#include "SeenGround.h"

#include "../core/IntegerDivision.h"
#include "../predicates/Predicates.h"

#include <glm/common.hpp>
#include <glm/ext/vector_int3_sized.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <ranges>

namespace geometry::globe {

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

		// The cells of a box that the planet's surface passes through, one column of them after another: the rest of a wide box
		// is above the ground or under it.
		template <typename Visit>
		void forEachCellOnGround(const Planet& planet, const SpaceBox& box, const Visit& visit) {
			constexpr auto kCell = static_cast<double>(SeenGround::kCellMillimeters);
			const auto	   cellOf = [](double at) { return static_cast<std::int64_t>(std::floor(at / kCell)); };
			const auto	   radius = static_cast<double>(planet.radiusMillimeters());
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
		out.clear();
		const std::array<Vec2i64, 4> corners{low, Vec2i64{high.x, low.y}, high, Vec2i64{low.x, high.y}};
		for (const Segment& edge : mesh.meshEdgesNear(boxRound(mesh.globe(), placesOf(frame, corners)))) {
			// Left seen from above is right by the flat tests.
			const Vec2i64 from = frame.toMillimeters(edge.end);
			const Vec2i64 to = frame.toMillimeters(edge.start);
			if (std::max(from.x, to.x) >= low.x && std::min(from.x, to.x) <= high.x && std::max(from.y, to.y) >= low.y &&
				std::min(from.y, to.y) <= high.y) {
				out.emplace_back(from, to);
			}
		}
	}

	SeenGround::SeenGround(const Planet& planet)
		: planet(planet),
		  ground(planet, {.maxClearanceMillimeters = 1, .onlyGrows = true}) {} // nobody walks on it, so its widths should cost nothing

	bool SeenGround::covers(const SeenShape& shape) {
		return nav::sightShapeCovered(SeenGroundInFrame(ground, shape.frame), shape.outline, {0, 0}, coverScratch);
	}

	nav::SightFrontier SeenGround::frontier(const SeenShape& shape, std::vector<Ring>& pieces) {
		const SeenGroundInFrame seen(ground, shape.frame);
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

	bool SeenGround::isSeen(std::span<const Place> outline, Waiting waiting) const {
		if (outline.size() < 3) {
			return std::ranges::all_of(outline, [&](const Place& place) { return isSeen(place, waiting); });
		}
		const std::vector<Place> corners(outline.begin(), outline.end());
		if (ground.groundCovers(corners)) {
			return true;
		}
		const SpaceBox box = boxRound(planet, corners);
		PatchEdits	   edits;
		for (const SeenShape* shape : waiting) {
			if (!shape->box.meets(box)) {
				continue;
			}
			if (shape->isConvex && std::ranges::all_of(corners, [&](const Place& place) { return shape->holds(place); })) {
				return true;
			}
			edits.adds.push_back({.ring = placesOf(shape->frame, shape->outline)});
		}
		if (edits.adds.empty()) {
			return false;
		}
		// The outlines as they were given and not the mesh's triangles, which have been cut once already.
		for (const nav::RingId ring : ground.outlinesNear(box)) {
			edits.adds.push_back(ground.outline(ring));
		}
		PatchableMesh together(planet);
		together.applyPatch(edits);
		return together.groundCovers(corners);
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
		const double	 angle = std::atan2(glm::length(glm::cross(start, end)), glm::dot(start, end));
		const auto		 stretches = static_cast<std::int64_t>(std::ceil(groundDistanceMeters(planet, from, to) / kStretchMeters));
		const auto		 splitAt = [&](std::int64_t split) {
			  if (split == 0 || split == stretches) {
				  return split == 0 ? from : to;
			  }
			  const double part = angle * static_cast<double>(split) / static_cast<double>(stretches);
			  return placeToward(planet, start * std::sin(angle - part) + end * std::sin(part));
		};
		std::vector<double> along;
		for (std::int64_t stretch = stretches; stretch-- > 0;) {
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
		if (across.x * across.y * across.z > static_cast<double>(seenIn.size())) {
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
		anyBox(box, waiting, [&out](const SpaceBox& seen) {
			out.push_back(seen);
			return false;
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
