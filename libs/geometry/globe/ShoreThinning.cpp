#include "ShoreThinning.h"

#include "../core/Vec2i64.h"
#include "PlacePredicates.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <utility>

namespace geometry::globe {

	namespace {

		constexpr double kToleranceMillimeters = kShoreToleranceMeters * kMillimetersPerMeter;
		constexpr double kLongestMillimeters = kLongestThinnedLineMeters * kMillimetersPerMeter;

		using Numbers = std::array<std::int64_t, 3>;

		Numbers numbersOf(const Place& place) {
			return {place.x, place.y, place.z};
		}

		std::int64_t radiusOf(const Place& place) {
			return std::max({std::abs(place.x), std::abs(place.y), std::abs(place.z)});
		}

		// Millimetres from the planet's centre, good to about a hundred-thousandth of one.
		glm::dvec3 groundSpot(const Place& place) {
			const glm::dvec3 toward(directionOf(place));
			return toward * (static_cast<double>(radiusOf(place)) / std::sqrt(glm::dot(toward, toward)));
		}

		double squaredGap(const glm::dvec3& from, const glm::dvec3& to) {
			const glm::dvec3 gap = to - from;
			return glm::dot(gap, gap);
		}

		double squaredGapToLine(const glm::dvec3& spot, const glm::dvec3& from, const glm::dvec3& to) {
			const glm::dvec3 line = to - from;
			const double	 share = std::clamp(glm::dot(spot - from, line) / glm::dot(line, line), 0.0, 1.0);
			return squaredGap(spot, from + line * share);
		}

		// Corners by cubes of their numbers.
		class CornerCubes {
		  public:
			explicit CornerCubes(const std::vector<Place>& places) {
				cubes.reserve(places.size());
				for (std::size_t corner = 0; corner < places.size(); ++corner) {
					cubes.emplace_back(cubeOf(numbersOf(places[corner])), corner);
				}
				std::sort(cubes.begin(), cubes.end());
			}

			// Whether `matches` is true of any corner in the cubes that a triangle on the ground reaches into.
			template <typename Matches>
			bool anyNear(const std::array<Place, 3>& triangle, const Matches& matches) const {
				Numbers low = numbersOf(triangle[0]);
				Numbers high = low;
				for (const Place& place : triangle) {
					const Numbers numbers = numbersOf(place);
					for (std::size_t axis = 0; axis < 3; ++axis) {
						low[axis] = std::min(low[axis], numbers[axis]);
						high[axis] = std::max(high[axis], numbers[axis]);
					}
				}
				const std::int64_t radius = radiusOf(triangle[0]);
				bool			   onOneFace = false;
				std::int64_t	   widest = 0;
				for (std::size_t axis = 0; axis < 3; ++axis) {
					onOneFace = onOneFace || (low[axis] == high[axis] && std::abs(low[axis]) == radius);
					widest = std::max(widest, high[axis] - low[axis]);
				}
				// A triangle folded over the cube's edge stands out past its corners, by little more than its own size.
				const std::int64_t past = onOneFace ? 0 : 2 * widest;
				for (std::size_t axis = 0; axis < 3; ++axis) {
					low[axis] -= past;
					high[axis] += past;
				}
				const Numbers first = cubeOf(low);
				const Numbers last = cubeOf(high);
				for (std::int64_t x = first[0]; x <= last[0]; ++x) {
					for (std::int64_t y = first[1]; y <= last[1]; ++y) {
						auto at = std::lower_bound(cubes.begin(), cubes.end(), std::pair{Numbers{x, y, first[2]}, std::size_t{0}});
						for (; at != cubes.end() && at->first <= Numbers{x, y, last[2]}; ++at) {
							if (matches(at->second)) {
								return true;
							}
						}
					}
				}
				return false;
			}

		  private:
			static Numbers cubeOf(const Numbers& numbers) {
				constexpr int kCubeBits = 11; // about 2 m
				return {numbers[0] >> kCubeBits, numbers[1] >> kCubeBits, numbers[2] >> kCubeBits};
			}

			std::vector<std::pair<Numbers, std::size_t>> cubes;
		};

		std::vector<Place> cornersOf(std::span<const ShoreLink> shores, std::span<const ShoreLink> borders) {
			std::vector<Place> corners;
			corners.reserve(2 * (shores.size() + borders.size()));
			for (const std::span<const ShoreLink> links : {shores, borders}) {
				for (const ShoreLink& link : links) {
					corners.push_back(link.from);
					corners.push_back(link.to);
				}
			}
			std::sort(corners.begin(), corners.end());
			corners.erase(std::unique(corners.begin(), corners.end()), corners.end());
			return corners;
		}

		class Thinning {
		  public:
			Thinning(std::span<const ShoreLink> shoreLinks, std::span<const ShoreLink> borders)
				: shores(shoreLinks),
				  places(cornersOf(shoreLinks, borders)),
				  cubes(places),
				  corners(places.size()) {
				for (std::size_t corner = 0; corner < places.size(); ++corner) {
					corners[corner].spot = groundSpot(places[corner]);
					corners[corner].number = std::hash<Place>{}(places[corner]);
				}
				std::vector<int> arriving(places.size(), 0);
				std::vector<int> leaving(places.size(), 0);
				for (const ShoreLink& link : shores) {
					const std::size_t from = indexOf(link.from);
					const std::size_t to = indexOf(link.to);
					++leaving[from];
					++arriving[to];
					corners[from].next = corners[from].nextAsCut = to;
					corners[to].previous = corners[to].previousAsCut = from;
				}
				for (std::size_t corner = 0; corner < places.size(); ++corner) {
					corners[corner].free = arriving[corner] == 1 && leaving[corner] == 1;
				}
				for (const ShoreLink& link : borders) {
					corners[indexOf(link.from)].free = false;
					corners[indexOf(link.to)].free = false;
				}
			}

