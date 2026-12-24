#include "SeenArea.h"

#include "SightTurn.h"

#include <core/Vec2i64.h>
#include <nav/SightFrontier.h>
#include <predicates/Predicates.h>
#include <visibility/ForestShape.h>
#include <visibility/SightPolygon.h>
#include <visibility/SightSkirt.h>
#include <visibility/Visibility.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <numbers>
#include <utility>

namespace vision::globe {

	using geometry::kSightSides;
	using geometry::Ring;
	using geometry::Vec2i64;
	using geometry::globe::Frame;
	using geometry::globe::Place;
	using geometry::globe::SeenGround;
	using geometry::globe::SeenShape;
	using geometry::globe::SpaceBox;
	using geometry::nav::SightFrontier;

	namespace {

		double distanceBetween(const Vec2i64& first, const Vec2i64& second) {
			const Vec2i64 gap = first - second;
			return std::sqrt(geometry::dot(gap, gap).toDouble());
		}

		Ring& movedBy(const Ring& ring, const Vec2i64& offset, Ring& out) {
			out.clear();
			std::ranges::transform(ring, std::back_inserter(out), [&](const Vec2i64& corner) { return corner + offset; });
			return out;
		}

		bool allEqual(const SightRanges& ranges) {
			return std::ranges::all_of(ranges, [&](std::int64_t range) { return range == ranges.front(); });
		}

		// Whether any corner lies within kSeenSweepRimBandMm of the rim, read against the range of the side it faces.
		bool addsNearRim(const std::vector<Ring>& pieces, const SightRanges& ranges) {
			const auto nearRim = [&](const Vec2i64& corner) {
				std::size_t	 facing = 0;
				std::int64_t mostAlong = 0;
				for (std::size_t side = 0; side < kSightSides; ++side) {
					const std::int64_t along =
						geometry::kSightSideNormals[side][0] * corner.x + geometry::kSightSideNormals[side][1] * corner.y;
					if (side == 0 || along > mostAlong) {
						mostAlong = along;
						facing = side;
					}
				}
				return !geometry::withinDistanceOfSegment(corner, {0, 0}, {0, 0}, ranges[facing] - kSeenSweepRimBandMm);
			};
			return std::ranges::any_of(pieces, [&](const Ring& piece) { return std::ranges::any_of(piece, nearRim); });
		}

	} // namespace

	SeenArea::SeenArea(const geometry::globe::Planet& planet)
		: planet(planet),
		  ground(planet) {}

	void SeenArea::commitNow(const Frame& eye, Ring shape) {
		const PendingShape pending{.seen = SeenShape(planet, eye, std::move(shape))};
		if (!covered(pending)) {
			enter(pending);
		}
		while (!entering.empty()) {
			registerPiece(entering);
		}
		listPending();
	}

	void SeenArea::queue(const Frame& eye, Ring shape) {
		waiting.push_back({.seen = SeenShape(planet, eye, std::move(shape)), .queuedTick = ticks});
		listPending();
	}

	void SeenArea::queueSightPolygon(const Frame& eye, Ring polygon, Look look) {
		waiting.push_back(
			{.seen = SeenShape(planet, eye, std::move(polygon)), .origin = Origin::Polygon, .queuedTick = ticks, .look = std::move(look)}
		);
		listPending();
	}

	void SeenArea::queueSightAt(const Frame& eye, Look look) {
		if (!sightBuilder) {
			return;
		}
		BuiltSight built = sightBuilder(eye, look.sightRadiusMm, look.rimRanges);
		if (geometry::simpleAround(built.shape, {0, 0})) {
			look.rimRanges = built.rimRanges;
			queueSightPolygon(eye, std::move(built.shape), std::move(look));
		}
	}

	Ring SeenArea::rimIn(const Frame& frame, const Rim& rim) {
		return SightTurn(rim.eye, frame).ring(rimOf({0, 0}, rim.ranges));
	}

	// By the corners of the flat box round it: a leg grows every tick, and has a hundred corners or more of its own.
	SpaceBox SeenArea::boxOfLeg(const Frame& start, const Ring& ring) const {
		Vec2i64 low = ring.front();
		Vec2i64 high = low;
		for (const Vec2i64& corner : ring) {
			low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
			high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
		}
		const std::array corners{
			start.toPlace(low), start.toPlace(Vec2i64{high.x, low.y}), start.toPlace(high), start.toPlace(Vec2i64{low.x, high.y})
		};
		return geometry::globe::boxRound(planet, corners);
	}

	void SeenArea::join(const Ring& first, const Ring& second, Ring& out) {
		work.legJoins += 1;
		work.legVerticesJoined += first.size() + second.size();
		hull.join(first, second, out);
	}

