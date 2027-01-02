#include "WorkedGround.h"

#include "StripCutter.h"

#include <boolean/RingBoolean.h>
#include <offset/WallOffset.h>
#include <polygon/Polygon.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <utility>

namespace fields {

	using geometry::RegionPolygon;
	using geometry::Ring;

	namespace {

		// Whether an edge is on a line that strips and stops are cut on, and long enough for a slit beside it to matter.
		bool isAlongACut(const geometry::Vec2i64& run) {
			return (run.x == 0 || run.y == 0) && std::max(std::abs(run.x), std::abs(run.y)) >= kLeastWorkedMm;
		}

		void simplifyWorkedRing(Ring& ring) {
			geometry::simplifyRing(ring, 0); // so that each straight run is one edge
			std::vector<std::size_t> ends;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const geometry::Vec2i64& before = ring[(corner + ring.size() - 1) % ring.size()];
				const geometry::Vec2i64& after = ring[(corner + 1) % ring.size()];
				if (isAlongACut(ring[corner] - before) || isAlongACut(after - ring[corner])) {
					ends.push_back(corner);
				}
			}
			geometry::simplifyRing(ring, geometry::kBooleanSimplifyEpsMm, ends);
		}

		std::vector<Ring> ringsOf(const std::vector<RegionPolygon>& ground) {
			std::vector<Ring> rings;
			for (const RegionPolygon& polygon : ground) {
				rings.push_back(polygon.outer);
				rings.insert(rings.end(), polygon.holes.begin(), polygon.holes.end());
			}
			return rings;
		}

		std::vector<geometry::TreeBox> boxesOf(const std::vector<RegionPolygon>& ground) {
			std::vector<geometry::TreeBox> boxes;
			boxes.reserve(ground.size());
			for (const RegionPolygon& polygon : ground) {
				boxes.push_back(boxOf(polygon.outer));
			}
			return boxes;
		}

		// Ground by which of its rings come near some boxes. A ring clear of them stays as it is. A hole of a polygon that isn't
		// clear goes back into whichever holds it afterwards (putBack).
		struct PartedGround {
			std::vector<Ring>		   met;
			std::vector<Ring>		   clearHoles;
			std::vector<RegionPolygon> clear;
		};

		PartedGround partedBy(const std::vector<geometry::TreeBox>& boxes, std::vector<RegionPolygon> ground) {
			const auto isMet = [&boxes](const Ring& ring) {
				return std::ranges::any_of(boxes, [box = boxOf(ring)](const geometry::TreeBox& other) { return box.meets(other); });
			};
			PartedGround parted;
			for (RegionPolygon& polygon : ground) {
				if (!isMet(polygon.outer)) {
					parted.clear.push_back(std::move(polygon));
					continue;
				}
				parted.met.push_back(std::move(polygon.outer));
				for (Ring& hole : polygon.holes) {
					(isMet(hole) ? parted.met : parted.clearHoles).push_back(std::move(hole));
				}
			}
			return parted;
		}

		void putBack(std::vector<Ring> holes, std::vector<RegionPolygon>& ground) {
			for (Ring& hole : holes) {
				RegionPolygon* holder = nullptr;
				for (RegionPolygon& polygon : ground) {
					// A corner of the hole may be on the outline, but never all of them.
					const bool holds = std::ranges::any_of(hole, [&polygon](const geometry::Vec2i64& corner) {
						return geometry::pointInPolygon(corner, polygon.outer) == geometry::PointInPolygon::Inside;
					});
					if (holds &&
						(holder == nullptr || geometry::signedAreaDoubled(polygon.outer) < geometry::signedAreaDoubled(holder->outer))) {
						holder = &polygon;
					}
				}
				if (holder != nullptr) {
					holder->holes.push_back(std::move(hole));
				}
			}
		}

		// What is cut along a line in other axes is off it by the rounding of its corners: at the cut, where two edges cross,
		// and when it is moved back.
		constexpr std::int64_t kMostOffLineMm = 3;

		// The lines that the long straight edges of some ground are on, across its rows and along them. In order.
		struct CutLines {
			std::vector<std::int64_t> across; // each an x
			std::vector<std::int64_t> along;  // each a y
		};