			void run() {
				std::vector<std::size_t> left;
				for (std::size_t corner = 0; corner < corners.size(); ++corner) {
					if (corners[corner].free) {
						left.push_back(corner);
					}
				}
				std::vector<std::size_t> going;
				for (int round = 0; round < kThinningRounds; ++round) {
					for (const std::size_t corner : left) {
						corners[corner].canGo = canGo(corner);
					}
					going.clear();
					for (const std::size_t corner : left) {
						if (corners[corner].canGo && goesBefore(corner, corners[corner].previous) &&
							goesBefore(corner, corners[corner].next)) {
							going.push_back(corner);
						}
					}
					if (going.empty()) {
						return;
					}
					for (const std::size_t corner : going) {
						drop(corner);
					}
					std::erase_if(left, [this](std::size_t corner) { return corners[corner].dropped; });
				}
			}

			std::vector<ThinnedLink> result() const {
				std::vector<ThinnedLink> thinned;
				for (std::size_t first = 0; first < shores.size(); ++first) {
					if (corners[indexOf(shores[first].from)].dropped) {
						continue;
					}
					std::size_t to = indexOf(shores[first].to);
					while (corners[to].dropped) {
						to = corners[to].nextAsCut;
					}
					thinned.push_back({{shores[first].from, places[to]}, first});
				}
				return thinned;
			}

		  private:
			struct Corner {
				glm::dvec3	spot{0.0};
				std::size_t number = 0;
				// Along the shore. They mean something only for a free corner, which has one of each.
				std::size_t previous = 0;
				std::size_t next = 0;
				std::size_t previousAsCut = 0;
				std::size_t nextAsCut = 0;
				bool		free = false; // on one shore and no border
				bool		canGo = false;
				bool		dropped = false;
			};

			std::size_t indexOf(const Place& place) const {
				return static_cast<std::size_t>(std::lower_bound(places.begin(), places.end(), place) - places.begin());
			}

			bool isShort(std::size_t from, std::size_t to) const {
				return squaredGap(corners[from].spot, corners[to].spot) <= kLongestMillimeters * kLongestMillimeters;
			}

			bool goesBefore(std::size_t corner, std::size_t neighbour) const {
				return !corners[neighbour].canGo ||
					   std::pair(corners[corner].number, corner) < std::pair(corners[neighbour].number, neighbour);
			}

			bool canGo(std::size_t corner) const {
				const std::size_t before = corners[corner].previous;
				const std::size_t after = corners[corner].next;
				return isShort(before, corner) && isShort(corner, after) && isShort(before, after) && staysALoop(before, after) &&
					   staysNear(corner, before, after) && nothingBetween(corner, before, after);
			}

			// Whether the new line would be the only one between its two ends. With both ends held in place that can hang on
			// what lies over a border, so then the corner stays.
			bool staysALoop(std::size_t before, std::size_t after) const {
				const bool beforeIsFree = corners[before].free;
				if (!beforeIsFree && !corners[after].free) {
					return false;
				}
				const std::size_t across = beforeIsFree ? corners[before].previous : corners[after].next;
				if (across == (beforeIsFree ? after : before)) {
					return false;
				}
				// The corner across a loop of four could go in the same round.
				return !corners[across].free || corners[across].previous != after || corners[across].next != before ||
					   !isShort(after, across) || !isShort(across, before);
			}

			bool staysNear(std::size_t corner, std::size_t before, std::size_t after) const {
				const auto near = [&](std::size_t dropped) {
					return squaredGapToLine(corners[dropped].spot, corners[before].spot, corners[after].spot) <=
						   kToleranceMillimeters * kToleranceMillimeters;
				};
				for (std::size_t at = corner; at != before; at = corners[at].previousAsCut) {
					if (!near(at)) {
						return false;
					}
				}
				for (std::size_t at = corners[corner].nextAsCut; at != after; at = corners[at].nextAsCut) {
					if (!near(at)) {
						return false;
					}
				}
				return true;
			}

			bool nothingBetween(std::size_t corner, std::size_t before, std::size_t after) const {
				const Side turn = sideOf(places[before], places[corner], places[after]);
				if (turn == Side::On) {
					return true; // the new line lies on the old two, which nothing touches
				}
				const auto inTriangle = [&](std::size_t other) {
					if (corners[other].dropped || other == corner || other == before || other == after) {
						return false;
					}
					const auto within = [&](std::size_t from, std::size_t to) {
						const Side side = sideOf(places[from], places[to], places[other]);
						return side == turn || side == Side::On;
					};
					return within(before, corner) && within(corner, after) && within(after, before);
				};
				return !cubes.anyNear({places[before], places[corner], places[after]}, inTriangle);
			}

			void drop(std::size_t corner) {
				const std::size_t before = corners[corner].previous;
				const std::size_t after = corners[corner].next;
				corners[corner].dropped = true;
				corners[before].next = after;
				corners[after].previous = before;
			}

			std::span<const ShoreLink> shores;
			std::vector<Place>		   places;
			CornerCubes				   cubes;
			std::vector<Corner>		   corners;
		};

	} // namespace

	std::vector<ThinnedLink> thinShores(std::span<const ShoreLink> shores, std::span<const ShoreLink> borders) {
		Thinning thinning(shores, borders);
		thinning.run();
		return thinning.result();
	}

} // namespace geometry::globe
