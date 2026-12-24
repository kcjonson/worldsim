#include "GroundSurvey.h"

#include <world/globe/GroundAmounts.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

namespace world_sim::walk {

	namespace {

		constexpr double kSquareMeters = 0.5;
		constexpr int	 kEdgeSquares = 2;
		constexpr int	 kShoreSquares = 4;

		using worldview::globe::ChunkPicture;
		using worldview::globe::ShorePicture;

		// Metres to the shore, below 0 in the water.
		double shoreMeters(const ShorePicture& shore, const glm::dvec2& flat) {
			const glm::dvec2 at = (flat - shore.tiles.origin) / shore.tiles.metersPerSquare;
			const glm::ivec2 tile(glm::floor(at));
			const int		 number = shore.tileAt[shore.tiles.at(tile.x, tile.y)];
			if (number < shore.firstShore) {
				return -ShorePicture::kDistanceRange; // out in a river
			}
			const glm::ivec2 texel(
				(at - glm::dvec2(tile)) * shore.tiles.metersPerSquare * static_cast<double>(ShorePicture::kDistancesPerMeter) + 1.0
			);
			return shore.distances.texels[shore.distances.at(number - shore.firstShore, texel.x, texel.y)];
		}

		// Between the mesh points round a place, by the amounts of the two rows it is between.
		std::uint8_t groundBetweenPoints(const ChunkPicture& chunk, const glm::dvec3& direction) {
			const double fromAxis = std::hypot(chunk.up.x, chunk.up.y);
			const double latitude = std::atan2(direction.z, std::hypot(direction.x, direction.y));
			const double row = (latitude - std::atan2(chunk.up.z, fromAxis)) * chunk.radiusMeters + static_cast<double>(chunk.originRow);
			const double ahead = (direction.x * chunk.up.x + direction.y * chunk.up.y) / fromAxis;
			const double east = std::atan2(glm::dot(direction, chunk.east), ahead);

			const auto		 strip = static_cast<std::size_t>(std::clamp(std::floor(row), 0.0, static_cast<double>(chunk.rows.size() - 1)));
			const double	 share = std::clamp(row - static_cast<double>(strip), 0.0, 1.0);
			const glm::dvec4 lines(chunk.rows[strip]);

			std::array<double, world::globe::kGroundSurfaces.size()> amounts{};
			for (const int northern : {0, 1}) {
				const double column = lines[2 * northern] + east * std::max(lines[2 * northern + 1], 0.0);
				const double part = column - std::floor(column);
				for (const int next : {0, 1}) {
					const int			at = std::clamp(static_cast<int>(std::floor(column)) + next, 0, chunk.pointsSize.x - 1);
					const std::uint16_t point =
						chunk.points
							[(strip + static_cast<std::size_t>(northern)) * static_cast<std::size_t>(chunk.pointsSize.x) +
							 static_cast<std::size_t>(at)];
					const double weight = (northern == 1 ? share : 1.0 - share) * (next == 1 ? part : 1.0 - part);
					// As far into the one as out of the other.
					const double into = (point >> 8U) + 128;
					amounts[point & 15U] += weight * into;
					amounts[point >> 4U & 15U] += weight * (255.0 - into);
				}
			}
			return static_cast<std::uint8_t>(std::ranges::max_element(amounts) - amounts.begin());
		}

	} // namespace

	double GroundShares::furthestFrom(const GroundShares& other) const {
		return std::max({std::abs(edge - other.edge), std::abs(water - other.water), std::abs(shore - other.shore)});
	}

	void GroundSurvey::Sums::add(const std::vector<bool>& marked, const glm::ivec2& count) {
		columns = static_cast<std::size_t>(count.x) + 1;
		sums.assign(columns * (static_cast<std::size_t>(count.y) + 1), 0);
		std::size_t square = 0;
		for (std::size_t row = 1; row <= static_cast<std::size_t>(count.y); ++row) {
			std::uint32_t inRow = 0;
			for (std::size_t column = 1; column < columns; ++column) {
				inRow += marked[square++] ? 1 : 0;
				sums[row * columns + column] = sums[(row - 1) * columns + column] + inRow;
			}
		}
	}

	std::uint32_t GroundSurvey::Sums::in(const glm::ivec2& from, const glm::ivec2& to) const {
		const auto at = [&](int column, int row) {
			return sums[static_cast<std::size_t>(row) * columns + static_cast<std::size_t>(column)];
		};
		return at(to.x, to.y) + at(from.x, from.y) - at(from.x, to.y) - at(to.x, from.y);
	}

