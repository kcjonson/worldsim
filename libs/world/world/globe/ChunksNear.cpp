#include "ChunksNear.h"

#include <globe/Frame.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <set>
#include <tuple>
#include <utility>

namespace world::globe {

	using geometry::globe::Frame;
	using geometry::globe::Place;

	namespace {

		using Shape = std::vector<glm::dvec2>;

		double cross(const glm::dvec2& first, const glm::dvec2& second) {
			return first.x * second.y - first.y * second.x;
		}

		bool holds(const Shape& shape, const glm::dvec2& spot) {
			bool inside = false;
			for (std::size_t i = 0; i < shape.size(); ++i) {
				const glm::dvec2 from = shape[i] - spot;
				const glm::dvec2 to = shape[(i + 1) % shape.size()] - spot;
				if ((from.y > 0.0) != (to.y > 0.0) && (cross(from, to) > 0.0) == (to.y > from.y)) {
					inside = !inside;
				}
			}
			return inside;
		}

		double fromLine(const glm::dvec2& spot, const glm::dvec2& from, const glm::dvec2& to) {
			const glm::dvec2 along = to - from;
			const double	 length = glm::dot(along, along);
			const double	 share = length > 0.0 ? std::clamp(glm::dot(spot - from, along) / length, 0.0, 1.0) : 0.0;
			return glm::length(from + along * share - spot);
		}

		bool linesCross(const glm::dvec2& from, const glm::dvec2& to, const glm::dvec2& otherFrom, const glm::dvec2& otherTo) {
			const glm::dvec2 along = to - from;
			const glm::dvec2 other = otherTo - otherFrom;
			return (cross(along, otherFrom - from) > 0.0) != (cross(along, otherTo - from) > 0.0) &&
				   (cross(other, from - otherFrom) > 0.0) != (cross(other, to - otherFrom) > 0.0);
		}

		double gapBetween(const Shape& first, const Shape& second) {
			if (holds(first, second.front()) || holds(second, first.front())) {
				return 0.0;
			}
			double gap = std::numeric_limits<double>::infinity();
			for (std::size_t i = 0; i < first.size(); ++i) {
				const glm::dvec2& from = first[i];
				const glm::dvec2& to = first[(i + 1) % first.size()];
				for (std::size_t j = 0; j < second.size(); ++j) {
					const glm::dvec2& otherFrom = second[j];
					const glm::dvec2& otherTo = second[(j + 1) % second.size()];
					if (linesCross(from, to, otherFrom, otherTo)) {
						return 0.0;
					}
					gap = std::min({gap, fromLine(from, otherFrom, otherTo), fromLine(otherFrom, from, to)});
				}
			}
			return gap;
		}

		double reachOf(const Shape& shape) {
			double reach = 0.0;
			for (const glm::dvec2& corner : shape) {
				reach = std::max(reach, glm::length(corner));
			}
			return reach;
		}

		// Its border by a few of its points. Beside a pole, where a row bends most, the lines between them are 1.1 m off it.
		Shape shapeOf(const GroundChunks& chunks, ChunkName name, const Frame& frame) {
			constexpr std::int64_t kPieces = 16;
			const Meridian		   west = chunks.westSide(name);
			const Meridian		   east = chunks.eastSide(name);
			Shape				   out;
			const auto			   addRow = [&](std::int64_t number, bool eastward) {
				const GroundMesh::Row row = chunks.mesh().row(number);
				const std::int64_t	  first = west.nearestPoint(row.points());
				const std::int64_t	  steps = east.nearestPoint(row.points()) - first;
				const std::int64_t	  pieces = std::min(steps, kPieces);
				for (std::int64_t piece = 0; piece <= pieces; ++piece) {
					const std::int64_t along = pieces == 0 ? 0 : steps * (eastward ? piece : pieces - piece) / pieces;
					out.push_back(frame.toMeters(placeToward(chunks.mesh().planet(), row.spot(first + along))));
				}
			};
			addRow(chunks.firstRow(name.band), true);
			addRow(chunks.lastRow(name.band), false);
			return out;
		}

		Place middleOf(const geometry::globe::Planet& planet, std::span<const Place> outline) {
			if (outline.size() == 1) {
				return outline.front();
			}
			glm::dvec3 sum(0.0);
			for (const Place& corner : outline) {
				sum += glm::normalize(glm::dvec3(directionOf(corner)));
			}
			return placeToward(planet, sum);
		}

		// The convex shape round all that a shape passes over as it moves by `ahead`.
		Shape swept(const Shape& shape, const glm::dvec2& ahead) {
			Shape spots = shape;
			for (const glm::dvec2& spot : shape) {
				spots.push_back(spot + ahead);
			}
			std::ranges::sort(spots, {}, [](const glm::dvec2& spot) { return std::pair(spot.x, spot.y); });
			Shape out;
			for (int side = 0; side < 2; ++side) { // going east, and coming back
				const std::size_t first = out.size();
				for (const glm::dvec2& spot : spots) {
					while (out.size() > first + 1 && cross(out.back() - out[out.size() - 2], spot - out.back()) <= 0.0) {
						out.pop_back();
					}
					out.push_back(spot);
				}
				out.pop_back(); // the other side begins there
				std::ranges::reverse(spots);
			}
			return out;
		}

	} // namespace

	std::vector<ChunkNear> chunksNear(const GroundChunks& chunks, std::span<const Place> outline, double meters, const GroundAhead& ahead) {
		assert(!outline.empty());
		const Frame frame(chunks.mesh().planet(), middleOf(chunks.mesh().planet(), outline));
		Shape		region;
		for (const Place& corner : outline) {
			region.push_back(frame.toMeters(corner));
		}
		const Shape	 middle{glm::dvec2(0.0)};
		const bool	 isMoving = ahead.meters != glm::dvec2(0.0);
		const Shape	 path = isMoving ? swept(region, ahead.meters) : Shape{};
		const double radius = chunks.mesh().rows().radiusMeters();
		const double regionReach = reachOf(region);
		const double pathReach = reachOf(path);

		std::vector<ChunkNear> out;
		std::vector<ChunkName> waiting{chunks.chunkAt(outline.front())};
		std::set<ChunkName>	   seen{waiting.front()};
		while (!waiting.empty()) {
			const ChunkName name = waiting.back();
			waiting.pop_back();
			const Shape shape = shapeOf(chunks, name, frame);
			// A frame shows what is off its middle too long, at `reach` by this much at most.
			const double shapeReach = reachOf(shape);
			const auto	 gapTo = [&](const Shape& from, double fromReach) {
				  const double reach = std::max(fromReach, shapeReach) / radius;
				  return std::max(0.0, gapBetween(from, shape) / (1.0 + reach * reach) - kChunksNearSlackMeters);
			};
			const double gap = gapTo(region, regionReach);
			const bool	 isAhead = isMoving && gapTo(path, pathReach) <= ahead.marginMeters;
			if (gap > meters && !isAhead) {
				continue;
			}
			out.push_back(
				{.name = name, .meters = gap, .metersFromMiddle = outline.size() == 1 ? gap : gapTo(middle, 0.0), .isAhead = isAhead}
			);
			for (const ChunkName& next : chunks.neighbours(name)) {
				if (seen.insert(next).second) {
					waiting.push_back(next);
				}
			}
		}
		std::ranges::sort(out, {}, [](const ChunkNear& chunk) { return std::tuple(chunk.metersFromMiddle, chunk.name); });
		return out;
	}

} // namespace world::globe
