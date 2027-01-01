#include "RowDirection.h"

#include <assets/TurnQuanta.h>
#include <construction/ItemSnap.h>
#include <core/Vec2i64.h>
#include <fields/FieldStore.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <utility>

namespace world_sim {

	namespace {

		// A corner this near the line between two others lies on it: whole millimetres can't put it nearer.
		constexpr double kStraightToleranceMm = 2.0;
		// A straight run under this share of a shape's length says nothing of which way the shape lies.
		constexpr double kLeastRunShare = 1.0 / 3.0;
		// A shape whose spread differs by less than this share between its two axes is round.
		constexpr double kRoundShare = 0.02;

		constexpr double kDegreesPerRadian = 180.0 / std::numbers::pi;

		// A line this near the field's own side would be drawn on top of its outline.
		constexpr double kAlongTheSideMm = 20.0;
		constexpr double kMillimetersPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);

		struct Offset {
			double x = 0.0;
			double y = 0.0;
		};

		Offset between(const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
			return {static_cast<double>(to.x - from.x), static_cast<double>(to.y - from.y)};
		}

		bool liesOnLine(const geometry::Vec2i64& corner, const geometry::Vec2i64& start, const geometry::Vec2i64& end) {
			const Offset line = between(start, end);
			const Offset toCorner = between(start, corner);
			const double length = std::hypot(line.x, line.y);
			return length > 0.0 && std::abs(line.x * toCorner.y - line.y * toCorner.x) <= kStraightToleranceMm * length;
		}

		// The way the ground in a ring lies: along the axis its area is spread farthest on.
		struct Extent {
			double lengthMm = 0.0; // a rectangle's own
			double radians = 0.0;
			bool   isRound = true;
		};

		Extent extentOf(const geometry::Ring& ring) {
			double doubledArea = 0.0;
			Offset center;
			double spreadX = 0.0;
			double spreadY = 0.0;
			double spreadBoth = 0.0;
			for (std::size_t index = 0; index < ring.size(); ++index) {
				const Offset from = between(ring.front(), ring[index]);
				const Offset to = between(ring.front(), ring[(index + 1) % ring.size()]);
				const double swept = from.x * to.y - to.x * from.y;
				doubledArea += swept;
				center.x += (from.x + to.x) * swept;
				center.y += (from.y + to.y) * swept;
				spreadX += (from.x * from.x + from.x * to.x + to.x * to.x) * swept;
				spreadY += (from.y * from.y + from.y * to.y + to.y * to.y) * swept;
				spreadBoth += (from.x * to.y + 2.0 * (from.x * from.y + to.x * to.y) + to.x * from.y) * swept;
			}
			if (doubledArea == 0.0) {
				return {};
			}
			center = {center.x / (3.0 * doubledArea), center.y / (3.0 * doubledArea)};
			spreadX = spreadX / (6.0 * doubledArea) - center.x * center.x;
			spreadY = spreadY / (6.0 * doubledArea) - center.y * center.y;
			spreadBoth = spreadBoth / (12.0 * doubledArea) - center.x * center.y;
			const double middle = (spreadX + spreadY) / 2.0;
			const double apart = std::hypot((spreadX - spreadY) / 2.0, spreadBoth);
			return {
				.lengthMm = std::sqrt(12.0 * (middle + apart)),
				.radians = std::atan2(2.0 * spreadBoth, spreadX - spreadY) / 2.0,
				.isRound = 2.0 * apart < kRoundShare * (middle + apart),
			};
		}

		std::int32_t foldedMillidegrees(double degrees) {
			const auto millidegrees = static_cast<std::int32_t>(std::llround(degrees * fields::kMillidegreesPerDegree));
			return (millidegrees % fields::kHalfTurnMillidegrees + fields::kHalfTurnMillidegrees) % fields::kHalfTurnMillidegrees;
		}

