#include "SnapRounding.h"

#include "../core/BoxTree.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <utility>

namespace geometry {

	namespace {

		constexpr double kTwoPow127 = 170141183460469231731687303715884105728.0;

		// nearestWhole's largest product, for a crossing: twice the answer (up to the width, plus one) times the
		// denominator (two products of widths).
		constexpr double kLargestWidth = 2.0 * static_cast<double>(kLargestSnapCoordinate);
		static_assert(2.0 * (kLargestWidth + 2.0) * 2.0 * kLargestWidth * kLargestWidth < kTwoPow127);

		// A double holds every whole number this size exactly.
		TreeBox boxOf(const SnapSegment& segment) {
			return {
				static_cast<double>(std::min(segment.from.x, segment.to.x)),
				static_cast<double>(std::min(segment.from.y, segment.to.y)),
				static_cast<double>(std::max(segment.from.x, segment.to.x)),
				static_cast<double>(std::max(segment.from.y, segment.to.y))
			};
		}

		[[maybe_unused]] bool withinRange(const Vec2i64& point) {
			return std::abs(point.x) <= kLargestSnapCoordinate && std::abs(point.y) <= kLargestSnapCoordinate;
		}

		// Only crossings inside both: where one's end is on the other, or they overlap, the ends are hot already.
		std::optional<Vec2i64> roundedCrossing(const SnapSegment& first, const SnapSegment& second) {
			const Vec2i64 firstRun = first.to - first.from;
			const Vec2i64 secondRun = second.to - second.from;
			const Vec2i64 gap = second.from - first.from;
			Int128		  whole = cross(firstRun, secondRun);
			Int128		  alongFirst = cross(gap, secondRun);
			Int128		  alongSecond = cross(gap, firstRun);
			if (whole.sign() < 0) {
				whole = -whole;
				alongFirst = -alongFirst;
				alongSecond = -alongSecond;
			}
			if (alongFirst.sign() <= 0 || alongFirst >= whole || alongSecond.sign() <= 0 || alongSecond >= whole) {
				return std::nullopt;
			}
			return first.from +
				   Vec2i64{nearestWhole(alongFirst * Int128(firstRun.x), whole), nearestWhole(alongFirst * Int128(firstRun.y), whole)};
		}

		// Whether the segment passes through the square of a point that is inside the segment's box. With whole ends, being
		// inside the box is the same as the segment reaching the square's span on each axis, so what is left to ask is
		// whether the endless line meets the square. It does when the centre is nearer the line than the corners reach. When
		// they just reach, the line touches one corner, and only the low one is in.
		bool passesThroughSquare(const SnapSegment& segment, const Vec2i64& centre) {
			const Vec2i64 run = segment.to - segment.from;
			const Int128  side = cross(run, centre - segment.from);
			const Int128  twice = side + side;
			const Int128  size = twice.sign() < 0 ? -twice : twice;
			return size < Int128(std::abs(run.x) + std::abs(run.y)) || twice == Int128(run.x - run.y);
		}

		int signOf(std::int64_t value) {
			return value < 0 ? -1 : (value > 0 ? 1 : 0);
		}

	} // namespace

	std::int64_t nearestWhole(const Int128& numerator, const Int128& denominator) {
		assert(denominator.sign() > 0);
		const Int128 target = numerator + numerator;
		const auto	 reaches = [&](std::int64_t whole) {
			  return Int128(2 * whole - 1) * denominator <= target;
		};
		// The doubles only pick where to start looking; the whole-number compares settle it.
		auto whole = static_cast<std::int64_t>(std::floor(numerator.toDouble() / denominator.toDouble() + 0.5));
		while (!reaches(whole)) {
			--whole;
		}
		while (reaches(whole + 1)) {
			++whole;
		}
		return whole;
	}

	std::vector<Vec2i64> hotPoints(std::span<const SnapSegment> segments) {
		std::vector<Vec2i64> hot;
		std::vector<TreeBox> boxes;
		hot.reserve(2 * segments.size());
		boxes.reserve(segments.size());
		for (const SnapSegment& segment : segments) {
			assert(withinRange(segment.from) && withinRange(segment.to));
			hot.push_back(segment.from);
			hot.push_back(segment.to);
			boxes.push_back(boxOf(segment));
		}
		const BoxTree tree(std::move(boxes));
		for (std::size_t index = 0; index < segments.size(); ++index) {
			tree.each(boxOf(segments[index]), [&](std::size_t other) {
				if (other <= index) {
					return;
				}
				if (const std::optional<Vec2i64> crossing = roundedCrossing(segments[index], segments[other])) {
					hot.push_back(*crossing);
				}
			});
		}
		std::sort(hot.begin(), hot.end());
		hot.erase(std::unique(hot.begin(), hot.end()), hot.end());
		return hot;
	}

	SnappedChains snapToHotPoints(std::span<const SnapSegment> segments, std::span<const Vec2i64> hot) {
		std::vector<TreeBox> boxes;
		boxes.reserve(hot.size());
		for (const Vec2i64& point : hot) {
			boxes.push_back(boxOf({point, point}));
		}
		const BoxTree tree(std::move(boxes));

		SnappedChains chains;
		chains.starts.reserve(segments.size() + 1);
		chains.starts.push_back(0);
		for (const SnapSegment& segment : segments) {
			const std::size_t start = chains.points.size();
			tree.each(boxOf(segment), [&](std::size_t index) {
				if (passesThroughSquare(segment, hot[index])) {
					chains.points.push_back(hot[index]);
				}
			});
			// Centres are whole units apart and a square reaches half a unit, so from one square to the next neither number
			// goes against the way the segment runs, and this sum always grows.
			const Vec2i64 run = segment.to - segment.from;
			const auto	  progress = [towardX = signOf(run.x), towardY = signOf(run.y)](const Vec2i64& point) {
				   return towardX * point.x + towardY * point.y;
			};
			std::sort(
				chains.points.begin() + static_cast<std::ptrdiff_t>(start),
				chains.points.end(),
				[&](const Vec2i64& left, const Vec2i64& right) { return progress(left) < progress(right); }
			);
			assert(chains.points.size() > start && chains.points[start] == segment.from && chains.points.back() == segment.to);
			chains.starts.push_back(chains.points.size());
		}
		return chains;
	}

} // namespace geometry
