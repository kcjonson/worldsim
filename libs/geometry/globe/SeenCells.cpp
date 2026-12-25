#include "SeenCells.h"

#include "../core/IntegerDivision.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <span>

namespace geometry::globe {

	namespace {

		constexpr double kMillimeters = 1000.0;
		constexpr double kOverlapMillimeters = 10.0;

		double cross(const glm::dvec2& first, const glm::dvec2& second) {
			return first.x * second.y - first.y * second.x;
		}

		// The two axes a face runs along.
		constexpr std::array<std::array<int, 2>, 3> kAlong{{{1, 2}, {0, 2}, {0, 1}}};

		// A triangle in a frame. The record's run the other way there than on the ground seen from above.
		FlatTriangle inFrame(const PatchableMesh& mesh, std::int32_t triangle, const Frame& frame) {
			const auto& corners = mesh.triangles()[static_cast<std::size_t>(triangle)].v;
			return {
				frame.toMillimeters(mesh.vertices()[corners[0]]),
				frame.toMillimeters(mesh.vertices()[corners[2]]),
				frame.toMillimeters(mesh.vertices()[corners[1]])
			};
		}

		bool hasArea(const FlatTriangle& triangle) {
			return geometry::cross(triangle[1] - triangle[0], triangle[2] - triangle[0]).sign() > 0;
		}

		// The ground on one side of a line.
		struct CellSide {
			glm::dvec2 from;
			glm::dvec2 in; // of length one

			double depthOf(const glm::dvec2& point) const { return glm::dot(point - from, in); }
		};

		void clip(std::vector<glm::dvec2>& shape, const CellSide& side, std::vector<glm::dvec2>& scratch) {
			scratch.clear();
			for (std::size_t corner = 0; corner < shape.size(); ++corner) {
				const glm::dvec2& at = shape[corner];
				const glm::dvec2& next = shape[(corner + 1) % shape.size()];
				const double	  depth = side.depthOf(at);
				const double	  nextDepth = side.depthOf(next);
				if (depth >= 0.0) {
					scratch.push_back(at);
				}
				if ((depth >= 0.0) != (nextDepth >= 0.0)) {
					scratch.push_back(at + (next - at) * (depth / (depth - nextDepth)));
				}
			}
			std::swap(shape, scratch);
		}

		// One side of a cell, a line through the planet's middle as much as along the ground. The two cells that share it work out
		// the same numbers but for the sign, to the last bit, so they cut a link at the same spot.
		class CellBorder {
		  public:
			CellBorder(const Planet& planet, const SeenCell& cell, std::size_t way, bool isHigh)
				: axis(cell.face / 2),
				  along(kAlong[static_cast<std::size_t>(axis)][way]),
				  out(cell.face % 2 == 0 ? 1.0 : -1.0),
				  in(isHigh ? -1.0 : 1.0),
				  radius(static_cast<double>(planet.radiusMillimeters())) {
				const std::int64_t number = (way == 0 ? cell.first : cell.second) + (isHigh ? 1 : 0);
				line = std::clamp(static_cast<double>(number * SeenCells::kCellMillimeters), -radius, radius);
				const bool isCubeEdge = std::abs(line) == radius;
				const int  beyond = 2 * along + (isHigh ? 0 : 1);
				ownsLine = isCubeEdge ? cell.face < beyond : !isHigh;
			}

			// Above zero for a place in the cell or up to `margin` millimetres past this side.
			double depthOf(const Place& place, double margin) const {
				const glm::dvec3 way(directionOf(place));
				const double	 past = way[along] * radius - line * (out * way[axis]);
				return in * past + margin * std::sqrt((radius * radius + line * line) * glm::dot(way, way)) / radius;
			}

			// Narrows the part of a link from `low` to `high`, in parts of its length, to what is in the cell.
			void clip(const Segment& link, double margin, double& low, double& high) const {
				const double start = depthOf(link.start, margin);
				const double end = depthOf(link.end, margin);
				if (start <= 0.0 && end <= 0.0) {
					high = start == 0.0 && end == 0.0 && ownsLine ? high : low;
				} else if (start < 0.0) {
					low = std::max(low, start / (start - end));
				} else if (end < 0.0) {
					high = std::min(high, start / (start - end));
				}
			}

		  private:
			int	   axis;
			int	   along;
			double out;
			double in;
			double radius;
			double line;
			bool   ownsLine;
		};