	GroundSurvey::GroundSurvey(const glm::dvec2& size, const KindAt& kindAt)
		: whole(size),
		  count(glm::ceil(size / kSquareMeters)) {
		const auto squareAt = [&](int column, int row) {
			return static_cast<std::size_t>(row) * static_cast<std::size_t>(count.x) + static_cast<std::size_t>(column);
		};
		const std::size_t		  squares = static_cast<std::size_t>(count.x) * static_cast<std::size_t>(count.y);
		std::vector<std::uint8_t> kinds(squares);
		std::vector<bool>		  isWater(squares);
		for (int row = 0; row < count.y; ++row) {
			for (int column = 0; column < count.x; ++column) {
				const std::size_t square = squareAt(column, row);
				kinds[square] = kindAt((glm::dvec2(column, row) + 0.5) * kSquareMeters - 0.5 * whole);
				isWater[square] = kinds[square] == kWater;
			}
		}

		std::vector<bool> nearEdge(squares);
		std::vector<bool> nearShore(squares);
		const auto		  mark = [&](std::vector<bool>& marked, int column, int row, int reach) {
			   for (int y = std::max(0, row - reach); y <= std::min(count.y - 1, row + reach); ++y) {
				   for (int x = std::max(0, column - reach); x <= std::min(count.x - 1, column + reach); ++x) {
					   const int gap = (x - column) * (x - column) + (y - row) * (y - row);
					   if (gap <= reach * reach) {
						   marked[squareAt(x, y)] = true;
					   }
				   }
			   }
		};
		// Each side of a line between two kinds marks its own squares and the other's: one less than the reach is past the line.
		const auto meet = [&](int column, int row, int nextColumn, int nextRow) {
			const std::uint8_t here = kinds[squareAt(column, row)];
			const std::uint8_t next = kinds[squareAt(nextColumn, nextRow)];
			if (here == next) {
				return;
			}
			const bool		   isShore = here == kWater || next == kWater;
			std::vector<bool>& marked = isShore ? nearShore : nearEdge;
			const int		   reach = (isShore ? kShoreSquares : kEdgeSquares) - 1;
			mark(marked, column, row, reach);
			mark(marked, nextColumn, nextRow, reach);
		};
		for (int row = 0; row < count.y; ++row) {
			for (int column = 0; column < count.x; ++column) {
				if (column + 1 < count.x) {
					meet(column, row, column + 1, row);
				}
				if (row + 1 < count.y) {
					meet(column, row, column, row + 1);
				}
			}
		}
		for (std::size_t square = 0; square < squares; ++square) {
			nearEdge[square] = nearEdge[square] && !isWater[square];
		}
		edges.add(nearEdge, count);
		water.add(isWater, count);
		shores.add(nearShore, count);
	}

	GroundShares GroundSurvey::in(const glm::dvec2& middle, const glm::dvec2& view) const {
		const glm::ivec2 from(glm::round((middle + 0.5 * (whole - view)) / kSquareMeters));
		const glm::ivec2 to(glm::round((middle + 0.5 * (whole + view)) / kSquareMeters));
		assert(glm::all(glm::greaterThanEqual(from, glm::ivec2(0))) && glm::all(glm::lessThanEqual(to, count)));
		const double squares = static_cast<double>(to.x - from.x) * (to.y - from.y);
		return {.edge = edges.in(from, to) / squares, .water = water.in(from, to) / squares, .shore = shores.in(from, to) / squares};
	}

