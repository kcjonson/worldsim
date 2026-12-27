#include "SightFeed.h"

#include "SightTurn.h"

#include <core/IntegerDivision.h>
#include <core/Vec2i64.h>
#include <visibility/ForestDepth.h>
#include <visibility/ForestShape.h>
#include <visibility/SightClip.h>
#include <visibility/Visibility.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <utility>

namespace vision::globe {

	using geometry::kSightSides;
	using geometry::Ring;
	using geometry::Vec2i64;
	using geometry::globe::Frame;
	using geometry::globe::Place;

	namespace {

		constexpr double kMillimeters = 1000.0;
		constexpr double kJumpMm = kSeenJumpMeters * kMillimeters;

		// Infinite for a place on the far side of the planet.
		double distanceMm(const Frame& from, const Place& to) {
			return glm::length(from.toMeters(to)) * kMillimeters;
		}

		double crossOf(const std::array<double, 2>& first, double secondX, double secondY) {
			return first[0] * secondY - first[1] * secondX;
		}

		SightRanges legRangesOf(const SightRanges& buildRanges) {
			SightRanges ranges;
			std::ranges::transform(buildRanges, ranges.begin(), [](std::int64_t range) {
				return std::max(geometry::kForestShapeLeastRangeMm, range - kSeenSlackMm);
			});
			return ranges;
		}

	} // namespace

	SightRanges SightFeed::Sides::in(const Frame& other) const {
		return SightTurn(eye, other).sides(ranges);
	}

	bool SightFeed::Line::holds(const Place& at) const {
		const Vec2i64 offset = start.toMillimeters(at);
		const auto	  offsetX = static_cast<double>(offset.x);
		const auto	  offsetY = static_cast<double>(offset.y);
		const double  length = std::sqrt(offsetX * offsetX + offsetY * offsetY);
		if (farthestMm > length + static_cast<double>(kSeenSlackMm)) {
			return false;
		}
		if (!hasWedge || length == 0.0) {
			return true;
		}
		return crossOf(wedgeLow, offsetX, offsetY) >= 0.0 && crossOf(wedgeHigh, offsetX, offsetY) <= 0.0;
	}

	void SightFeed::Line::hold(const Place& at) {
		end = at;
		const Vec2i64	 offset = start.toMillimeters(at);
		const auto		 offsetX = static_cast<double>(offset.x);
		const auto		 offsetY = static_cast<double>(offset.y);
		const double	 length = std::sqrt(offsetX * offsetX + offsetY * offsetY);
		constexpr double kSlack = kSeenSlackMm;
		farthestMm = std::max(farthestMm, length);
		if (length <= kSlack) {
			return;
		}
		const double				alongX = offsetX / length;
		const double				alongY = offsetY / length;
		const double				sine = kSlack / length;
		const double				cosine = std::sqrt(length * length - kSlack * kSlack) / length;
		const std::array<double, 2> low{alongX * cosine + alongY * sine, alongY * cosine - alongX * sine};
		const std::array<double, 2> high{alongX * cosine - alongY * sine, alongY * cosine + alongX * sine};
		if (!hasWedge || crossOf(wedgeLow, low[0], low[1]) > 0.0) {
			wedgeLow = low;
		}
		if (!hasWedge || crossOf(wedgeHigh, high[0], high[1]) < 0.0) {
			wedgeHigh = high;
		}
		hasWedge = true;
	}

	bool SightFeed::follow(
		SeenArea&		  seen,
		SeenArea::LegId	  id,
		const Frame&	  at,
		const SightBuild& build,
		std::int64_t	  toleranceMm,
		std::int64_t	  rimEaseMm
	) {
		const double walked = lastPosition.has_value() ? distanceMm(at, *lastPosition) : 0.0;
		const bool	 jumped = walked > kJumpMm;
		lastPosition = at.origin();
		const bool newBuild = !lastBuild.has_value() || lastBuildRevision != build.buildRevision;
		if (newBuild) {
			if (lastBuild.has_value()) {
				const SightRanges before = lastBuild->in(*build.eye);
				rangeChange = 0;
				for (std::size_t side = 0; side < kSightSides; ++side) {
					rangeChange = std::max(rangeChange, std::abs((*build.ranges)[side] - before[side]));
				}
				greatestRangeChange = std::max(greatestRangeChange, rangeChange);
			}
			lastBuild = Sides{*build.eye, *build.ranges};
			lastBuildRevision = build.buildRevision;
		}
		// Nothing in the record holds what was drawn, where he lands.
		if (jumped) {
			ease.reset();
		}
		if (build.forest) {
			followEase(build, rimEaseMm, jumped ? 0 : static_cast<std::int64_t>(std::ceil(walked)));
		}
		if (build.polygon == nullptr) {
			dropWallSight();
			followLeg(seen, id, at, {*build.eye, legRangesOf(*build.ranges)}, jumped, newBuild, toleranceMm);
			return false;
		}
		if (leg.has_value()) {
			if (!jumped && leg->line.holds(at.origin())) {
				// Refused past the most a leg holds, which leaves the last step to the looks.
				static_cast<void>(seen.setOpenLeg(id, leg->line.start, {leg->sides.eye, at.origin(), leg->sides.ranges}, std::nullopt));
			}
			closeLeg(seen, id, LegEnd::Path);
		}
		const bool newPolygon = build.polygonRevision != polygonSeen;
		if (wallSight) {
			const bool resting = at.origin() == stretch->end;
			followStretch(seen.globe(), at.origin());
			if (resting && !newPolygon) {
				enterPolygonAt(seen, at);
			}
		}
		if (newPolygon) {
			registerPolygon(seen, build);
		}
		return newPolygon;
	}

