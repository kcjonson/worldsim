#include "WaterIndex.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace world::globe {

	namespace {
		constexpr double kStripMeters = 2.0;
	}

	void WaterIndex::Strips::fill(const std::vector<Line>& lines) {
		if (lines.empty()) {
			return;
		}
		top = std::numeric_limits<double>::max();
		double bottom = std::numeric_limits<double>::lowest();
		for (const Line& line : lines) {
			top = std::min({top, line.from.y, line.to.y});
			bottom = std::max({bottom, line.from.y, line.to.y});
		}
		const auto eachStrip = [&](const Line& line, const auto& visit) {
			for (std::int64_t strip = stripAt(std::min(line.from.y, line.to.y)); strip <= stripAt(std::max(line.from.y, line.to.y));
				 ++strip) {
				visit(static_cast<std::size_t>(strip));
			}
		};
		starts.assign(static_cast<std::size_t>(stripAt(bottom)) + 2, 0);
		for (const Line& line : lines) {
			eachStrip(line, [&](std::size_t strip) { ++starts[strip + 1]; });
		}
		for (std::size_t strip = 1; strip < starts.size(); ++strip) {
			starts[strip] += starts[strip - 1];
		}
		numbers.resize(starts.back());
		std::vector<std::uint32_t> next = starts;
		for (std::uint32_t number = 0; number < lines.size(); ++number) {
			eachStrip(lines[number], [&](std::size_t strip) { numbers[next[strip]++] = number; });
		}
	}

	std::span<const std::uint32_t> WaterIndex::Strips::in(std::int64_t strip) const {
		if (strip < 0 || strip >= count()) {
			return {};
		}
		const auto at = static_cast<std::size_t>(strip);
		return std::span(numbers).subspan(starts[at], starts[at + 1] - starts[at]);
	}

	std::int64_t WaterIndex::Strips::stripAt(double y) const {
		return static_cast<std::int64_t>(std::floor((y - top) / kStripMeters));
	}

	double WaterIndex::Strips::north(std::int64_t strip) const {
		return top + static_cast<double>(strip) * kStripMeters;
	}

	std::size_t WaterIndex::Strips::bytes() const {
		return (starts.capacity() + numbers.capacity()) * sizeof(std::uint32_t);
	}

	WaterIndex::WaterIndex(const geometry::globe::Frame& frame, const geometry::globe::WaterOutline& water) {
		const auto lineOf = [&](const geometry::globe::ShoreLink& link) {
			return Line{.from = frame.toMeters(link.from), .to = frame.toMeters(link.to)};
		};
		outline.reserve(water.shores.size() + water.coveredBorder.size());
		std::ranges::transform(water.shores, std::back_inserter(outline), lineOf);
		shores.reserve(water.shores.size() + water.shoresBeyond.size());
		shores = outline;
		std::ranges::transform(water.coveredBorder, std::back_inserter(outline), lineOf);
		std::ranges::transform(water.shoresBeyond, std::back_inserter(shores), lineOf);
		outlineStrips.fill(outline);
		shoreStrips.fill(shores);
	}

	bool WaterIndex::has(const glm::dvec2& flat) const {
		bool isInside = false;
		for (const std::uint32_t number : outlineStrips.in(outlineStrips.stripAt(flat.y))) {
			const Line& line = outline[number];
			if ((line.from.y > flat.y) != (line.to.y > flat.y)) {
				const double share = (flat.y - line.from.y) / (line.to.y - line.from.y);
				isInside = isInside != (line.from.x + share * (line.to.x - line.from.x) > flat.x);
			}
		}
		return isInside;
	}

	double WaterIndex::metersToShore(const glm::dvec2& flat, double searchMeters) const {
		double	   best = searchMeters * searchMeters;
		bool	   isFound = false;
		const auto look = [&](std::int64_t strip) {
			for (const std::uint32_t number : shoreStrips.in(strip)) {
				const Line&		 line = shores[number];
				const glm::dvec2 along = line.to - line.from;
				const glm::dvec2 gap = flat - line.from;
				const double	 squared = glm::dot(along, along);
				const double	 share = squared > 0.0 ? std::clamp(glm::dot(gap, along) / squared, 0.0, 1.0) : 0.0;
				const glm::dvec2 rest = gap - along * share;
				if (const double away = glm::dot(rest, rest); away <= best) {
					best = away;
					isFound = true;
				}
			}
		};
		// From the spot's own strip outward, as long as a strip can have anything nearer.
		const std::int64_t own = std::clamp<std::int64_t>(shoreStrips.stripAt(flat.y), -1, shoreStrips.count());
		look(own);
		const auto isWorth = [&](double meters) {
			return meters <= 0.0 || meters * meters <= best;
		};
		for (std::int64_t strip = own + 1; strip < shoreStrips.count() && isWorth(shoreStrips.north(strip) - flat.y); ++strip) {
			look(strip);
		}
		for (std::int64_t strip = own - 1; strip >= 0 && isWorth(flat.y - shoreStrips.north(strip + 1)); --strip) {
			look(strip);
		}
		return isFound ? std::sqrt(best) : std::numeric_limits<double>::infinity();
	}

	std::size_t WaterIndex::bytes() const {
		return (outline.capacity() + shores.capacity()) * sizeof(Line) + outlineStrips.bytes() + shoreStrips.bytes();
	}

} // namespace world::globe