		SpaceBox reachOf(const Planet& planet, const Frame& around, std::int64_t reach) {
			return boxAt(planet, directionOf(around.origin())).grown(reach + reach / 2);
		}

	} // namespace

	void appendSeenTriangles(
		const SeenGround&		   seen,
		const Planet&			   planet,
		const Frame&			   around,
		std::int64_t			   reach,
		std::vector<FlatTriangle>& out
	) {
		const PatchableMesh& mesh = seen.mesh();
		for (const std::int32_t triangle : mesh.trianglesNear(reachOf(planet, around, reach))) {
			if (!mesh.triangleLive(triangle)) {
				continue;
			}
			if (const FlatTriangle flat = inFrame(mesh, triangle, around); hasArea(flat)) {
				out.push_back(flat);
			}
		}
	}

	void appendSeenEdges(const SeenGround& seen, const Frame& around, std::int64_t reach, std::vector<FlatEdge>& out) {
		std::vector<std::int32_t> scratch;
		SeenEdgesRead			  read;
		std::vector<FlatEdge>	  found;
		SeenGroundInFrame(seen.mesh(), around, read).meshEdgesNear({-reach, -reach}, {reach, reach}, scratch, found);
		out.insert(out.end(), found.begin(), found.end());
	}

	std::array<Place, 4> SeenCells::corners(const SeenCell& cell) const {
		const std::int64_t radius = planet.radiusMillimeters();
		const int		   axis = cell.face / 2;
		const auto		   along = kAlong[static_cast<std::size_t>(axis)];
		const auto		   at = [&](std::int64_t first, std::int64_t second) {
			glm::i64vec3 direction;
			direction[axis] = cell.face % 2 == 0 ? radius : -radius;
			direction[along[0]] = std::clamp(first * kCellMillimeters, -radius, radius);
			direction[along[1]] = std::clamp(second * kCellMillimeters, -radius, radius);
			return placeToward(planet, direction);
		};
		const std::int64_t first = cell.first;
		const std::int64_t second = cell.second;
		return {at(first, second), at(first + 1, second), at(first + 1, second + 1), at(first, second + 1)};
	}

	SpaceBox SeenCells::box(const SeenCell& cell) const {
		return boxRound(planet, corners(cell)).grown(static_cast<std::int64_t>(kOverlapMillimeters));
	}

	Frame SeenCells::frame(const SeenCell& cell) const {
		glm::i64vec3 middle(0);
		for (const Place& corner : corners(cell)) {
			middle += directionOf(corner);
		}
		return {planet, placeToward(planet, middle)};
	}

	std::vector<SeenCell> SeenCells::near(const SpaceBox& view) const {
		std::vector<SpaceBox> boxes;
		seen.appendSeenBoxes(view, {}, boxes);
		std::vector<SeenCell> found;
		const auto			  radius = static_cast<double>(planet.radiusMillimeters());
		for (const SpaceBox& whole : boxes) {
			const SpaceBox part{glm::max(whole.low, view.low), glm::min(whole.high, view.high)};
			for (std::int8_t face = 0; face < 6; ++face) {
				const int	 axis = face / 2;
				const double out = face % 2 == 0 ? 1.0 : -1.0;
				// Ground a face holds is at least this far out along its axis.
				const double least = radius * 0.5;
				const double nearest = std::max(least, out * static_cast<double>(out > 0.0 ? part.low[axis] : part.high[axis]));
				const double farthest = out * static_cast<double>(out > 0.0 ? part.high[axis] : part.low[axis]);
				if (farthest < least) {
					continue;
				}
				// The cells the box is over, seen from the planet's centre.
				std::array<std::int64_t, 2> low{};
				std::array<std::int64_t, 2> high{};
				bool						isOver = true;
				for (std::size_t way = 0; way < 2; ++way) {
					const int	 along = kAlong[static_cast<std::size_t>(axis)][way];
					const auto	 lowest = static_cast<double>(part.low[along]);
					const auto	 highest = static_cast<double>(part.high[along]);
					const double from = lowest * radius / (lowest < 0.0 ? nearest : farthest) - 1.0;
					const double to = highest * radius / (highest < 0.0 ? farthest : nearest) + 1.0;
					isOver = isOver && from <= radius && to >= -radius;
					low[way] = floorDiv(static_cast<std::int64_t>(std::max(from, -radius)), kCellMillimeters);
					high[way] = floorDiv(static_cast<std::int64_t>(std::min(to, radius - 1.0)), kCellMillimeters);
				}
				if (!isOver) {
					continue;
				}
				for (std::int64_t first = low[0]; first <= high[0]; ++first) {
					for (std::int64_t second = low[1]; second <= high[1]; ++second) {
						const SeenCell cell{face, static_cast<std::int32_t>(first), static_cast<std::int32_t>(second)};
						if (box(cell).meets(part)) {
							found.push_back(cell);
						}
					}
				}
			}
		}
		std::ranges::sort(found);
		found.erase(std::ranges::unique(found).begin(), found.end());
		return found;
	}