		std::int32_t rowsOfQuanta(std::uint32_t turnQuanta) {
			return foldedMillidegrees(static_cast<double>(turnQuanta) * assets::kTurnQuantumDegrees);
		}

	} // namespace

	std::int32_t rowsAlongLength(const geometry::Ring& ring) {
		const std::size_t count = ring.size();
		if (count < 2) {
			return 0;
		}
		const auto corner = [&ring, count](std::size_t index) -> const geometry::Vec2i64& {
			return ring[index % count];
		};
		std::size_t first = 0;
		while (first < count && liesOnLine(corner(first), corner(first + count - 1), corner(first + 1))) {
			++first;
		}
		const std::size_t end = first + count;
		double			  longest = 0.0;
		Offset			  along;
		for (std::size_t start = first; start < end;) {
			std::size_t last = start + 1;
			const auto	runsOnTo = [&](std::size_t next) {
				 for (std::size_t passed = start + 1; passed < next; ++passed) {
					 if (!liesOnLine(corner(passed), corner(start), corner(next))) {
						 return false;
					 }
				 }
				 return true;
			};
			while (last < end && runsOnTo(last + 1)) {
				++last;
			}
			const Offset run = between(corner(start), corner(last));
			const double length = std::hypot(run.x, run.y);
			// Two sides drawn as long can differ by a rounded millimetre.
			if (length > longest + kStraightToleranceMm) {
				longest = length;
				along = run;
			}
			start = last;
		}
		if (const Extent extent = extentOf(ring); longest < kLeastRunShare * extent.lengthMm) {
			return extent.isRound ? 0 : foldedMillidegrees(extent.radians * kDegreesPerRadian);
		}
		return foldedMillidegrees(std::atan2(along.y, along.x) * kDegreesPerRadian);
	}

	std::int32_t steppedRows(std::int32_t rowMillidegrees, int direction, const assets::SnappingConfig& snapping, bool freeform) {
		const std::uint32_t turn = assets::turnQuantaFromDegrees(static_cast<double>(rowMillidegrees) / fields::kMillidegreesPerDegree);
		return rowsOfQuanta(construction::stepItemTurn(turn, direction, std::nullopt, snapping, freeform));
	}

	std::int32_t rowsAlong(cedar::Vec2 alongMeters, const assets::SnappingConfig& snapping, bool freeform) {
		const double degrees = std::atan2(static_cast<double>(alongMeters.y), static_cast<double>(alongMeters.x)) * kDegreesPerRadian;
		return rowsOfQuanta(construction::snapItemTurn(degrees, std::nullopt, snapping, freeform));
	}

	cedar::Vec2 rowVector(std::int32_t rowMillidegrees) {
		const double radians = static_cast<double>(rowMillidegrees) / fields::kMillidegreesPerDegree / kDegreesPerRadian;
		return {static_cast<float>(std::cos(radians)), static_cast<float>(std::sin(radians))};
	}

	std::string rowDirectionText(std::int32_t rowMillidegrees) {
		const long long degrees = std::llround(static_cast<double>(rowMillidegrees) / fields::kMillidegreesPerDegree);
		// 179.6 rounds up to the half turn, which is 0 again.
		return std::to_string(degrees % 180) + "\xC2\xB0"; // the degree sign in UTF-8
	}

	std::vector<RowLine> rowLines(const geometry::Ring& ring, std::int32_t rowMillidegrees, std::int64_t stripWidthMm) {
		std::vector<RowLine> lines;
		const auto			 spacing = static_cast<double>(stripWidthMm);
		if (ring.size() < 3 || stripWidthMm <= 0) {
			return lines;
		}
		const double radians = static_cast<double>(rowMillidegrees) / fields::kMillidegreesPerDegree / kDegreesPerRadian;
		const double east = std::cos(radians);
		const double south = std::sin(radians);

		// Each corner as how far along the rows it is, and how far across them.
		struct Corner {
			double along = 0.0;
			double across = 0.0;
		};
		std::vector<Corner> corners;
		corners.reserve(ring.size());
		double nearSide = std::numeric_limits<double>::infinity();
		double farSide = -std::numeric_limits<double>::infinity();
		for (const geometry::Vec2i64& point : ring) {
			const double x = static_cast<double>(point.x);
			const double y = static_cast<double>(point.y);
			corners.push_back({.along = x * east + y * south, .across = y * east - x * south});
			nearSide = std::min(nearSide, corners.back().across);
			farSide = std::max(farSide, corners.back().across);
		}
		const double firstLine = corners.front().across;
		// The first line at `across` or past it. An edge meets the lines from its lower end's up to its upper end's, so two
		// edges that share a corner never both count the line through it, and every line is met an even number of times.
		const auto lineFrom = [firstLine, spacing](double across) {
			return static_cast<std::int64_t>(std::ceil((across - firstLine) / spacing));
		};

		std::vector<std::pair<std::int64_t, double>> crossings; // the line, and how far along it
		for (std::size_t index = 0; index < corners.size(); ++index) {
			Corner low = corners[index];
			Corner high = corners[(index + 1) % corners.size()];
			if (low.across > high.across) {
				std::swap(low, high);
			}
			for (std::int64_t line = lineFrom(low.across); line < lineFrom(high.across); ++line) {
				const double across = firstLine + static_cast<double>(line) * spacing;
				const double share = std::clamp((across - low.across) / (high.across - low.across), 0.0, 1.0);
				crossings.emplace_back(line, low.along + share * (high.along - low.along));
			}
		}
		std::sort(crossings.begin(), crossings.end());

		lines.reserve(crossings.size() / 2);
		for (std::size_t index = 0; index + 1 < crossings.size(); index += 2) {
			const double across = firstLine + static_cast<double>(crossings[index].first) * spacing;
			if (across - nearSide < kAlongTheSideMm || farSide - across < kAlongTheSideMm) {
				continue;
			}
			const auto meters = [&](double along) {
				return cedar::Vec2{
					static_cast<float>((along * east - across * south) / kMillimetersPerMeter),
					static_cast<float>((along * south + across * east) / kMillimetersPerMeter),
				};
			};
			lines.push_back({meters(crossings[index].second), meters(crossings[index + 1].second)});
		}
		return lines;
	}

} // namespace world_sim