		CutLines linesOf(const std::vector<Ring>& rings) {
			CutLines lines;
			for (const Ring& ring : rings) {
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					const geometry::Vec2i64& start = ring[corner];
					const geometry::Vec2i64	 run = ring[(corner + 1) % ring.size()] - start;
					if (isAlongACut(run)) {
						run.x == 0 ? lines.across.push_back(start.x) : lines.along.push_back(start.y);
					}
				}
			}
			std::ranges::sort(lines.across);
			std::ranges::sort(lines.along);
			return lines;
		}

		// The nearest of `lines` where that is near enough to have been meant, and `at` itself where none is.
		std::int64_t onItsLine(std::int64_t at, const std::vector<std::int64_t>& lines) {
			const auto	 after = std::ranges::lower_bound(lines, at);
			std::int64_t nearest = at;
			std::int64_t least = kMostOffLineMm + 1;
			if (after != lines.begin() && at - *std::prev(after) < least) {
				nearest = *std::prev(after);
				least = at - nearest;
			}
			if (after != lines.end() && *after - at < least) {
				nearest = *after;
			}
			return nearest;
		}

		// movedToRows, with the corners that were cut on one of `lines` back on it. Otherwise the ground of one band ends a
		// millimetre short of the next one's, in a slit as long as the band that nothing fills.
		std::optional<RegionPolygon>
		movedOntoLines(const RowAxes& from, const RowAxes& to, const geometry::RegionRings& ground, const CutLines& lines) {
			std::optional<RegionPolygon> moved = movedToRows(from, to, ground);
			if (!moved || from == to) {
				return moved;
			}
			const auto settle = [&lines](Ring& ring) {
				for (geometry::Vec2i64& corner : ring) {
					corner = {onItsLine(corner.x, lines.across), onItsLine(corner.y, lines.along)};
				}
			};
			settle(moved->outer);
			std::ranges::for_each(moved->holes, settle);
			return moved;
		}

		// Takes out of the patch what it has under `ground`, which is in `rows`, and so is what it gives. Each side of the cut is
		// cut in the axes it is kept in: what goes keeps to the lines its strip was cut on, and what stays isn't rounded again
		// at every cut.
		std::vector<RegionPolygon> takeUnder(GroundPatch& patch, const RowAxes& rows, const std::vector<RegionPolygon>& ground) {
			using geometry::FillRule;
			using geometry::OutlineDetail;
			std::vector<RegionPolygon> under;
			for (const RegionPolygon& polygon : ground) {
				if (auto moved = movedToRows(rows, patch.rows, polygon)) {
					under.push_back(std::move(*moved));
				}
			}
			PartedGround parted = partedBy(boxesOf(under), patch.ground);
			if (parted.met.empty()) {
				return {};
			}
			std::vector<Ring> groundRings = ringsOf(ground);
			const CutLines	  lines = linesOf(groundRings);
			std::vector<Ring> metInRows;
			for (const Ring& ring : parted.met) {
				if (auto moved = movedOntoLines(patch.rows, rows, ring, lines)) {
					metInRows.push_back(std::move(moved->outer));
				}
			}
			const std::vector<std::vector<Ring>> goes = geometry::snapRounded({std::move(metInRows), std::move(groundRings)});
			std::vector<RegionPolygon> taken = geometry::regionOfFills({goes[0], goes[1]}, {}, FillRule::NonZero, OutlineDetail::Exact);
			if (taken.empty()) {
				return taken;
			}

			const std::vector<std::vector<Ring>> stays =
				patch.rows == rows ? goes : geometry::snapRounded({std::move(parted.met), ringsOf(under)});
			std::vector<RegionPolygon> rest = geometry::regionOfFills({stays[0]}, {stays[1]}, FillRule::NonZero, OutlineDetail::Exact);
			simplifyWorked(rest);
			putBack(std::move(parted.clearHoles), rest);
			const auto crumbs =
				std::stable_partition(rest.begin(), rest.end(), [](const RegionPolygon& polygon) { return !tooSmallToWork(polygon); });
			for (auto crumb = crumbs; crumb != rest.end(); ++crumb) {
				// One that was only rounding comes down to a line.
				if (auto moved = movedOntoLines(patch.rows, rows, *crumb, lines);
					moved && geometry::signedAreaDoubled(moved->outer).sign() > 0) {
					taken.push_back(std::move(*moved));
				}
			}
			rest.erase(crumbs, rest.end());
			std::ranges::move(parted.clear, std::back_inserter(rest));
			patch.ground = std::move(rest);
			++patch.revision;
			return taken;
		}

	} // namespace

	void simplifyWorked(std::vector<RegionPolygon>& ground) {
		const auto hasNoWidth = [](const Ring& ring) { return geometry::signedAreaDoubled(ring).sign() == 0; };
		for (RegionPolygon& polygon : ground) {
			simplifyWorkedRing(polygon.outer);
			std::ranges::for_each(polygon.holes, simplifyWorkedRing);
			std::erase_if(polygon.holes, hasNoWidth);
		}
		std::erase_if(ground, [&hasNoWidth](const RegionPolygon& polygon) { return hasNoWidth(polygon.outer); });
	}

	bool tooSmallToWork(const geometry::RegionRings& ground) {
		constexpr double kLeastAreaSquareMm = 10'000.0;
		geometry::Int128 doubledArea(0);
		double			 perimeter = 0.0;
		for (const Ring& ring : ground) {
			doubledArea = doubledArea + geometry::signedAreaDoubled(ring);
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const geometry::Vec2i64 run = ring[(corner + 1) % ring.size()] - ring[corner];
				perimeter += std::sqrt(geometry::dot(run, run).toDouble());
			}
		}
		const double doubled = std::abs(doubledArea.toDouble()); // a hole by itself winds the other way
		return doubled < 2.0 * kLeastAreaSquareMm || doubled < static_cast<double>(kLeastWorkedMm) * perimeter;
	}

	geometry::TreeBox boxOf(const Ring& ring) {
		const auto [west, east] = std::ranges::minmax(ring, {}, &geometry::Vec2i64::x);
		const auto [north, south] = std::ranges::minmax(ring, {}, &geometry::Vec2i64::y);
		return {
			.lowX = static_cast<double>(west.x),
			.lowY = static_cast<double>(north.y),
			.highX = static_cast<double>(east.x),
			.highY = static_cast<double>(south.y),
		};
	}

	std::int64_t Stretch::reached() const {
		const std::int64_t way = std::llround(workedMm);
		return to < from ? from - way : from + way;
	}

	double Stretch::squareMetersDone() const {
		return geometry::regionAreaSquareMeters(ground) * workedMm / static_cast<double>(std::abs(to - from));
	}

	geometry::Vec2i64 Stretch::middleAhead() const {
		return fields::middleAhead(ground, from, to, workedMm);
	}

	geometry::Vec2i64 middleAhead(const RegionPolygon& ground, std::int64_t from, std::int64_t to, double workedMm) {
		const std::int64_t length = std::abs(to - from);
		const std::int64_t way =
			std::clamp<std::int64_t>(std::llround(workedMm) + kLeastWorkedMm, 1, std::max<std::int64_t>(length - 1, 1));
		const std::int64_t along = to < from ? from - way : from + way;
		std::vector<double> crossings;
		const auto			cross = [&crossings, along](const Ring& ring) {
			 for (std::size_t index = 0; index < ring.size(); ++index) {
				 const geometry::Vec2i64& start = ring[index];
				 const geometry::Vec2i64& end = ring[(index + 1) % ring.size()];
				 if ((start.x <= along) != (end.x <= along)) {
					 const double share = static_cast<double>(along - start.x) / static_cast<double>(end.x - start.x);
					 crossings.push_back(static_cast<double>(start.y) + share * static_cast<double>(end.y - start.y));
				 }
			 }
		};
		cross(ground.outer);
		std::ranges::for_each(ground.holes, cross);
		std::ranges::sort(crossings);
		double middle = 0.0;
		double widest = -1.0;
		for (std::size_t index = 0; index + 1 < crossings.size(); index += 2) {
			if (const double width = crossings[index + 1] - crossings[index]; width > widest) {
				widest = width;
				middle = (crossings[index] + crossings[index + 1]) / 2.0;
			}
		}
		return {along, std::llround(middle)};
	}

	const Stretch* WorkedGround::stretchOn(const StripKey& strip) const {
		const auto found = std::ranges::find(begun, strip, &Stretch::strip);
		return found != begun.end() ? &*found : nullptr;
	}

	void WorkedGround::begin(Stretch stretch) {
		assert(stretchOn(stretch.strip) == nullptr && "a strip is worked by one at a time");
		begun.push_back(std::move(stretch));
	}

	bool WorkedGround::moveOn(ecs::EntityID worker, const StripKey& strip, double millimeters) {
		const auto found = std::ranges::find(begun, strip, &Stretch::strip);
		if (found == begun.end() || found->isEnded || found->worker != worker) {
			return false;
		}
		found->workedMm = std::min(found->workedMm + millimeters, static_cast<double>(std::abs(found->to - found->from)));
		return true;
	}

	void WorkedGround::spendSeed(const StripKey& strip) {
		const auto found = std::ranges::find(begun, strip, &Stretch::strip);
		assert(found != begun.end() && "nobody began that strip");
		found->seedUnits += 1.0;
	}

	void WorkedGround::setYield(const StripKey& strip, double unitsPerSquareMeter) {
		const auto found = std::ranges::find(begun, strip, &Stretch::strip);
		assert(found != begun.end() && "nobody began that strip");
		found->unitsPerSquareMeter = unitsPerSquareMeter;
	}

	void WorkedGround::end(const StripKey& strip) {
		const auto found = std::ranges::find(begun, strip, &Stretch::strip);
		assert(found != begun.end() && "nobody began that strip");
		found->isEnded = true;
	}

	std::optional<StripKey> WorkedGround::joinEnded(const WorkCrop& workCrop) {
		const auto ended = std::ranges::find_if(begun, &Stretch::isEnded);
		if (ended == begun.end()) {
			return std::nullopt;
		}
		const Stretch stretch = std::move(*ended);
		begun.erase(ended);
		const StripCutter				 cutter(stretch, *this);
		const std::vector<RegionPolygon> ground = cutter.openBetween(stretch.strip, stretch.ground, stretch.from, stretch.reached());
		if (stretch.strip.work == StripWork::Till) {
			join(stretch.rows, ground);
		} else {
			workCrop(stretch, ground);
		}
		return stretch.strip;
	}

	void WorkedGround::join(const RowAxes& rows, const std::vector<RegionPolygon>& ground) {
		if (ground.empty()) {
			return;
		}
		std::vector<RegionPolygon> tilled = take(rows, ground, {.state = GroundState::Worked});
		tilled.insert(tilled.begin(), ground.begin(), ground.end());
		add(rows, {.state = GroundState::Tilled}, tilled);
	}

	void WorkedGround::move(const RowAxes& rows, const std::vector<RegionPolygon>& ground, const GroundUse& from, const GroundUse& to) {
		add(rows, to, take(rows, ground, from));
	}

	std::vector<RegionPolygon>
	WorkedGround::take(const RowAxes& rows, const std::vector<RegionPolygon>& ground, const GroundUse& use) {
		std::vector<RegionPolygon> taken;
		for (GroundPatch& patch : records) {
			if (patch.use == use && !patch.ground.empty() && canMeet(rows.frame, patch.rows.frame)) {
				std::ranges::move(takeUnder(patch, rows, ground), std::back_inserter(taken));
			}
		}
		return taken;
	}

	double WorkedGround::squareMetersSown(PlantingId planting) const {
		double squareMeters = 0.0;
		for (const GroundPatch& patch : records) {
			if (patch.use == GroundUse{.state = GroundState::Sown, .planting = planting}) {
				for (const RegionPolygon& polygon : patch.ground) {
					squareMeters += geometry::regionAreaSquareMeters(polygon);
				}
			}
		}
		return squareMeters;
	}

	void WorkedGround::endPlanting(PlantingId planting) {
		const GroundUse sown{.state = GroundState::Sown, .planting = planting};
		for (std::size_t index = 0; index < records.size(); ++index) { // adding may begin a patch
			GroundPatch& patch = records[index];
			if (patch.use != sown || patch.ground.empty()) {
				continue;
			}
			const RowAxes					 rows = patch.rows;
			const std::vector<RegionPolygon> ground = std::exchange(patch.ground, {});
			++patch.revision;
			add(rows, {.state = GroundState::Worked}, ground);
		}
	}

	void WorkedGround::add(const RowAxes& rows, const GroundUse& use, const std::vector<RegionPolygon>& ground) {
		assert((use.state == GroundState::Sown) == (use.planting != kInvalidPlanting) && "a planting stands in Sown ground alone");
		if (ground.empty()) {
			return;
		}
		auto patch = std::ranges::find_if(records, [&](const GroundPatch& each) { return each.use == use && each.rows == rows; });
		if (patch == records.end()) {
			records.push_back({.rows = rows, .use = use, .ground = {}});
			patch = std::prev(records.end());
		}

		const std::vector<geometry::TreeBox> boxes = boxesOf(ground);
		for (const geometry::TreeBox& box : boxes) {
			joins.push_back({.patch = static_cast<std::size_t>(std::distance(records.begin(), patch)), .box = box});
		}
		PartedGround			   parted = partedBy(boxes, std::move(patch->ground));
		std::vector<RegionPolygon> joined =
			geometry::unionOfFills(geometry::snapRounded({std::move(parted.met), ringsOf(ground)}), geometry::OutlineDetail::Exact);
		simplifyWorked(joined);
		for (RegionPolygon& polygon : joined) {
			std::erase_if(polygon.holes, [](const Ring& hole) { return tooSmallToWork(hole); });
		}
		putBack(std::move(parted.clearHoles), joined);
		std::ranges::move(parted.clear, std::back_inserter(joined));
		patch->ground = std::move(joined);
		++patch->revision;
	}

} // namespace fields
