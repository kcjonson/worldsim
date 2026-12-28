#include "GroundOffSites.h"

#include "EntityPosition.h"
#include "systems/NavigationSystem.h"

#include <construction/ConstructionWorld.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <tuple>
#include <utility>
#include <vector>

namespace ecs {

	namespace {

		constexpr auto kMillimeters = static_cast<double>(geometry::kMillimetersPerMeter);

		constexpr std::size_t kEdgesInARun = 8;

		// More than rounding to places and back can move a spot.
		constexpr double kRoundingMm = 5.0;

		glm::dvec2 millimetersOf(geometry::Vec2i64 corner) {
			return {static_cast<double>(corner.x), static_cast<double>(corner.y)};
		}

		world::WorldPoint pointAt(const FootprintBounds& bounds, glm::dvec2 millimeters) {
			return bounds.frame.point(millimeters / kMillimeters);
		}

	} // namespace

	GroundOffSites::Outline::Outline(FootprintBounds ground)
		: bounds(std::move(ground)) {
		for (const geometry::Ring& corners : geometry::RegionRings{bounds.millimeters}) {
			const std::size_t ringStart = edges.size();
			for (std::size_t index = 0; index < corners.size(); ++index) {
				const geometry::Vec2i64& start = corners[index];
				const geometry::Vec2i64& end = corners[(index + 1) % corners.size()];
				if (start == end) {
					continue;
				}
				if ((edges.size() - ringStart) % kEdgesInARun == 0) {
					runs.push_back({.first = edges.size(), .lowest = start, .highest = start});
				}
				edges.push_back({.start = start, .end = end});
				Run& run = runs.back();
				run.end = edges.size();
				run.lowest = {std::min(run.lowest.x, end.x), std::min(run.lowest.y, end.y)};
				run.highest = {std::max(run.highest.x, end.x), std::max(run.highest.y, end.y)};
			}
		}
	}

	GroundOffSites::GroundOffSites(
		std::span<const FootprintBounds>	   sitesToAvoid,
		const construction::ConstructionWorld& constructionWorld,
		float								   marginMeters,
		bool								   offFloors
	)
		: margin(marginMeters) {
		const double marginMm = static_cast<double>(margin) * kMillimeters;
		sites.reserve(sitesToAvoid.size());
		for (const FootprintBounds& toAvoid : sitesToAvoid) {
			Outline& site = sites.emplace_back(FootprintBounds{toAvoid.ring});
			site.pastEdges.reserve(site.edges.size());
			for (const Edge& edge : site.edges) {
				const glm::dvec2 along = millimetersOf(edge.end - edge.start);
				const double	 length = glm::length(along);
				// Counter-clockwise, so outside lies to the right.
				const glm::dvec2 push{along.y / length * marginMm, -along.x / length * marginMm};
				site.pastEdges.push_back({
					.push = push,
					.ends = {pointAt(site.bounds, millimetersOf(edge.start) + push), pointAt(site.bounds, millimetersOf(edge.end) + push)},
				});
			}
			for (Run& run : site.runs) {
				const glm::dvec2 halfAcross = millimetersOf(run.highest - run.lowest) * 0.5;
				run.middle = pointAt(site.bounds, millimetersOf(run.lowest) + halfAcross);
				// A frame shows no distance shorter than it is on the ground, so this is enough there too.
				run.reachMeters = (glm::length(halfAcross) + marginMm + kRoundingMm) / kMillimeters;
			}
		}
		for (const construction::Foundation& foundation : constructionWorld.foundations()) {
			if (offFloors && foundation.state == construction::FoundationState::Built) {
				floors.emplace_back(FootprintBounds{foundation.ring, foundation.holes});
			}
		}
	}

