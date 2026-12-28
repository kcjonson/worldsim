#include "GroundOffSites.h"

#include "EntityPosition.h"
#include "systems/NavigationSystem.h"

#include <construction/ConstructionWorld.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace ecs {

	namespace {

		glm::dvec2 millimetersOf(geometry::Vec2i64 corner) {
			return {static_cast<double>(corner.x), static_cast<double>(corner.y)};
		}

		world::WorldPoint pointAt(const FootprintBounds& bounds, glm::dvec2 millimeters) {
			return bounds.frame.point(millimeters / static_cast<double>(geometry::kMillimetersPerMeter));
		}

	} // namespace

	GroundOffSites::GroundOffSites(
		std::span<const FootprintBounds>	   sites,
		const construction::ConstructionWorld& constructionWorld,
		float								   marginMeters,
		bool								   offFloors
	)
		: margin(marginMeters) {
		const double marginMm = static_cast<double>(margin) * geometry::kMillimetersPerMeter;
		outlines.reserve(sites.size());
		for (const FootprintBounds& site : sites) {
			Outline&			  outline = outlines.emplace_back(Outline{.bounds = FootprintBounds{site.ring}, .edges = {}});
			const geometry::Ring& corners = outline.bounds.millimeters.outer;
			outline.edges.reserve(corners.size());
			for (std::size_t index = 0; index < corners.size(); ++index) {
				const geometry::Vec2i64& start = corners[index];
				const geometry::Vec2i64& end = corners[(index + 1) % corners.size()];
				const glm::dvec2		 along = millimetersOf(end - start);
				const double			 length = glm::length(along);
				if (length <= 0.0) {
					continue;
				}
				// Counter-clockwise, so outside lies to the right.
				const glm::dvec2 push{along.y / length * marginMm, -along.x / length * marginMm};
				outline.edges.push_back({
					.start = start,
					.end = end,
					.push = push,
					.pastEnds = {pointAt(outline.bounds, millimetersOf(start) + push), pointAt(outline.bounds, millimetersOf(end) + push)},
				});
			}
		}
		for (const construction::Foundation& foundation : constructionWorld.foundations()) {
			if (offFloors && foundation.state == construction::FoundationState::Built) {
				floors.emplace_back(foundation.ring, foundation.holes);
			}
		}
	}

	std::optional<world::WorldPoint> GroundOffSites::nearest(const world::WorldPoint& from, const NavigationSystem* navigation) const {
		std::vector<const FootprintBounds*> sitesInReach;
		std::vector<const FootprintBounds*> floorsInReach;
		for (const FootprintBounds& floor : floors) {
			if (floor.frame.reaches(from)) {
				floorsInReach.push_back(&floor);
			}
		}

		// Past each edge at the spot on it nearest `from`, and past its two ends, which lead round a site on that side.
		struct Candidate {
			world::WorldPoint at;
			float			  meters = 0.0F;
		};
		std::vector<Candidate> candidates;
		for (const Outline& outline : outlines) {
			if (!outline.bounds.frame.reaches(from)) {
				continue;
			}
			sitesInReach.push_back(&outline.bounds);
			const geometry::Vec2i64 place = outline.bounds.frame.millimeters(from);
			for (const Edge& edge : outline.edges) {
				const glm::dvec2 spot =
					millimetersOf(edge.start) + (millimetersOf(edge.end - edge.start) * geometry::closestOnSegment(place, edge.start, edge.end).t);
				for (const world::WorldPoint& at : {pointAt(outline.bounds, spot + edge.push), edge.pastEnds[0], edge.pastEnds[1]}) {
					candidates.push_back({.at = at, .meters = metersApart(from, at)});
				}
			}
		}
		std::ranges::stable_sort(candidates, {}, &Candidate::meters);

		// A thing in a placed obstacle, a stone in its own body, lies on the ground beside it.
		geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
		if (navigation != nullptr) {
			const std::optional<world::WorldPoint> beside =
				navigation->isValidPosition(from) ? std::optional(from) : navigation->nearestPathablePoint(from);
			label = beside.has_value() ? navigation->componentAt(*beside) : geometry::nav::kNoComponent;
		}
		// Clear of an outline by most of the margin, so somebody setting it down there stands off the site too.
		const float clear = margin * 0.9F;
		const auto	offAll = [&](const std::vector<const FootprintBounds*>& grounds, const world::WorldPoint& at) {
			 return std::ranges::all_of(grounds, [&](const FootprintBounds* ground) { return ground->nearestOutside(at, clear) == at; });
		};
		const auto nearestOff = [&](const std::vector<const FootprintBounds*>& floorsToAvoid, bool sameSideOfWalls) {
			std::optional<Candidate> best;
			for (const Candidate& candidate : candidates) {
				if (best.has_value() && candidate.meters >= best->meters) {
					break;
				}
				std::optional<world::WorldPoint> at = candidate.at;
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
					best = Candidate{.at = *at, .meters = meters};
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