	void SightFeed::stop(SeenArea& seen, SeenArea::LegId id) {
		closeLeg(seen, id, LegEnd::Count);
		dropWallSight();
	}

	void SightFeed::leave(SeenArea& seen, SeenArea::LegId id) {
		if (wallSight && stretch->end != walk.front()) {
			enterPolygonAt(seen, Frame(seen.globe(), stretch->end));
		}
		closeLeg(seen, id, LegEnd::Count);
	}

	void SightFeed::followLeg(
		SeenArea&		seen,
		SeenArea::LegId id,
		const Frame&	at,
		const Sides&	sides,
		bool			jumped,
		bool			newBuild,
		std::int64_t	toleranceMm
	) {
		if (!leg.has_value() || jumped) {
			closeLeg(seen, id, LegEnd::Jump);
			openLeg(seen, id, at, at.origin(), sides, std::nullopt);
			return;
		}
		// What is drawn round him this frame has to be in the next leg.
		const auto drawn = [&] {
			return ease.has_value() ? std::optional(Sides{ease->eye, rangesOfOffsets(ease->drawn())}) : std::nullopt;
		};
		SightRanges least = leg->least;
		SightRanges most = leg->most;
		if (newBuild) {
			const SightRanges ranges = sides.in(leg->line.start);
			bool			  spread = false;
			for (std::size_t side = 0; side < kSightSides; ++side) {
				least[side] = std::min(least[side], ranges[side]);
				most[side] = std::max(most[side], ranges[side]);
				spread = spread || most[side] - least[side] > toleranceMm;
			}
			if (spread) {
				closeLeg(seen, id, LegEnd::Spread);
				openLeg(seen, id, at, at.origin(), sides, drawn());
				return;
			}
		}
		if (!leg->line.holds(at.origin())) {
			const Frame turnedAt(seen.globe(), leg->line.end);
			closeLeg(seen, id, LegEnd::Turn);
			openLeg(seen, id, turnedAt, at.origin(), sides, drawn());
			return;
		}
		if (!seen.setOpenLeg(id, leg->line.start, {sides.eye, at.origin(), sides.ranges}, std::nullopt)) {
			closeLeg(seen, id, LegEnd::Vertices);
			openLeg(seen, id, at, at.origin(), sides, drawn());
			return;
		}
		leg->line.hold(at.origin());
		leg->least = least;
		leg->most = most;
		if (newBuild) {
			leg->sides = sides;
		}
	}

	void SightFeed::openLeg(
		SeenArea&					seen,
		SeenArea::LegId				id,
		const Frame&				start,
		const Place&				at,
		const Sides&				sides,
		const std::optional<Sides>& inherited
	) {
		static_assert(3 * kSightSides <= kSoftLegMostVertices, "a new leg's three rims always fit");
		leg.emplace(start, sides);
		leg->line.hold(at);
		++opened;
		const auto rimOfDrawn = inherited.has_value() ? std::optional(SeenArea::Rim{inherited->eye, at, inherited->ranges}) : std::nullopt;
		[[maybe_unused]] const bool isOpen = seen.setOpenLeg(id, start, {sides.eye, at, sides.ranges}, rimOfDrawn);
		assert(isOpen);
	}

	// LegEnd::Count is no reason of its own.
	void SightFeed::closeLeg(SeenArea& seen, SeenArea::LegId id, LegEnd reason) {
		if (!leg.has_value()) {
			return;
		}
		seen.closeLeg(id);
		leg.reset();
		if (reason != LegEnd::Count) {
			++endedBy[static_cast<std::size_t>(reason)];
		}
	}

	// A look from before a jump says nothing of what the walls hide here, and no sweep crosses one.
	void SightFeed::followStretch(const geometry::globe::Planet& planet, const Place& at) {
		const glm::dvec2 step = stretch->start.toMeters(at) - stretch->start.toMeters(stretch->end);
		if (glm::length(step) * kMillimeters > kJumpMm) {
			dropWallSight();
			return;
		}
		if (!stretch->holds(at)) {
			const Place turnedAt = stretch->end;
			walk.push_back(turnedAt);
			stretch.emplace(Frame(planet, turnedAt));
		}
		stretch->hold(at);
	}