	bool SeenArea::setOpenLeg(LegId leg, const Frame& start, const Rim& rim, const std::optional<Rim>& inherited) {
		assert(std::ranges::all_of(rim.ranges, [](std::int64_t range) { return range >= geometry::kForestShapeLeastRangeMm; }));
		const auto	  found = openLegs.find(leg);
		const Frame&  frame = found == openLegs.end() ? start : found->second.shape.seen.frame;
		const Vec2i64 middle = frame.toMillimeters(rim.middle);
		if (std::max(std::abs(middle.x), std::abs(middle.y)) > kLegReachMillimeters) {
			return false;
		}
		if (found == openLegs.end()) {
			Ring held = rimIn(frame, rim);
			Ring round = held;
			if (inherited.has_value()) {
				join(held, movedBy(rimIn(frame, *inherited), frame.toMillimeters(inherited->middle), moved), held);
			}
			grownLeg = held;
			if (middle != Vec2i64{0, 0}) {
				join(held, movedBy(round, middle, moved), grownLeg);
			}
			if (grownLeg.size() > kSoftLegMostVertices) {
				return false;
			}
			openLegs.emplace(
				leg,
				OpenLeg{
					.shape = {.seen = SeenShape(planet, frame, grownLeg), .origin = Origin::Leg},
					.held = std::move(held),
					.rim = std::move(round),
					.rimEye = rim.eye,
					.ranges = rim.ranges,
					.middle = middle,
				}
			);
			listPending();
			return true;
		}

		OpenLeg& open = found->second;
		// Equal ranges are a disc whichever way its sides face.
		const bool changed = open.ranges != rim.ranges || (rim.eye.origin() != open.rimEye.origin() && !allEqual(rim.ranges) &&
														   !SightTurn(open.rimEye, rim.eye).keepsSides());
		if (open.middle == middle && !changed) {
			return true;
		}
		// The present ranges run on to where he stands, and new ones join there: what is drawn round him still eases from the old.
		join(changed ? open.shape.seen.outline : open.held, movedBy(open.rim, middle, moved), grownLeg);
		Ring round;
		if (changed) {
			round = rimIn(frame, rim);
			join(grownLeg, movedBy(round, middle, moved), grownLeg);
		}
		if (grownLeg.size() > kSoftLegMostVertices) {
			return false;
		}
		if (changed) {
			open.held = grownLeg;
			open.rim = std::move(round);
			open.rimEye = rim.eye;
			open.ranges = rim.ranges;
		}
		open.middle = middle;
		open.shape.seen.box = boxOfLeg(frame, grownLeg);
		std::swap(open.shape.seen.outline, grownLeg);
		return true;
	}

	void SeenArea::closeLeg(LegId leg) {
		const auto found = openLegs.find(leg);
		if (found == openLegs.end()) {
			return;
		}
		found->second.shape.queuedTick = ticks;
		waiting.push_back(std::move(found->second.shape));
		openLegs.erase(found);
		listPending();
	}

	void SeenArea::update() {
		markPhase(TickPhase::Tests);
		for (std::size_t tested = 0; tested < kSeenRingsPerTick && !waiting.empty(); ++tested) {
			if (!covered(waiting.front())) {
				uncovered.push_back(std::move(waiting.front()));
			}
			waiting.pop_front();
		}
		markPhase(TickPhase::Cuts);
		for (std::size_t cut = 0; entering.size() < kSeenPiecesRegisteredPerTick && cut < kSeenRingsPerTick && !uncovered.empty(); ++cut) {
			mostCutWait = std::max(mostCutWait, ticks - uncovered.front().queuedTick);
			enter(uncovered.front());
			uncovered.pop_front();
		}
		std::size_t count = 0;
		for (std::deque<PendingShape>* from : {&entering, &sweepEntering}) {
			for (; count < kSeenPiecesRegisteredPerTick && !from->empty(); ++count) {
				registerPiece(*from);
			}
		}
		listPending(); // the builder may ask what is seen
		markPhase(TickPhase::Sweeps);
		for (std::size_t built = 0;
			 sightBuilder && built < kSeenSweepPointsPerTick && sweepEntering.size() < kSeenPiecesRegisteredPerTick && !sweeps.empty();
			 ++built) {
			const SweepPoint point = sweeps.front();
			sweeps.pop_front();
			commitSweep(point);
		}
		listPending();
		markPhase(TickPhase::End);
		++ticks;
		lastWork = std::exchange(work, {});
	}