	/// The spots past the edges of `sites`, the nearest `from` first, and of two as near the one that comes first in the
	/// sites: past each edge at the spot on it nearest `from`, and past its two ends, which lead round a site on that side.
	/// The spots of a run are worked out once none nearer is left.
	class GroundOffSites::SpotsNearestFirst {
	  public:
		struct Spot {
			world::WorldPoint at;
			float			  meters = 0.0F;
		};

		SpotsNearestFirst(const world::WorldPoint& from, std::span<const Outline* const> sites)
			: from(from),
			  sites(sites) {
			for (std::size_t site = 0; site < sites.size(); ++site) {
				for (std::size_t run = 0; run < sites[site]->runs.size(); ++run) {
					const Run& each = sites[site]->runs[run];
					ahead.push_back({
						.meters = static_cast<float>(world::distanceMeters(from, each.middle) - each.reachMeters),
						.isSpot = false,
						.site = site,
						.index = run,
						.at = {},
					});
				}
			}
			std::ranges::make_heap(ahead, isAfter);
		}

		/// The spot `index` places from the nearest, or null past the last.
		const Spot* get(std::size_t index) {
			while (index >= found.size() && !ahead.empty()) {
				std::ranges::pop_heap(ahead, isAfter);
				const Ahead next = ahead.back();
				ahead.pop_back();
				if (next.isSpot) {
					found.push_back({.at = next.at, .meters = next.meters});
				} else {
					addSpotsOf(next.site, sites[next.site]->runs[next.index]);
				}
			}
			return index < found.size() ? &found[index] : nullptr;
		}

	  private:
		/// A spot, or a run none of whose spots is nearer than `meters`.
		struct Ahead {
			float			  meters = 0.0F;
			bool			  isSpot = false;
			std::size_t		  site = 0;
			std::size_t		  index = 0; // of the run, or of the spot among the site's
			world::WorldPoint at;
		};

		// A run before a spot as near: it may hold one that comes first.
		static bool isAfter(const Ahead& first, const Ahead& second) {
			return std::tie(first.meters, first.isSpot, first.site, first.index) >
				   std::tie(second.meters, second.isSpot, second.site, second.index);
		}

		void addSpotsOf(std::size_t site, const Run& run) {
			const Outline&			outline = *sites[site];
			const geometry::Vec2i64 place = outline.bounds.frame.millimeters(from);
			for (std::size_t index = run.first; index < run.end; ++index) {
				const Edge&		 edge = outline.edges[index];
				const PastEdge&	 past = outline.pastEdges[index];
				const glm::dvec2 onEdge =
					millimetersOf(edge.start) + (millimetersOf(edge.end - edge.start) * geometry::closestOnSegment(place, edge.start, edge.end).t);
				const std::array spots{pointAt(outline.bounds, onEdge + past.push), past.ends[0], past.ends[1]};
				for (std::size_t spot = 0; spot < spots.size(); ++spot) {
					ahead.push_back({
						.meters = metersApart(from, spots[spot]),
						.isSpot = true,
						.site = site,
						.index = index * spots.size() + spot,
						.at = spots[spot],
					});
					std::ranges::push_heap(ahead, isAfter);
				}
			}
		}

		world::WorldPoint				from;
		std::span<const Outline* const> sites;
		std::vector<Ahead>				ahead; // a heap, the nearest on top
		std::vector<Spot>				found;
	};

