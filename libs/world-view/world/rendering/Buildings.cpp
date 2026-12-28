#include "Buildings.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace worldview {

	namespace {
		constexpr world::CellSize kCell = *world::CellSize::fromMillimeters(8'000); // a house or two each: a frame asks some hundreds of times
		constexpr double kTouchMeters = static_cast<double>(construction::kFoundationTouchToleranceMm) * 0.001;

		double distanceToEdge(glm::dvec2 place, glm::dvec2 from, glm::dvec2 to) {
			const glm::dvec2 along = to - from;
			const double	 length = glm::dot(along, along);
			const double	 part = length > 0.0 ? std::clamp(glm::dot(place - from, along) / length, 0.0, 1.0) : 0.0;
			return glm::distance(place, from + along * part);
		}

		/// What has these corners, as one piece that lies along the frame's axes.
		world::GroundPiece boxRound(const world::Frame& frame, const world::PointRing& corners) {
			glm::dvec2 low = frame.metersExact(corners.front());
			glm::dvec2 high = low;
			for (const world::WorldPoint& corner : corners) {
				low = glm::min(low, frame.metersExact(corner));
				high = glm::max(high, frame.metersExact(corner));
			}
			return {.frame = frame, .low = low, .size = high - low};
		}

		/// The parts of one structure joined into buildings.
		class Joined {
		  public:
			explicit Joined(std::size_t count)
				: parents(count) {
				std::iota(parents.begin(), parents.end(), std::size_t{0});
			}
			std::size_t rootOf(std::size_t part) {
				while (parents[part] != part) {
					parents[part] = parents[parents[part]];
					part = parents[part];
				}
				return part;
			}
			void join(std::size_t first, std::size_t second) { parents[rootOf(second)] = rootOf(first); }

		  private:
			std::vector<std::size_t> parents;
		};
	} // namespace

	double Buildings::Shape::distance(world::WorldPoint place) const {
		constexpr double kFar = std::numeric_limits<double>::max();
		if (points.empty()) {
			return kFar;
		}
		const glm::dvec2 at = world::offsetExact(from, place);
		if (at.x < low.x - kEdgeMeters || at.y < low.y - kEdgeMeters || at.x > high.x + kEdgeMeters || at.y > high.y + kEdgeMeters) {
			return kFar;
		}
		const bool closed = points.size() >= 3;
		double	   nearest = points.size() == 1 ? glm::distance(at, points.front()) : kFar;
		bool	   inside = false;
		const auto passEdge = [&](glm::dvec2 one, glm::dvec2 other) {
			nearest = std::min(nearest, distanceToEdge(at, one, other));
			if (closed && (one.y > at.y) != (other.y > at.y) && at.x < one.x + (at.y - one.y) * (other.x - one.x) / (other.y - one.y)) {
				inside = !inside;
			}
		};
		for (std::size_t end = closed ? 0 : 1; end < points.size(); ++end) {
			passEdge(points[end == 0 ? points.size() - 1 : end - 1], points[end]);
		}
		for (const std::vector<glm::dvec2>& hole : holes) {
			for (std::size_t end = 0; end < hole.size(); ++end) {
				passEdge(hole[end == 0 ? hole.size() - 1 : end - 1], hole[end]);
			}
		}
		return inside ? 0.0 : nearest;
	}

	Buildings::Shape Buildings::shapeOf(const world::PointRing& points, std::span<const world::PointRing> holes) {
		Shape shape;
		if (points.empty()) {
			return shape;
		}
		shape.from = points.front();
		for (const world::WorldPoint& point : points) {
			shape.points.push_back(world::offsetExact(shape.from, point));
			shape.low = glm::min(shape.low, shape.points.back());
			shape.high = glm::max(shape.high, shape.points.back());
		}
		for (const world::PointRing& hole : holes) {
			std::vector<glm::dvec2>& corners = shape.holes.emplace_back();
			for (const world::WorldPoint& point : hole) {
				corners.push_back(world::offsetExact(shape.from, point));
			}
		}
		return shape;
	}

	void Buildings::file(std::size_t shape) {
		const Shape&	 filed = shapes[shape];
		const glm::dvec2 low = filed.low - kEdgeMeters;
		const glm::dvec2 high = filed.high + kEdgeMeters;
		for (const world::WorldCell& cell : world::WorldGrid::active().cellsCovering(filed.from + low, high - low, kCell)) {
			shapesNear[cell].push_back(shape);
		}
	}

	void Buildings::sync(const construction::ConstructionWorld& world) {
		if (world.version() == seenVersion) {
			return;
		}
		seenVersion = world.version();
		buildings.clear();
		shapes.clear();
		shapesNear.clear();
		for (const construction::StructureGroup& structure : world.structures()) {
			// The floors, then the walls.
			const std::size_t												floors = structure.foundations.size();
			std::vector<Shape>												parts;
			std::vector<world::PointRing>									cornersOf; // by part
			std::unordered_map<construction::FoundationId, std::size_t>		floorOf;
			std::unordered_map<construction::VertexId, std::size_t>			wallAt;
			std::vector<std::pair<std::size_t, std::size_t>>				joins;
			for (const construction::FoundationId id : structure.foundations) {
				floorOf.emplace(id, parts.size());
				const construction::Foundation& foundation = *world.get(id);
				cornersOf.push_back(foundation.ring);
				parts.push_back(shapeOf(foundation.ring, foundation.holes));
			}
			for (const construction::SegmentId id : structure.walls) {
				const construction::WallSegment&	wall = *world.getSegment(id);
				const construction::Vertex* const	start = world.getVertex(wall.v0);
				const construction::Vertex* const	end = world.getVertex(wall.v1);
				if (start == nullptr || end == nullptr) {
					continue;
				}
				for (const construction::VertexId vertex : {wall.v0, wall.v1}) {
					if (const auto [met, first] = wallAt.try_emplace(vertex, parts.size()); !first) {
						joins.emplace_back(met->second, parts.size());
					}
				}
				if (const auto host = floorOf.find(wall.hostFoundation); host != floorOf.end()) {
					joins.emplace_back(host->second, parts.size());
				}
				cornersOf.push_back({start->point, end->point});
				parts.push_back(shapeOf(cornersOf.back()));
			}
			for (std::size_t one = 0; one < floors; ++one) {
				for (std::size_t other = one + 1; other < floors; ++other) {
					const glm::dvec2 apart = world::offsetExact(parts[one].from, parts[other].from);
					const glm::dvec2 low = parts[other].low + apart;
					const glm::dvec2 high = parts[other].high + apart;
					if (low.x > parts[one].high.x + kTouchMeters || low.y > parts[one].high.y + kTouchMeters || high.x < parts[one].low.x - kTouchMeters ||
						high.y < parts[one].low.y - kTouchMeters) {
						continue;
					}
					// Two floors that touch without crossing have a corner of one on the other.
					const auto cornerOn = [](const Shape& corners, const Shape& outline) {
						const auto on = [&](glm::dvec2 corner) {
							return outline.distance(corners.from + corner) <= kTouchMeters;
						};
						return std::ranges::any_of(corners.points, on) ||
							   std::ranges::any_of(corners.holes, [&on](const std::vector<glm::dvec2>& hole) {
								   return std::ranges::any_of(hole, on);
							   });
					};
					if (cornerOn(parts[one], parts[other]) || cornerOn(parts[other], parts[one])) {
						joins.emplace_back(one, other);
					}
				}
			}
			Joined joined(parts.size());
			for (const auto& [one, other] : joins) {
				joined.join(one, other);
			}
			std::unordered_map<std::size_t, std::size_t> buildingOf; // by root
			for (std::size_t part = 0; part < parts.size(); ++part) {
				Shape&			  shape = parts[part];
				const auto [found, first] = buildingOf.try_emplace(joined.rootOf(part), buildings.size());
				shape.building = found->second;
				const world::GroundPiece box = boxRound(structure.frame, cornersOf[part]);
				if (first) {
					buildings.push_back(box);
				} else {
					world::GroundPiece& building = buildings[shape.building];
					const glm::dvec2	low = glm::min(building.low, box.low);
					building.size = glm::max(building.low + building.size, box.low + box.size) - low;
					building.low = low;
				}
				shapes.push_back(std::move(shape));
				file(shapes.size() - 1);
			}
		}
	}

	void Buildings::setPreview(const world::PointRing& outline) {
		if (outline == previewOutline && previewVersion == seenVersion) {
			return;
		}
		previewOutline = outline;
		previewVersion = seenVersion;
		preview = shapeOf(outline);
		previewTouches = false;
		if (outline.empty()) {
			return;
		}
		previewAlone = boxRound(world::Frame::at(outline.front()), outline);
		const auto touchesAt = [&](world::WorldPoint place) {
			double away = 0.0;
			if (!previewTouches && nearest(place, away) != nullptr && away <= kTouchMeters) {
				previewTouches = true;
				previewTouch = place;
			}
		};
		std::ranges::for_each(outline, touchesAt);
		for (std::size_t shape = 0; shape < shapes.size() && !previewTouches; ++shape) {
			const auto cornerTouches = [&](glm::dvec2 corner) {
				if (const world::WorldPoint place = shapes[shape].from + corner; preview.distance(place) <= kTouchMeters) {
					touchesAt(place);
				}
			};
			std::ranges::for_each(shapes[shape].points, cornerTouches);
			for (const std::vector<glm::dvec2>& hole : shapes[shape].holes) {
				std::ranges::for_each(hole, cornerTouches);
			}
		}
	}

	const Buildings::Shape* Buildings::nearest(world::WorldPoint place, double& away) const {
		const auto near = shapesNear.find(world::WorldGrid::active().cell(place, kCell));
		if (near == shapesNear.end()) {
			return nullptr;
		}
		const Shape* best = nullptr;
		away = kEdgeMeters;
		for (const std::size_t shape : near->second) {
			if (const double distance = shapes[shape].distance(place); distance <= away && (best == nullptr || distance < away)) {
				best = &shapes[shape];
				away = distance;
			}
		}
		return best;
	}

	const world::GroundPiece* Buildings::at(world::WorldPoint place) const {
		double		 away = kEdgeMeters;
		const Shape* built = nearest(place, away);
		if (const double toPreview = preview.distance(place); toPreview <= kEdgeMeters && (built == nullptr || toPreview < away)) {
			built = previewTouches ? nearest(previewTouch, away) : nullptr;
			if (built == nullptr) {
				return &previewAlone;
			}
		}
		return built != nullptr ? &buildings[built->building] : nullptr;
	}

} // namespace worldview