	// The skirt is not in the test, only in what goes in.
	bool SeenArea::covered(const PendingShape& shape) {
		mostTestWait = std::max(mostTestWait, ticks - shape.queuedTick);
		++work.shapesTested;
		if (ground.covers(shape.seen)) {
			++dropped;
			return true;
		}
		return false;
	}

	void SeenArea::enter(const PendingShape& shape) {
		const Frame& eye = shape.seen.frame;
		Ring		 grown;
		if (shape.look.has_value()) {
			grown = geometry::skirtedSightShape(
				shape.seen.outline, {0, 0}, rimOf({0, 0}, shape.look->rimRanges), SeenGround::kSkirtMillimeters
			);
			skipped += grown.empty() ? 1 : 0;
		}
		++work.shapesCut;
		const std::optional<SeenShape> skirted =
			grown.empty() ? std::nullopt : std::optional<SeenShape>(std::in_place, planet, eye, std::move(grown));
		const SeenShape& cut = skirted.has_value() ? *skirted : shape.seen;
		work.verticesCut += cut.outline.size();
		if (ground.frontier(cut, pieces) == SightFrontier::Covered) {
			++dropped;
			return;
		}
		if (shape.look.has_value() && !shape.look->walk.corners.empty() && sightBuilder && addsNearRim(pieces, shape.look->rimRanges)) {
			queueSweep(eye, *shape.look);
		}
		std::deque<PendingShape>& into = shape.origin == Origin::Sweep ? sweepEntering : entering;
		for (Ring& piece : pieces) {
			into.push_back({.seen = SeenShape(planet, eye, std::move(piece)), .origin = shape.origin});
		}
	}

	void SeenArea::registerPiece(std::deque<PendingShape>& from) {
		markPhase(TickPhase::Patch);
		const PendingShape& piece = from.front();
		if (changedBoxes.size() == kSeenChangedBoxesMost) {
			SpaceBox whole = changedBoxes.front();
			for (const SpaceBox& box : changedBoxes) {
				whole = whole.with(box);
			}
			changedBoxes.assign(1, whole);
		}
		changedBoxes.push_back(piece.seen.box.grown(2)); // cutting moves an edge
		++registeredFrom[static_cast<std::size_t>(piece.origin)];
		++work.piecesRegistered;
		work.verticesRegistered += piece.seen.outline.size();
		const geometry::globe::PatchReport report = ground.add(piece.seen.frame, {&piece.seen.outline, 1});
		registered +=
			static_cast<std::size_t>(std::ranges::count_if(report.added, [](auto ring) { return ring != geometry::nav::kNoRing; }));
		from.pop_front();
	}

	// Each run, a walk's points between two looks, keeps its ends and every other point between them. When none has any to give,
	// the oldest goes whole.
	void SeenArea::thinSweeps() {
		std::deque<SweepPoint> kept;
		for (std::size_t first = 0; first < sweeps.size();) {
			std::size_t end = first;
			while (end < sweeps.size() && sweeps[end].run == sweeps[first].run) {
				++end;
			}
			for (std::size_t index = first; index < end; ++index) {
				if (index + 1 == end || (index - first) % 2 == 0) {
					kept.push_back(sweeps[index]);
				}
			}
			first = end;
		}
		if (kept.size() == sweeps.size()) {
			const std::uint64_t oldest = kept.front().run;
			while (!kept.empty() && kept.front().run == oldest) {
				kept.pop_front();
			}
			++sweepRunsDropped;
		}
		const std::size_t dropping = sweeps.size() - kept.size();
		sweepsDropped += dropping;
		work.sweepPointsDropped += dropping;
		sweeps = std::move(kept);
	}