	bool GroundOffSites::isClearOf(const Outline& ground, const world::WorldPoint& at, float clearMeters) {
		const FootprintBounds& bounds = ground.bounds;
		if (bounds.millimeters.outer.size() < 3 || !bounds.frame.reaches(at)) {
			return true;
		}
		const geometry::Vec2i64 point = bounds.frame.millimeters(at);
		const double			clearMm = static_cast<double>(clearMeters) * kMillimeters;
		const double			reachMm = clearMm + kRoundingMm;
		const auto				isInReach = [&](const geometry::Vec2i64& lowest, const geometry::Vec2i64& highest) {
			 return static_cast<double>(lowest.x - point.x) <= reachMm && static_cast<double>(point.x - highest.x) <= reachMm &&
					static_cast<double>(lowest.y - point.y) <= reachMm && static_cast<double>(point.y - highest.y) <= reachMm;
		};
		if (!isInReach(bounds.lowest, bounds.highest)) {
			return true;
		}
		bool isTooNear = false;
		for (const Run& run : ground.runs) {
			if (!isInReach(run.lowest, run.highest)) {
				continue;
			}
			for (std::size_t index = run.first; index < run.end; ++index) {
				const Edge&	 edge = ground.edges[index];
				const double distanceMm = geometry::closestOnSegment(point, edge.start, edge.end).distanceMm;
				// Just so far off an edge, being pushed off it may round to the same place.
				if (std::abs(distanceMm - clearMm) <= kRoundingMm) {
					return bounds.nearestOutside(at, clearMeters) == at;
				}
				isTooNear = isTooNear || distanceMm < clearMm;
			}
		}
		return !isTooNear && !bounds.contains(at);
	}

	std::optional<world::WorldPoint> GroundOffSites::nearest(const world::WorldPoint& from, const NavigationSystem* navigation) const {
		const auto inReach = [&from](const std::vector<Outline>& grounds) {
			std::vector<const Outline*> reaching;
			for (const Outline& ground : grounds) {
				if (ground.bounds.frame.reaches(from)) {
					reaching.push_back(&ground);
				}
			}
			return reaching;
		};
		const std::vector<const Outline*> sitesInReach = inReach(sites);
		const std::vector<const Outline*> floorsInReach = inReach(floors);
		SpotsNearestFirst				  spots(from, sitesInReach);

		// A thing in a placed obstacle, a stone in its own body, lies on the ground beside it.
		geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
		if (navigation != nullptr) {
			const std::optional<world::WorldPoint> beside =
				navigation->isValidPosition(from) ? std::optional(from) : navigation->nearestPathablePoint(from);
			label = beside.has_value() ? navigation->componentAt(*beside) : geometry::nav::kNoComponent;
		}
		// Clear of an outline by most of the margin, so somebody setting it down there stands off the site too.
		const float clear = margin * 0.9F;
		const auto	offAll = [&](const std::vector<const Outline*>& grounds, const world::WorldPoint& at) {
			 return std::ranges::all_of(grounds, [&](const Outline* ground) { return isClearOf(*ground, at, clear); });
		};
		const auto nearestOff = [&](const std::vector<const Outline*>& floorsToAvoid, bool sameSideOfWalls) {
			std::optional<SpotsNearestFirst::Spot> best;
			for (std::size_t index = 0; const SpotsNearestFirst::Spot* spot = spots.get(index); ++index) {
				if (best.has_value() && spot->meters >= best->meters) {
					break;
				}
				std::optional<world::WorldPoint> at = spot->at;
				if (navigation != nullptr && !navigation->isValidPosition(*at)) {
					at = navigation->nearestPathablePoint(*at);
				}
				if (!at.has_value() || !offAll(sitesInReach, *at) || !offAll(floorsToAvoid, *at)) {
					continue;
				}
				if (navigation != nullptr && ((label != geometry::nav::kNoComponent && navigation->componentAt(*at) != label) ||
											  (sameSideOfWalls && navigation->wallBlocksReach(from, *at)))) {
					continue;
				}
				if (const float meters = metersApart(from, *at); !best.has_value() || meters < best->meters) {
					best = SpotsNearestFirst::Spot{.at = *at, .meters = meters};
				}
			}
			return best.has_value() ? std::optional(best->at) : std::nullopt;
		};
		std::optional<world::WorldPoint> found = nearestOff(floorsInReach, true);
		if (!found.has_value()) {
			found = nearestOff(floorsInReach, false);
		}
		return found.has_value() || floorsInReach.empty() ? found : nearestOff({}, false);
	}

} // namespace ecs