	std::vector<AlikeViews> alikeViews(
		const GroundSurvey& one,
		const GroundSurvey& other,
		const glm::dvec2&	view,
		double GroundShares::* share,
		std::size_t			   count
	) {
		constexpr double kNearEnough = 0.05; // to the share looked for, or half of that if less, so that some is never none
		struct View {
			glm::dvec2	 at{0.0};
			GroundShares shares;
		};
		const auto viewsOf = [&](const GroundSurvey& country) {
			constexpr double  kMost = 48.0; // places each way
			const glm::dvec2  room = country.size() - view;
			const glm::ivec2  steps(glm::clamp(glm::ceil(room / (0.25 * view)), glm::dvec2(1.0), glm::dvec2(kMost)));
			std::vector<View> out;
			for (int row = 0; row <= steps.y; ++row) {
				for (int column = 0; column <= steps.x; ++column) {
					const glm::dvec2 at = (glm::dvec2(column, row) / glm::dvec2(steps) - 0.5) * room;
					out.push_back({.at = at, .shares = country.in(at, view)});
				}
			}
			return out;
		};
		// From one of those places on to any beside it that is more like `aim`, by shorter and shorter steps.
		const auto closer = [&](View from, const GroundShares& aim) {
			const glm::dvec2 most = 0.5 * (one.size() - view);
			for (double step = 0.25 * view.x; step >= 0.5 * kSquareMeters; step *= 0.5) {
				const glm::dvec2 middle = from.at;
				for (int row = -2; row <= 2; ++row) {
					for (int column = -2; column <= 2; ++column) {
						const glm::dvec2   at = glm::clamp(middle + glm::dvec2(column, row) * step, -most, most);
						const GroundShares shares = one.in(at, view);
						if (shares.furthestFrom(aim) < from.shares.furthestFrom(aim)) {
							from = {.at = at, .shares = shares};
						}
					}
				}
			}
			return from;
		};
		std::vector<View> ones = viewsOf(one);
		std::vector<View> others = viewsOf(other);
		std::ranges::sort(others, {}, [&](const View& each) { return each.shares.*share; });
		const auto some = std::ranges::find_if(others, [&](const View& each) { return each.shares.*share > 0.01; }) - others.begin();

		std::vector<AlikeViews> out;
		for (std::size_t i = 0; i < count && !ones.empty() && !others.empty(); ++i) {
			// From the middle of those that have any to the one with the most.
			const double part = count > 1 ? 0.5 + 0.5 * static_cast<double>(i) / static_cast<double>(count - 1) : 0.5;
			const auto	 first = static_cast<double>(std::min<std::ptrdiff_t>(some, std::ssize(others) - 1));
			const double wanted =
				others[static_cast<std::size_t>(std::lerp(first, static_cast<double>(others.size() - 1), part))].shares.*share;
			double		least = std::numeric_limits<double>::max();
			std::size_t bestOne = 0;
			std::size_t bestOther = 0;
			for (std::size_t j = 0; j < others.size(); ++j) {
				if (std::abs(others[j].shares.*share - wanted) > std::min(kNearEnough, 0.5 * wanted)) {
					continue;
				}
				for (std::size_t k = 0; k < ones.size(); ++k) {
					if (const double apart = ones[k].shares.furthestFrom(others[j].shares); apart < least) {
						least = apart;
						bestOne = k;
						bestOther = j;
					}
				}
			}
			const View found = closer(ones[bestOne], others[bestOther].shares);
			out.push_back({.oneAt = found.at, .otherAt = others[bestOther].at, .one = found.shares, .other = others[bestOther].shares});
			// The next is somewhere else, where there is room.
			const auto leaveOut = [&](std::vector<View>& views, const glm::dvec2& taken) {
				std::vector<View> left = views;
				std::erase_if(left, [&](const View& each) { return glm::all(glm::lessThan(glm::abs(each.at - taken), 0.5 * view)); });
				if (!left.empty()) {
					views = std::move(left);
				}
			};
			leaveOut(ones, glm::dvec2(out.back().oneAt));
			if (others.size() > 1) {
				others.erase(others.begin() + static_cast<std::ptrdiff_t>(bestOther));
			}
		}
		return out;
	}

	std::uint8_t kindOfGround(const ChunkPicture& chunk, const glm::dvec3& direction) {
		const glm::dvec2 flat = glm::dvec2(glm::dot(direction, chunk.east), glm::dot(direction, chunk.south)) *
								(chunk.radiusMeters / glm::dot(direction, chunk.up));
		const glm::ivec2   square(glm::floor((flat - chunk.mask.origin) / chunk.mask.metersPerSquare));
		const glm::ivec2   inside = glm::clamp(square, glm::ivec2(0), glm::ivec2(chunk.mask.count) - 1);
		const std::uint8_t packed = chunk.squares[chunk.mask.at(inside.x, inside.y)];
		const auto		   water = static_cast<ShorePicture::Water>(packed >> 4U);
		if (water == ShorePicture::Water::Open || (water == ShorePicture::Water::Near && shoreMeters(chunk.shore, flat) < 0.0)) {
			return GroundSurvey::kWater;
		}
		const std::uint8_t ground = packed & 15U;
		return ground == worldview::globe::kEdgeNear ? groundBetweenPoints(chunk, direction) : ground;
	}

} // namespace world_sim::walk
