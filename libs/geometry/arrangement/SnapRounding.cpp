#include "SnapRounding.h"

#include <algorithm>
#include <bit>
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

		struct Box {
			Vec2i64 low;
			Vec2i64 high;

			bool holds(const Vec2i64& point) const {
				return point.x >= low.x && point.x <= high.x && point.y >= low.y && point.y <= high.y;
			}
			bool meets(const Box& other) const {
				return low.x <= other.high.x && other.low.x <= high.x && low.y <= other.high.y && other.low.y <= high.y;
			}
			void grow(const Box& other) {
				low = {std::min(low.x, other.low.x), std::min(low.y, other.low.y)};
				high = {std::max(high.x, other.high.x), std::max(high.y, other.high.y)};
			}
			Box within(const Box& other) const {
				return {
					{std::max(low.x, other.low.x), std::max(low.y, other.low.y)},
					{std::min(high.x, other.high.x), std::min(high.y, other.high.y)}
				};
			}
		};

		Box boxOf(const SnapSegment& segment) {
			return {
				{std::min(segment.from.x, segment.to.x), std::min(segment.from.y, segment.to.y)},
				{std::max(segment.from.x, segment.to.x), std::max(segment.from.y, segment.to.y)}
			};
		}

		// Which segments come near a spot, by the square cells they pass through. A long one is only in the cells along it,
		// not in all of its box. The cells go into a fixed number of buckets, so that a few segments far from the rest cost
		// nothing. Cells that share a bucket only add segments that turn out not to be near.
		//
		// It finds, and only has to find: every two segments that cross, together in a bucket, and in a point's own bucket
		// every segment that comes within half a unit of it, on each axis, somewhere along its length.
		class SegmentCells {
		  public:
			SegmentCells(std::span<const SnapSegment> segments, const std::vector<Box>& boxes) {
				double length = 0.0;
				bounds = boxes.empty() ? Box{} : boxes.front();
				for (const Box& box : boxes) {
					bounds.grow(box);
					length += static_cast<double>((box.high.x - box.low.x) + (box.high.y - box.low.y));
				}
				// Cells about as wide as a segment is long: then most are in one or two, and all of them in a few each on average.
				const auto mean = static_cast<std::uint64_t>(length / static_cast<double>(std::max<std::size_t>(segments.size(), 1)));
				shift = std::max(kSmallestShift, static_cast<int>(std::bit_width(mean)) - 1);
				mask = std::bit_ceil(2 * segments.size() + 1) - 1;

				struct Entry {
					std::uint32_t bucket;
					std::uint32_t segment;
				};
				std::vector<Entry> entries;
				entries.reserve(4 * segments.size());
				starts.assign(mask + 2, 0);
				for (std::uint32_t segment = 0; segment < segments.size(); ++segment) {
					forEachCell(segments[segment], boxes[segment], [&](std::int64_t column, std::int64_t row) {
						const std::size_t bucket = bucketOf(column, row);
						entries.push_back({static_cast<std::uint32_t>(bucket), segment});
						++starts[bucket + 1];
					});
				}
				for (std::size_t bucket = 0; bucket <= mask; ++bucket) {
					starts[bucket + 1] += starts[bucket];
				}
				ends.assign(starts.begin(), starts.end() - 1);
				sorted.resize(entries.size());
				for (const Entry& entry : entries) {
					// Two of a segment's cells can share a bucket.
					std::uint32_t& end = ends[entry.bucket];
					if (end == starts[entry.bucket] || sorted[end - 1] != entry.segment) {
						sorted[end++] = entry.segment;
					}
				}
			}

			std::size_t bucketCount() const { return mask + 1; }

			// The segments in it, each once.
			std::span<const std::uint32_t> bucket(std::size_t at) const {
				return std::span(sorted).subspan(starts[at], ends[at] - starts[at]);
			}

			std::span<const std::uint32_t> bucketOf(const Vec2i64& point) const {
				return bucket(bucketOf(point.x >> shift, point.y >> shift));
			}

			// Calls `visit` with every segment that crosses another one, maybe more than once, and with some that don't.
			template <typename Visit>
			void forEachNear(const SnapSegment& other, const Box& box, const Visit& visit) const {
				if (box.meets(bounds)) {
					forEachCell(other, box.within(bounds), [&](std::int64_t column, std::int64_t row) {
						std::ranges::for_each(bucket(bucketOf(column, row)), visit);
					});
				}
			}

		  private:
			static constexpr int kSmallestShift = 5;

			// How far round itself a segment is put in cells: the half unit, and more than the doubles below are off by.
			static constexpr std::int64_t kReach = 2;

			std::size_t bucketOf(std::int64_t column, std::int64_t row) const {
				std::uint64_t mixed = static_cast<std::uint64_t>(column) * 0x9E3779B97F4A7C15U ^ static_cast<std::uint64_t>(row);
				mixed *= 0xC2B2AE3D27D4EB4FU;
				return static_cast<std::size_t>(mixed >> 32U) & mask;
			}

			template <typename Visit>
			void forEachCell(const SnapSegment& segment, const Box& box, const Visit& visit) const {
				const std::int64_t firstColumn = (box.low.x - kReach) >> shift;
				const std::int64_t lastColumn = (box.high.x + kReach) >> shift;
				const std::int64_t firstRow = (box.low.y - kReach) >> shift;
				const std::int64_t lastRow = (box.high.y + kReach) >> shift;
				if (firstRow == lastRow || firstColumn == lastColumn) {
					for (std::int64_t row = firstRow; row <= lastRow; ++row) {
						for (std::int64_t column = firstColumn; column <= lastColumn; ++column) {
							visit(column, row);
						}
					}
					return;
				}
				// Row by row, the columns the segment is in while its y is within reach of the row. What the doubles leave out is
				// under a thousandth of a unit and the whole number cut from them under one, so with the half unit the reach is
				// enough on x too.
				const double slope = segment.to.y == segment.from.y ? 0.0
																	: static_cast<double>(segment.to.x - segment.from.x) /
																		  static_cast<double>(segment.to.y - segment.from.y);
				const auto	 columnAt = [&](std::int64_t y) {
					  return segment.from.x + static_cast<std::int64_t>(static_cast<double>(y - segment.from.y) * slope);
				};
				for (std::int64_t row = firstRow; row <= lastRow; ++row) {
					const std::int64_t low = std::clamp((row << shift) - kReach, box.low.y, box.high.y);
					const std::int64_t high = std::clamp(((row + 1) << shift) + kReach, box.low.y, box.high.y);
					const auto [left, right] = low == high && box.low.y == box.high.y ? std::pair(box.low.x, box.high.x)
																					  : std::minmax({columnAt(low), columnAt(high)});
					const std::int64_t last = std::min((right + kReach) >> shift, lastColumn);
					for (std::int64_t column = std::max((left - kReach) >> shift, firstColumn); column <= last; ++column) {
						visit(column, row);
					}
				}
			}

			Box						   bounds; // of all the segments
			int						   shift = 0;
			std::size_t				   mask = 0;
			std::vector<std::uint32_t> starts; // by bucket, into sorted, and one more
			std::vector<std::uint32_t> ends;
			std::vector<std::uint32_t> sorted;
		};

		std::vector<Box> boxesOf(std::span<const SnapSegment> segments) {
			std::vector<Box> boxes;
			boxes.reserve(segments.size());
			for (const SnapSegment& segment : segments) {
				boxes.push_back(boxOf(segment));
			}
			return boxes;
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

	std::vector<Vec2i64> hotPoints(std::span<const SnapSegment> segments, std::span<const SnapSegment> standing) {
		const std::vector<Box> boxes = boxesOf(segments);
		const SegmentCells	   cells(segments, boxes);
		std::vector<Vec2i64>   hot;
		hot.reserve(2 * segments.size());
		for (const SnapSegment& segment : segments) {
			assert(withinRange(segment.from) && withinRange(segment.to));
			// Along an outline each starts where the last one ended.
			if (hot.empty() || hot.back() != segment.from) {
				hot.push_back(segment.from);
			}
			hot.push_back(segment.to);
		}
		for (const SnapSegment& other : standing) {
			const Box box = boxOf(other);
			cells.forEachNear(other, box, [&](std::uint32_t segment) {
				if (boxes[segment].meets(box)) {
					if (const std::optional<Vec2i64> crossing = roundedCrossing(segments[segment], other)) {
						hot.push_back(*crossing);
					}
				}
			});
		}
		for (std::size_t bucket = 0; bucket < cells.bucketCount(); ++bucket) {
			const std::span<const std::uint32_t> together = cells.bucket(bucket);
			for (std::size_t at = 0; at < together.size(); ++at) {
				for (std::size_t before = 0; before < at; ++before) {
					const std::uint32_t first = together[before];
					const std::uint32_t second = together[at];
					if (!boxes[first].meets(boxes[second])) {
						continue;
					}
					if (const std::optional<Vec2i64> crossing = roundedCrossing(segments[first], segments[second])) {
						hot.push_back(*crossing);
					}
				}
			}
		}
		std::sort(hot.begin(), hot.end());
		hot.erase(std::unique(hot.begin(), hot.end()), hot.end());
		return hot;
	}

	SnappedChains snapToHotPoints(std::span<const SnapSegment> segments, std::span<const Vec2i64> hot) {
		const std::vector<Box> boxes = boxesOf(segments);
		const SegmentCells	   cells(segments, boxes);
		SnappedChains		   chains;
		chains.starts.assign(segments.size() + 1, 0);

		struct Pass {
			std::uint32_t segment;
			std::uint32_t point;
		};
		std::vector<Pass> passes;
		passes.reserve(3 * segments.size());
		for (std::uint32_t point = 0; point < hot.size(); ++point) {
			for (const std::uint32_t segment : cells.bucketOf(hot[point])) {
				if (boxes[segment].holds(hot[point]) && passesThroughSquare(segments[segment], hot[point])) {
					passes.push_back({segment, point});
					++chains.starts[segment + 1];
				}
			}
		}
		for (std::size_t segment = 0; segment < segments.size(); ++segment) {
			chains.starts[segment + 1] += chains.starts[segment];
		}
		std::vector<std::size_t> ends(chains.starts.begin(), chains.starts.end() - 1);
		chains.points.resize(passes.size());
		for (const Pass& pass : passes) {
			chains.points[ends[pass.segment]++] = pass.point;
		}

		for (std::size_t segment = 0; segment < segments.size(); ++segment) {
			const std::span<std::uint32_t> chain =
				std::span(chains.points).subspan(chains.starts[segment], ends[segment] - chains.starts[segment]);
			// Centres are whole units apart and a square reaches half a unit, so from one square to the next neither number
			// goes against the way the segment runs, and this sum always grows.
			const Vec2i64 run = segments[segment].to - segments[segment].from;
			const auto	  progress = [&hot, towardX = signOf(run.x), towardY = signOf(run.y)](std::uint32_t point) {
				   return towardX * hot[point].x + towardY * hot[point].y;
			};
			std::ranges::sort(chain, {}, progress);
		}
		return chains;
	}

} // namespace geometry
