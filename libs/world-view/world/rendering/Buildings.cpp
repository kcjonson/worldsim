#include "Buildings.h"

#include <utils/WorldHash.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace worldview {

	namespace {
		constexpr double kCellMeters = 8.0; // a house or two each: a frame asks some hundreds of times
		constexpr auto	 kCellsAcross = static_cast<std::int32_t>(static_cast<double>(world::kChunkWorldSize) / kCellMeters);
		constexpr double kTouchMeters = static_cast<double>(construction::kFoundationTouchToleranceMm) * 0.001;

		double distanceToEdge(glm::dvec2 place, glm::dvec2 from, glm::dvec2 to) {
			const glm::dvec2 along = to - from;
			const double	 length = glm::dot(along, along);
			const double	 part = length > 0.0 ? std::clamp(glm::dot(place - from, along) / length, 0.0, 1.0) : 0.0;
			return glm::distance(place, from + along * part);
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

	std::size_t Buildings::Cell::Hash::operator()(const Cell& cell) const noexcept {
		return static_cast<std::size_t>(foundation::hashCombine(std::hash<world::ChunkCoordinate>{}(cell.chunk), static_cast<std::uint64_t>(cell.inChunk)));
	}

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
		for (std::size_t end = closed ? 0 : 1; end < points.size(); ++end) {
			const glm::dvec2 one = points[end == 0 ? points.size() - 1 : end - 1];
			const glm::dvec2 other = points[end];
			nearest = std::min(nearest, distanceToEdge(at, one, other));
			if (closed && (one.y > at.y) != (other.y > at.y) && at.x < one.x + (at.y - one.y) * (other.x - one.x) / (other.y - one.y)) {
				inside = !inside;
			}
		}
		return inside ? 0.0 : nearest;
	}

	Buildings::Shape Buildings::shapeOf(const std::vector<world::WorldPoint>& points) {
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
		return shape;
	}

	Buildings::Cell Buildings::cellOf(world::WorldPoint place) {
		const glm::ivec2 cell(glm::floor(place.metersFromCorner() / kCellMeters));
		return {.chunk = place.chunk(), .inChunk = cell.y * kCellsAcross + cell.x};
	}

	void Buildings::file(std::size_t shape) {
		const Shape&	 filed = shapes[shape];
		const glm::dvec2 low = filed.low - kEdgeMeters;
		const glm::dvec2 high = filed.high + kEdgeMeters;
		// Steps of a cell from the low corner, and the far edge: every cell the box is in.
		for (double south = low.y;; south = std::min(south + kCellMeters, high.y)) {
			for (double east = low.x;; east = std::min(east + kCellMeters, high.x)) {
				std::vector<std::size_t>& near = shapesNear[cellOf(filed.from + glm::dvec2(east, south))];
				if (near.empty() || near.back() != shape) {
					near.push_back(shape);
				}
				if (east >= high.x) {
					break;
				}
			}
			if (south >= high.y) {
				break;
			}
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
			std::vector<std::size_t>										partOfWall;
			std::unordered_map<construction::FoundationId, std::size_t>		floorOf;
			std::unordered_map<construction::VertexId, std::size_t>			wallAt;
			std::vector<std::pair<std::size_t, std::size_t>>				joins;
			for (const construction::FoundationId id : structure.foundations) {
				floorOf.emplace(id, parts.size());
				parts.push_back(shapeOf(world.get(id)->ring));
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
				parts.push_back(shapeOf({start->point, end->point}));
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
						return std::ranges::any_of(corners.points, [&](glm::dvec2 corner) { return outline.distance(corners.from + corner) <= kTouchMeters; });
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
				if (first) {
					buildings.push_back({.low = shape.from + shape.low, .size = shape.high - shape.low});
				} else {
					world::GroundPiece& building = buildings[shape.building];
					const glm::dvec2	from = world::offsetExact(building.low, shape.from);
					const glm::dvec2	low = glm::min(glm::dvec2(0.0), from + shape.low);
					const glm::dvec2	high = glm::max(building.size, from + shape.high);
					building = {.low = building.low + low, .size = high - low};
				}
				shapes.push_back(std::move(shape));
				file(shapes.size() - 1);
			}
		}
	}

	void Buildings::setPreview(const world::PointRing& outline) {
		preview = shapeOf(outline);
		previewTouches = false;
		if (outline.empty()) {
			return;
		}
		previewAlone = {.low = preview.from + preview.low, .size = preview.high - preview.low};
		const auto touchesAt = [&](world::WorldPoint place) {
			double away = 0.0;
			if (!previewTouches && nearest(place, away) != nullptr && away <= kTouchMeters) {
				previewTouches = true;
				previewTouch = place;
			}
		};
		std::ranges::for_each(outline, touchesAt);
		for (std::size_t shape = 0; shape < shapes.size() && !previewTouches; ++shape) {
			for (const glm::dvec2& corner : shapes[shape].points) {
				if (const world::WorldPoint place = shapes[shape].from + corner; preview.distance(place) <= kTouchMeters) {
					touchesAt(place);
				}
			}
		}
	}

	const Buildings::Shape* Buildings::nearest(world::WorldPoint place, double& away) const {
		const auto near = shapesNear.find(cellOf(place));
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
