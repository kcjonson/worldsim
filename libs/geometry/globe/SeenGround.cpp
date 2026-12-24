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
			out.emplace_back(frame.toMillimeters(edge.end), frame.toMillimeters(edge.start));
		}
	}

	SeenGround::SeenGround(const Planet& planet)
		: planet(planet),
		  ground(planet, {.maxClearanceMillimeters = 1}) {} // nobody walks on it, so its widths should cost nothing

	bool SeenGround::covers(const SeenShape& shape) {
		return nav::sightShapeCovered(SeenGroundInFrame(ground, shape.frame), shape.outline, {0, 0}, coverScratch);
	}

	nav::SightFrontier SeenGround::frontier(const SeenShape& shape, std::vector<Ring>& pieces) {
		return nav::sightShapeFrontier(SeenGroundInFrame(ground, shape.frame), shape.outline, {0, 0}, frontierScratch, pieces);
	}

	PatchReport SeenGround::add(const Frame& frame, std::span<const Ring> pieces) {
		PatchEdits edits;
		for (const Ring& piece : pieces) {
			std::vector<Place>& corners = edits.adds.emplace_back().ring;
			corners = placesOf(frame, piece);
			const SpaceBox	   box = boxRound(planet, corners).grown(2); // cutting moves an edge
			const auto		   cellOf = [](std::int64_t at) { return floorDiv(at, kCellMillimeters); };
			for (std::int64_t z = cellOf(box.low.z); z <= cellOf(box.high.z); ++z) {
				for (std::int64_t y = cellOf(box.low.y); y <= cellOf(box.high.y); ++y) {
					for (std::int64_t x = cellOf(box.low.x); x <= cellOf(box.high.x); ++x) {
						const glm::i64vec3 low = glm::i64vec3(x, y, z) * kCellMillimeters;
						const SpaceBox	   part{glm::max(box.low, low), glm::min(box.high, low + glm::i64vec3(kCellMillimeters))};
						const auto [held, fresh] = seenIn.try_emplace(Place{x, y, z}, part);
						held->second = held->second.with(part);
					}
				}
			}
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

	std::optional<Place> SeenGround::lastSeenToward(const Place& from, const Place& to, Waiting waiting) const {
		if (isSeen(to, waiting)) {
			return to;
		}
		// In stretches from the far end, each in a frame of its own, because no frame holds a line that goes far round.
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
			for (const Segment& edge : ground.meshEdgesNear(box)) {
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
