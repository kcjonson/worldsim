#include "SeenRules.h"

#include <visibility/ForestShape.h>

#include <algorithm>
#include <cmath>

namespace vision {

	using geometry::Vec2i64;

	namespace {

		constexpr std::int64_t kRebuildStepMm = 500;
		// The walker the leg tolerance is scaled for: 2 m/s for vision's five frames at 60 a second.
		constexpr double kToleranceWalkMm = 2000.0 * 5.0 / 60.0;
		// A walk that divides the rebuild step exactly takes that many intervals, not one more.
		constexpr double kWholeIntervalSlack = 1e-9;

	} // namespace

	std::int64_t drawnVisibleRadiusMm(std::int64_t sightMm) {
		std::int64_t diagonal = 0;
		while (diagonal * diagonal < 2 * kSeenSlackMm * kSeenSlackMm) {
			++diagonal;
		}
		return geometry::sightInradius(sightMm - kSeenSlackMm) - diagonal;
	}

	SightRanges equalRanges(std::int64_t radiusMm) {
		SightRanges ranges;
		ranges.fill(radiusMm);
		return ranges;
	}

	bool allEqual(const SightRanges& ranges) {
		return std::ranges::all_of(ranges, [&](std::int64_t range) { return range == ranges.front(); });
	}

	// Both are integer constructions in offsets from the centre, so moving the centre by a whole
	// millimetre vector moves the ring by it exactly.
	std::vector<Vec2i64> rimOf(const Vec2i64& centre, const SightRanges& ranges) {
		if (allEqual(ranges)) {
			return geometry::sightPolygon(centre, ranges.front());
		}
		return geometry::forestShape(centre, ranges);
	}

	std::int64_t legToleranceMm(std::int64_t toleranceMm, double speedScale) {
		if (speedScale <= 0.0) {
			return toleranceMm;
		}
		const auto spacing = [](double walkMm) {
			return walkMm * std::ceil(static_cast<double>(kRebuildStepMm) / walkMm - kWholeIntervalSlack);
		};
		return std::llround(static_cast<double>(toleranceMm) * spacing(kToleranceWalkMm * speedScale) / spacing(kToleranceWalkMm));
	}

	// Side k of a forest shape lies at range x kSightCosHalfSide / 2^8 along a normal of length
	// kSightSideNormalScale (2^22), so at range x cos(pi / kSightSides) millimetres: a range of
	// offset x 2^30 / kSightCosHalfSide, rounded down, puts it at or inside the offset.
	SightRanges rangesOfOffsets(const SideOffsets& offsets) {
		SightRanges ranges{};
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			ranges[side] = std::clamp(
				offsets[side] * geometry::kSightDirectionScale / geometry::kSightCosHalfSide,
				geometry::kForestShapeLeastRangeMm,
				geometry::kForestRadiusLimitMm - 1
			);
		}
		return ranges;
	}

} // namespace vision