	// Points at most kSeenSweepSpacingMm apart along the walk and at its turns, all worked out in the frame at the look. A
	// point's rim lies between those of the two looks at the ends, less what it would see past the nearer one's
	// (sight-softening.md 6.4): without that every corner of a rim would add a sliver.
	void SeenArea::queueSweep(const Frame& eye, const Look& look) {
		std::vector<Vec2i64> corners;
		std::ranges::transform(look.walk.corners, std::back_inserter(corners), [&](const Place& place) {
			return eye.toMillimeters(place);
		});
		constexpr Vec2i64 kTo{0, 0};
		corners.push_back(kTo);
		const Vec2i64	  start = corners.front();
		const SightRanges startRanges = SightTurn(Frame(planet, look.walk.corners.front()), eye).sides(look.walk.startRanges);
		constexpr double  kHalfSideAngle = std::numbers::pi / static_cast<double>(kSightSides);
		double			  walkLength = 0.0;
		for (std::size_t corner = 0; corner + 1 < corners.size(); ++corner) {
			walkLength += distanceBetween(corners[corner], corners[corner + 1]);
		}
		const std::uint64_t run = ++sweepRuns;
		const auto			queuePoint = [&](const Vec2i64& point, double along) {
			 const double		fraction = walkLength > 0.0 ? std::clamp(along / walkLength, 0.0, 1.0) : 0.0;
			 const bool			nearStart = distanceBetween(point, start) <= distanceBetween(point, kTo);
			 const SightRanges& nearer = nearStart ? startRanges : look.rimRanges;
			 SightRanges		ranges{};
			 std::int64_t		strays = 0;
			 for (std::size_t side = 0; side < kSightSides; ++side) {
				 const auto from = static_cast<double>(startRanges[side]);
				 ranges[side] = static_cast<std::int64_t>(std::floor(from + (static_cast<double>(look.rimRanges[side]) - from) * fraction));
				 strays = std::max(strays, std::abs(ranges[side] - nearer[side]));
			 }
			 const double apart = std::min(distanceBetween(point, start), distanceBetween(point, kTo)) + static_cast<double>(strays);
			 const double inset = kHalfSideAngle * apart + apart * apart / (2.0 * static_cast<double>(std::ranges::max(ranges)));
			 const auto	  insetMm = static_cast<std::int64_t>(std::ceil(inset)) + 1;
			 for (std::int64_t& range : ranges) {
				 range = std::max(geometry::kForestShapeLeastRangeMm, range - insetMm);
			 }
			 if (sweeps.size() == kSeenSweepPointsMost) {
				 thinSweeps();
			 }
			 const Place place = eye.toPlace(point);
			 sweeps.push_back(
				 {.eye = place,
						  .sightRadiusMm = look.sightRadiusMm,
						  .rimRanges = SightTurn(eye, Frame(planet, place)).sides(ranges),
						  .run = run}
			 );
		};
		double walked = 0.0;
		for (std::size_t corner = 0; corner + 1 < corners.size(); ++corner) {
			const Vec2i64& from = corners[corner];
			const Vec2i64  along = corners[corner + 1] - from;
			const double   stretch = distanceBetween(corners[corner + 1], from);
			const auto	   steps = static_cast<std::int64_t>(std::ceil(stretch / static_cast<double>(kSeenSweepSpacingMm)));
			if (corner > 0) {
				queuePoint(from, walked);
			}
			for (std::int64_t step = 1; step < steps; ++step) {
				queuePoint(
					from + Vec2i64{along.x * step / steps, along.y * step / steps},
					walked + stretch * static_cast<double>(step) / static_cast<double>(steps)
				);
			}
			walked += stretch;
		}
	}

	// It was never pending, so what the true shape would add is its test. That is not the cut enter makes, of the skirted one: a
	// shape that adds nothing would still add a strip of skirt.
	void SeenArea::commitSweep(const SweepPoint& point) {
		++swept;
		++work.sweepPointsBuilt;
		const Frame eye(planet, point.eye);
		BuiltSight	built = sightBuilder(eye, point.sightRadiusMm, point.rimRanges);
		if (!geometry::simpleAround(built.shape, {0, 0})) {
			++skipped;
			return;
		}
		++work.sweepFrontierTests;
		work.verticesCut += built.shape.size();
		const PendingShape shape{
			.seen = SeenShape(planet, eye, std::move(built.shape)),
			.origin = Origin::Sweep,
			.look = Look{.sightRadiusMm = point.sightRadiusMm, .rimRanges = built.rimRanges, .walk = {}},
		};
		if (ground.frontier(shape.seen, pieces) == SightFrontier::Covered) {
			++dropped;
			return;
		}
		enter(shape);
	}

	void SeenArea::takeChangedBoxes(std::vector<SpaceBox>& out) {
		out.insert(out.end(), changedBoxes.begin(), changedBoxes.end());
		changedBoxes.clear();
	}

	SeenArea::Pending SeenArea::pending() const {
		return {openLegs.size(), waiting.size() + uncovered.size(), entering.size() + sweepEntering.size()};
	}

	void SeenArea::listPending() {
		pendingShapes.clear();
		for (const auto& [leg, open] : openLegs) {
			pendingShapes.push_back(&open.shape.seen);
		}
		for (const std::deque<PendingShape>* shapes : {&waiting, &uncovered, &entering, &sweepEntering}) {
			std::ranges::transform(*shapes, std::back_inserter(pendingShapes), [](const PendingShape& shape) { return &shape.seen; });
		}
	}

	void SeenArea::markPhase(TickPhase phase) const {
		if (phaseListener != nullptr) {
			phaseListener->phaseBegins(phase);
		}
	}

} // namespace vision::globe