	void SightFeed::dropWallSight() {
		wallSight = false;
		walk.clear();
		openDoors.clear();
	}

	// So that what he sees from where he stops isn't left to vision's next build.
	void SightFeed::enterPolygonAt(SeenArea& seen, const Frame& at) {
		if (!wallSight || walk.empty() || walk.front() == at.origin()) {
			return;
		}
		const SightRanges rim = SightTurn(Frame(seen.globe(), walk.front()), at).sides(walkStartRanges);
		seen.queueSightAt(
			at,
			{.sightRadiusMm = sightMm,
			 .rimRanges = rim,
			 .walk = {.corners = sweepWanted ? std::move(walk) : std::vector<Place>{}, .startRanges = walkStartRanges},
			 .openDoors = openDoors}
		);
		walk.assign(1, at.origin());
		walkStartRanges = rim;
		stretch.emplace(at);
	}

	void SightFeed::registerPolygon(SeenArea& seen, const SightBuild& build) {
		const SightRanges& rim = *build.ranges;
		Ring			   inSight = geometry::starClippedToConvex(*build.polygon, {0, 0}, rimOf({0, 0}, rim));
		sweepWanted = build.opaqueWallInReach;
		if (geometry::simpleAround(inSight, {0, 0})) {
			// One open for some of the way counts as open for all of it (docs/technical/doors.md section 4).
			std::vector<construction::OpeningId> openOnTheWay;
			std::ranges::set_union(openDoors, build.openDoors, std::back_inserter(openOnTheWay));
			seen.queueSightPolygon(
				*build.eye,
				std::move(inSight),
				{.sightRadiusMm = build.sightMm,
				 .rimRanges = rim,
				 .walk = {.corners = sweepWanted ? std::move(walk) : std::vector<Place>{}, .startRanges = walkStartRanges},
				 .openDoors = std::move(openOnTheWay)}
			);
		}
		walk.assign(1, build.eye->origin());
		walkStartRanges = rim;
		openDoors.assign(build.openDoors.begin(), build.openDoors.end());
		stretch.emplace(*build.eye);
		sightMm = build.sightMm;
		wallSight = true;
		polygonSeen = build.polygonRevision;
	}

	// A frame's walk is rounded up and the start of an ease down, by a millimetre more once he has walked, for where he stood
	// then (sight-softening.md 6.3).
	void SightFeed::followEase(const SightBuild& build, std::int64_t rimEaseMm, std::int64_t walkedMm) {
		if (ease.has_value()) {
			ease->walkedMm += walkedMm;
			if (ease->buildRevision == build.buildRevision) {
				return;
			}
		}
		const std::int64_t inMm = build.sightMm - (drawnVisibleRadiusMm(build.sightMm) - rimEaseMm);
		SightRanges		   drawnRanges{};
		std::ranges::transform(*build.ranges, drawnRanges.begin(), [&](std::int64_t range) {
			return std::max(geometry::kForestShapeLeastRangeMm, range - inMm);
		});
		const Ring	forest = geometry::forestShape({0, 0}, drawnRanges);
		SideOffsets newest{};
		for (std::size_t side = 0; side < kSightSides; ++side) {
			const auto along = [side](const Vec2i64& corner) {
				return geometry::kSightSideNormals[side][0] * corner.x + geometry::kSightSideNormals[side][1] * corner.y;
			};
			newest[side] = geometry::floorDiv(along(*std::ranges::max_element(forest, {}, along)), geometry::kSightSideNormalScale);
		}
		Ease next{
			.buildRevision = build.buildRevision,
			.eye = *build.eye,
			.start = newest,
			.walkedMm = rimEaseMm,
			.rimEaseMm = rimEaseMm,
			.newest = newest
		};
		if (ease.has_value()) {
			const std::int64_t rounding = ease->walkedMm > 0 ? 1 : 0;
			next.start = SightTurn(ease->eye, *build.eye).sides(ease->drawn());
			for (std::int64_t& offset : next.start) {
				offset -= rounding;
			}
			next.walkedMm = 0;
		}
		ease = next;
	}

	SideOffsets SightFeed::Ease::drawn() const {
		const double blend = std::min(1.0, static_cast<double>(walkedMm) / static_cast<double>(rimEaseMm));
		SideOffsets	 offsets{};
		for (std::size_t side = 0; side < kSightSides; ++side) {
			offsets[side] = static_cast<std::int64_t>(
				std::floor((1.0 - blend) * static_cast<double>(start[side]) + blend * static_cast<double>(newest[side]))
			);
		}
		return offsets;
	}

} // namespace vision::globe
