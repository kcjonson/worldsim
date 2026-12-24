#include "ShorePoints.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>

namespace world::globe {

	using geometry::globe::Frame;
	using geometry::globe::Place;
	using geometry::globe::ShoreLink;

	namespace {

		constexpr double	  kRoomMeters = 0.1; // to any other shore
		constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

		// Links joined end to end.
		struct Stretches {
			std::vector<std::size_t> next; // the link that goes on from each, or kNone
			std::vector<char>		 isFirst;
		};

		// Where other shores touch it a stretch ends.
		Stretches stretchesOf(std::span<const ShoreLink> shores) {
			std::vector<Place> ends;
			ends.reserve(shores.size());
			for (const ShoreLink& shore : shores) {
				ends.push_back(shore.to);
			}
			std::ranges::sort(ends);
			Stretches out{.next = std::vector<std::size_t>(shores.size(), kNone), .isFirst = std::vector<char>(shores.size(), 1)};
			for (std::size_t i = 0; i < shores.size(); ++i) {
				const auto onward = std::ranges::equal_range(shores, shores[i].to, std::less(), &ShoreLink::from);
				if (onward.size() == 1 && std::ranges::equal_range(ends, shores[i].to).size() == 1) {
					out.next[i] = static_cast<std::size_t>(onward.begin() - shores.begin());
					out.isFirst[out.next[i]] = 0;
				}
			}
			return out;
		}

	} // namespace

	std::vector<Place> shorePoints(const Frame& frame, std::span<const ShoreLink> shores, const WaterIndex& water) {
		struct Piece {
			glm::dvec2 from{0.0};
			glm::dvec2 along{0.0};
			double	   length = 0.0;
		};
		struct Spot {
			double south = 0.0;
			Place  place;
		};
		const Stretches	   stretches = stretchesOf(shores);
		std::vector<char>  isDone(shores.size(), 0);
		std::vector<Piece> pieces;
		std::vector<Spot>  spots;

		const auto walkFrom = [&](std::size_t first) {
			pieces.clear();
			double length = 0.0;
			for (std::size_t link = first; link != kNone && isDone[link] == 0; link = stretches.next[link]) {
				isDone[link] = 1;
				const glm::dvec2 from = frame.toMeters(shores[link].from);
				const glm::dvec2 along = frame.toMeters(shores[link].to) - from;
				pieces.push_back({.from = from, .along = along, .length = glm::length(along)});
				length += pieces.back().length;
			}
			const std::int64_t count = std::max<std::int64_t>(std::llround(length / kShorePointSpacingMeters), 1);
			const double	   step = length / static_cast<double>(count);
			double			   walked = 0.0;
			std::int64_t	   done = 0;
			for (const Piece& piece : pieces) {
				for (; done < count && (static_cast<double>(done) + 0.5) * step <= walked + piece.length; ++done) {
					const glm::dvec2 way = piece.along / piece.length;
					const glm::dvec2 landward(-way.y, way.x); // to the right seen from above, as y runs south
					const glm::dvec2 foot = piece.from + way * ((static_cast<double>(done) + 0.5) * step - walked);
					const glm::dvec2 stand = foot + landward * kShorePointOffsetMeters;
					if (!water.crossesShore(foot + landward * 0.001, stand) && std::isinf(water.metersToShore(stand, kRoomMeters))) {
						const Place place = frame.toPlace(stand);
						spots.push_back({.south = frame.toMeters(place).y, .place = place});
					}
				}
				walked += piece.length;
			}
		};
		for (std::size_t link = 0; link < shores.size(); ++link) {
			if (stretches.isFirst[link] != 0) {
				walkFrom(link);
			}
		}
		// What is left goes right round, and begins at the first of its links in order, whichever way it was found.
		for (std::size_t link = 0; link < shores.size(); ++link) {
			if (isDone[link] == 0) {
				walkFrom(link);
			}
		}

		std::ranges::sort(spots, [](const Spot& one, const Spot& other) {
			return one.south != other.south ? one.south < other.south : one.place < other.place;
		});
		std::vector<Place> out;
		out.reserve(spots.size());
		for (const Spot& spot : spots) {
			out.push_back(spot.place);
		}
		return out;
	}

} // namespace world::globe