	void SeenCells::appendTriangles(const SeenCell& cell, std::vector<FlatTriangle>& out) const {
		const Frame			 at = frame(cell);
		const PatchableMesh& mesh = seen.mesh();
		// The cell's sides are straight on the ground, and so in the frame.
		std::array<glm::dvec2, 4>  quad;
		const std::array<Place, 4> places = corners(cell);
		std::ranges::transform(places, quad.begin(), [&](const Place& corner) { return at.toMeters(corner) * kMillimeters; });
		if (cross(quad[1] - quad[0], quad[2] - quad[0]) < 0.0) {
			std::ranges::reverse(quad);
		}
		std::array<CellSide, 4> sides;
		for (std::size_t side = 0; side < quad.size(); ++side) {
			const glm::dvec2 way = glm::normalize(quad[(side + 1) % quad.size()] - quad[side]);
			const glm::dvec2 in{-way.y, way.x};
			sides[side] = {quad[side] - in * kOverlapMillimeters, in};
		}
		std::vector<glm::dvec2> shape;
		std::vector<glm::dvec2> scratch;
		for (const std::int32_t triangle : mesh.trianglesNear(box(cell))) {
			if (!mesh.triangleLive(triangle)) {
				continue;
			}
			const FlatTriangle flat = inFrame(mesh, triangle, at);
			shape.clear();
			for (const Vec2i64& corner : flat) {
				shape.emplace_back(static_cast<double>(corner.x), static_cast<double>(corner.y));
			}
			const bool isWhole = std::ranges::all_of(sides, [&](const CellSide& side) {
				return std::ranges::all_of(shape, [&](const glm::dvec2& corner) { return side.depthOf(corner) >= 0.0; });
			});
			if (isWhole) {
				if (hasArea(flat)) {
					out.push_back(flat);
				}
				continue;
			}
			for (const CellSide& side : sides) {
				clip(shape, side, scratch);
			}
			const auto rounded = [&](std::size_t corner) {
				return Vec2i64{std::llround(shape[corner].x), std::llround(shape[corner].y)};
			};
			for (std::size_t corner = 1; corner + 1 < shape.size(); ++corner) {
				if (const FlatTriangle part{rounded(0), rounded(corner), rounded(corner + 1)}; hasArea(part)) {
					out.push_back(part);
				}
			}
		}
	}

	void SeenCells::appendEdges(const SeenCell& cell, std::int64_t margin, std::vector<FlatEdge>& out) const {
		const Frame		 at = frame(cell);
		const std::array borders{
			CellBorder(planet, cell, 0, false),
			CellBorder(planet, cell, 0, true),
			CellBorder(planet, cell, 1, false),
			CellBorder(planet, cell, 1, true)
		};
		for (const Segment& edge : seen.mesh().meshEdgesNear(box(cell).grown(2 * margin))) {
			double low = 0.0;
			double high = 1.0;
			for (const CellBorder& border : borders) {
				border.clip(edge, static_cast<double>(margin), low, high);
			}
			if (low >= high) {
				continue;
			}
			const glm::dvec3 from(directionOf(edge.start));
			const glm::dvec3 way(directionOf(edge.end) - directionOf(edge.start));
			const Place		 start = low == 0.0 ? edge.start : placeToward(planet, from + way * low);
			const Place		 end = high == 1.0 ? edge.end : placeToward(planet, from + way * high);
			const FlatEdge	 flat{at.toMillimeters(end), at.toMillimeters(start)};
			if (flat.first != flat.second) {
				out.push_back(flat);
			}
		}
	}

} // namespace geometry::globe
