#include "ChunksNear.h"

#include <globe/Frame.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <mutex>
#include <numbers>
#include <tuple>
#include <unordered_set>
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

		// A shape's side, with what it takes to say how far a spot is from it.
		struct Side {
			glm::dvec2 from{0.0};
			glm::dvec2 along{0.0};
			double	   perSquare = 0.0; // 1 / its length squared

			double squaredTo(const glm::dvec2& spot) const {
				const glm::dvec2 out = spot - from;
				const glm::dvec2 gap = along * std::min(std::max(glm::dot(out, along) * perSquare, 0.0), 1.0) - out;
				return glm::dot(gap, gap);
			}

			bool crosses(const Side& other) const {
				const glm::dvec2 out = other.from - from;
				return (cross(along, out) > 0.0) != (cross(along, out + other.along) > 0.0) &&
					   (cross(other.along, -out) > 0.0) != (cross(other.along, along - out) > 0.0);
			}
		};

		void setSides(const Shape& shape, std::vector<Side>& out) {
			out.clear();
			for (std::size_t i = 0; i < shape.size(); ++i) {
				const glm::dvec2 along = shape[(i + 1) % shape.size()] - shape[i];
				const double	 square = glm::dot(along, along);
				out.push_back({.from = shape[i], .along = along, .perSquare = square > 0.0 ? 1.0 / square : 0.0});
			}
		}

		// Its corners and its sides, each from a corner to the next.
		struct Outline {
			Shape			  corners;
			std::vector<Side> sides;
		};
		Outline outlineOf(Shape corners) {
			Outline out{.corners = std::move(corners), .sides = {}};
			setSides(out.corners, out.sides);
			return out;
		}

		double gapTo(const glm::dvec2& spot, const Outline& outline) {
			if (holds(outline.corners, spot)) {
				return 0.0;
			}
			double squared = std::numeric_limits<double>::infinity();
			for (const Side& side : outline.sides) {
				squared = std::min(squared, side.squaredTo(spot));
			}
			return std::sqrt(squared);
		}

		// A chunk's outline in a frame, all of it within `reach` of its middle.
		struct ChunkShape {
			Outline	   outline;
			glm::dvec2 middle{0.0};
			double	   reach = 0.0;
		};

		// `middleGap` is from the chunk's middle, so no gap is wider, and a side further than that from all of the chunk is
		// passed over.
		double gapBetween(const Outline& from, const ChunkShape& chunk, double middleGap) {
			const bool mayMeet = middleGap <= chunk.reach;
			if (mayMeet && (holds(from.corners, chunk.outline.corners.front()) || holds(chunk.outline.corners, from.corners.front()))) {
				return 0.0;
			}
			const double furthest = middleGap + chunk.reach;
			double		 squared = middleGap * middleGap;
			for (const Side& side : from.sides) {
				if (side.squaredTo(chunk.middle) > furthest * furthest) {
					continue;
				}
				for (const Side& other : chunk.outline.sides) {
					if (mayMeet && side.crosses(other)) {
						return 0.0;
					}
					squared = std::min({squared, other.squaredTo(side.from), side.squaredTo(other.from)});
				}
			}
			return std::sqrt(squared);
		}

		double reachOf(const Shape& shape) {
			double reach = 0.0;
			for (const glm::dvec2& corner : shape) {
				reach = std::max(reach, glm::length(corner));
			}
			return reach;
		}

		// The lines between them are kBowMeters off the border at most, or 1.1 m beside a pole, where a row bends most.
		std::vector<glm::dvec3> cornersOf(const GroundChunks& chunks, ChunkName name) {
			constexpr double		kBowMeters = 1.0;
			constexpr std::int64_t	kMostPieces = 16;
			const Meridian			west = chunks.westSide(name);
			const Meridian			east = chunks.eastSide(name);
			std::vector<glm::dvec3> out;
			const auto				addRow = [&](std::int64_t number, bool eastward) {
				const GroundMesh::Row row = chunks.mesh().row(number);
				const std::int64_t	  first = west.nearestPoint(row.points());
				const std::int64_t	  steps = east.nearestPoint(row.points()) - first;
				// Points are about a metre apart, and a row bends as the circle round the pole that it is.
				const double	   fromPole = static_cast<double>(row.points()) / (2.0 * std::numbers::pi);
				const double	   straight = std::sqrt(8.0 * kBowMeters * fromPole);
				const auto		   enough = static_cast<std::int64_t>(std::ceil(static_cast<double>(steps) / straight));
				const std::int64_t pieces = std::min({steps, enough, kMostPieces});
				for (std::int64_t piece = 0; piece <= pieces; ++piece) {
					const std::int64_t along = pieces == 0 ? 0 : steps * (eastward ? piece : pieces - piece) / pieces;
					out.push_back(row.spot(first + along));
				}
			};
			addRow(chunks.firstRow(name.band), true);
			addRow(chunks.lastRow(name.band), false);
			return out;
		}

		glm::dvec3 metersFromCentre(const Place& place) {
			return glm::dvec3(directionOf(place)) / static_cast<double>(geometry::kMillimetersPerMeter);
		}

		ChunkBorders::Border borderOf(const GroundChunks& chunks, ChunkName name) {
			ChunkBorders::Border border{
				.frame = chunks.frame(name),
				.corners = cornersOf(chunks, name),
				.neighbours = chunks.neighbours(name),
			};
			border.middle = metersFromCentre(border.frame.origin());
			Shape			   corners;
			std::vector<Place> places;
			for (const glm::dvec3& corner : border.corners) {
				// Straight through the ground is a millimetre shorter at most.
				border.reachMeters = std::max(border.reachMeters, glm::distance(border.middle, corner) + kChunksNearSlackMeters);
				places.push_back(placeToward(chunks.mesh().planet(), corner));
				const glm::dvec2 at = border.frame.toMeters(places.back());
				border.low = glm::min(border.low, at);
				border.high = glm::max(border.high, at);
				corners.push_back(at);
			}
			constexpr auto kSlackMillimeters = static_cast<std::int64_t>(kChunksNearSlackMeters) * geometry::kMillimetersPerMeter;
			border.box = geometry::globe::boxRound(chunks.mesh().planet(), places).grown(kSlackMillimeters);
			border.insideMeters = std::numeric_limits<double>::infinity();
			for (const Side& side : outlineOf(std::move(corners)).sides) {
				border.insideMeters = std::min(border.insideMeters, std::sqrt(side.squaredTo(glm::dvec2(0.0))) - kChunksNearSlackMeters);
			}
			return border;
		}

		// How far apart the box round an outline and the box round a chunk are: never more than the two are, but for what bends
		// between their frames.
		double boxGap(std::span<const Place> outline, const ChunkBorders::Border& border) {
			glm::dvec2 low(std::numeric_limits<double>::infinity());
			glm::dvec2 high(-std::numeric_limits<double>::infinity());
			for (const Place& corner : outline) {
				const glm::dvec2 at = border.frame.toMeters(corner);
				low = glm::min(low, at);
				high = glm::max(high, at);
			}
			return glm::length(glm::max(glm::max(border.low - high, low - border.high), glm::dvec2(0.0)));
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

	const ChunkBorders::Border& ChunkBorders::Reading::of(ChunkName name) {
		while (true) {
			if (const auto found = borders.entries.find(name); found != borders.entries.end()) {
				const Entry& entry = found->second;
				if (!entry.isAskedFor.load(std::memory_order_relaxed)) {
					entry.isAskedFor.store(true, std::memory_order_relaxed);
				}
				return entry.border;
			}
			lock.unlock();
			borders.keep(name, borderOf(borders.allChunks, name));
			lock.lock();
		}
	}

	void ChunkBorders::keep(ChunkName name, Border border) {
		const std::unique_lock lock(mutex);
		if (newOnes == kNewBeforeDropping) {
			newOnes = 0;
			std::erase_if(entries, [](const auto& entry) { return !entry.second.isAskedFor.exchange(false, std::memory_order_relaxed); });
		}
		if (entries.try_emplace(name, std::move(border)).second) {
			++newOnes;
			++made;
		}
	}

	std::size_t ChunkBorders::kept() const {
		const std::shared_lock lock(mutex);
		return entries.size();
	}

	std::vector<ChunkNear>
	chunksNear(ChunkBorders& borders, std::span<const Place> outline, double meters, const GroundAhead& ahead, const ChunksHeld& held) {
		assert(!outline.empty());
		const GroundChunks& chunks = borders.chunks();
		const ChunkName		first = chunks.chunkAt(outline.front());
		const bool			isMoving = ahead.meters != glm::dvec2(0.0);

		ChunkBorders::Reading reading(borders);
		if (outline.size() == 1 && !isMoving) {
			// Most searches are for a few metres round a place, and end here.
			const ChunkBorders::Border& border = reading.of(first);
			const double				most = held.names.empty() ? meters : std::max(meters, held.meters);
			if (glm::distance(border.middle, metersFromCentre(outline.front())) + most + kChunksNearSlackMeters < border.insideMeters) {
				return {{.name = first}};
			}
		}

		const Frame frame(chunks.mesh().planet(), middleOf(chunks.mesh().planet(), outline));
		Shape		given;
		for (const Place& corner : outline) {
			given.push_back(frame.toMeters(corner));
		}
		const Outline region = outlineOf(given);
		const Outline path = isMoving ? outlineOf(swept(given, ahead.meters)) : Outline{};
		const double  radius = chunks.mesh().rows().radiusMeters();
		const double  regionReach = reachOf(region.corners);
		const double  pathReach = reachOf(path.corners);

		// Frame::toMeters, with no whole numbers to go through.
		const glm::dvec3 origin = metersFromCentre(frame.origin());
		const auto		 flat = [&](const glm::dvec3& spot) {
			  const double	   height = glm::dot(spot, frame.up()) / radius;
			  const glm::dvec3 gap = spot - origin;
			  return height > 0.0 ? glm::dvec2(glm::dot(gap, frame.east()), glm::dot(gap, frame.south())) / height
								  : glm::dvec2(std::numeric_limits<double>::infinity());
		};

		// A frame shows what is off its middle too long, at `reach` by this much at most.
		const auto shortened = [&](double flatMeters, double reach) {
			return flatMeters / (1.0 + (reach / radius) * (reach / radius));
		};

		// Within this of each other, two frames show a gap alike to a few centimetres.
		constexpr double kAlikeMeters = 5000.0;

		std::vector<ChunkNear>						 out;
		std::vector<ChunkName>						 waiting{first};
		std::unordered_set<ChunkName> seen{waiting.front()};
		for (const ChunkName& name : held.names) {
			if (seen.insert(name).second) {
				waiting.push_back(name);
			}
		}
		ChunkShape shape;
		while (!waiting.empty()) {
			const ChunkName name = waiting.back();
			waiting.pop_back();
			const ChunkBorders::Border& border = reading.of(name);
			const double				most = std::ranges::binary_search(held.names, name) ? std::max(held.meters, meters) : meters;

			// One held from before a jump can be anywhere, and a frame is no good for what is far round the planet.
			if (glm::distance(border.middle, origin) - border.reachMeters >
				std::max(regionReach + most, pathReach + ahead.marginMeters) + kChunksNearSlackMeters) {
				continue;
			}

			// By its middle alone most are known to be too far off, near enough, or to have ground inside.
			shape.middle = flat(border.middle);
			const double middleReach = glm::length(shape.middle);
			const double middleGap = gapTo(shape.middle, region);
			const double middleToPath = isMoving && middleGap > ahead.marginMeters ? gapTo(shape.middle, path) : middleGap;
			const auto	 isPast = [&](double flatMeters, double fromReach, double limit) {
				  return shortened(flatMeters, std::max(fromReach, middleReach)) - border.reachMeters > limit;
			};
			const bool mayBeAhead = isMoving && !isPast(middleToPath, pathReach, ahead.marginMeters);
			if (isPast(middleGap, regionReach, most) && !mayBeAhead) {
				continue;
			}
			if (!mayBeAhead && regionReach + middleReach < kAlikeMeters && boxGap(outline, border) > most + 2.0 * kChunksNearSlackMeters) {
				continue;
			}

			const bool hasAll = outline.size() == 1 && name == first;
			double	   shapeReach = 0.0; // from the frame's origin
			if (!hasAll) {
				Shape& corners = shape.outline.corners;
				corners.clear();
				shape.reach = 0.0;
				for (const glm::dvec3& corner : border.corners) {
					corners.push_back(flat(corner));
					shape.reach = std::max(shape.reach, glm::length(corners.back() - shape.middle));
					shapeReach = std::max(shapeReach, glm::length(corners.back()));
				}
				setSides(corners, shape.outline.sides);
			}
			const auto gapFrom = [&](double flatMeters, double fromReach) {
				return std::max(0.0, shortened(flatMeters, std::max(fromReach, shapeReach)) - kChunksNearSlackMeters);
			};
			const double gap = hasAll || middleGap == 0.0 ? 0.0 : gapFrom(gapBetween(region, shape, middleGap), regionReach);
			// The path has all of the outline in it.
			const bool isAhead = mayBeAhead && (std::min(gap, middleToPath) <= ahead.marginMeters ||
												gapFrom(gapBetween(path, shape, middleToPath), pathReach) <= ahead.marginMeters);
			if (gap > most && !isAhead) {
				continue;
			}
			out.push_back(
				{.name = name,
				 .meters = gap,
				 .metersFromMiddle = outline.size() == 1 ? gap : gapFrom(gapTo(glm::dvec2(0.0), shape.outline), 0.0),
				 .isAhead = isAhead}
			);
			if (gap > meters && !isAhead) {
				continue;
			}
			for (const ChunkName& next : border.neighbours) {
				if (seen.insert(next).second) {
					waiting.push_back(next);
				}
			}
		}
		std::ranges::sort(out, {}, [](const ChunkNear& chunk) { return std::tuple(chunk.metersFromMiddle, chunk.name); });
		return out;
	}

	std::vector<ChunkNear> chunksNear(const GroundChunks& chunks, std::span<const Place> outline, double meters, const GroundAhead& ahead) {
		ChunkBorders borders(chunks);
		return chunksNear(borders, outline, meters, ahead);
	}

} // namespace world::globe
