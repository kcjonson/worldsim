#include "GroundOffSites.h"

#include "EntityPosition.h"
#include "systems/NavigationSystem.h"

#include <construction/ConstructionWorld.h>
#include <predicates/Predicates.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace ecs {

	std::optional<world::WorldPoint> groundOffSites(
		const world::WorldPoint&			   from,
		std::span<const FootprintBounds>	   sites,
		const construction::ConstructionWorld& constructionWorld,
		const NavigationSystem*				   navigation,
		float								   margin
	) {
		const auto outlineOf = [](const world::PointRing& ring) { return FootprintBounds{ring}; };
		std::vector<FootprintBounds> outlines;
		for (const FootprintBounds& site : sites) {
			if (site.frame.reaches(from)) {
				outlines.push_back(outlineOf(site.ring));
			}
		}
		std::vector<FootprintBounds> floors;
		for (const construction::Foundation& foundation : constructionWorld.foundations()) {
			if (foundation.state == construction::FoundationState::Built) {
				if (FootprintBounds floor = outlineOf(foundation.ring); floor.frame.reaches(from)) {
					floors.push_back(std::move(floor));
				}
			}
		}

		// Past each edge at the spot on it nearest `from`, and past its two ends, which lead round a site on that side.
		struct Candidate {
			world::WorldPoint at;
			float			  meters = 0.0F;
		};
		std::vector<Candidate> candidates;
		const double		   marginMm = static_cast<double>(margin) * geometry::kMillimetersPerMeter;
		for (const FootprintBounds& outline : outlines) {
			const geometry::Ring&	corners = outline.millimeters.outer;
			const geometry::Vec2i64 place = outline.frame.millimeters(from);
			for (std::size_t index = 0; index < corners.size(); ++index) {
				const geometry::Vec2i64& start = corners[index];
				const geometry::Vec2i64& end = corners[(index + 1) % corners.size()];
				const glm::dvec2		 edge{static_cast<double>(end.x - start.x), static_cast<double>(end.y - start.y)};
				const double			 length = glm::length(edge);
				if (length <= 0.0) {
					continue;
				}
				// Counter-clockwise, so outside lies to the right.
				const glm::dvec2 push{edge.y / length * marginMm, -edge.x / length * marginMm};
				for (const double along : {geometry::closestOnSegment(place, start, end).t, 0.0, 1.0}) {
					const glm::dvec2 past = glm::dvec2{static_cast<double>(start.x), static_cast<double>(start.y)} + (edge * along) + push;
					const world::WorldPoint at = outline.frame.point(past / static_cast<double>(geometry::kMillimetersPerMeter));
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
		const auto	offAll = [&](const std::vector<FootprintBounds>& grounds, const world::WorldPoint& at) {
			 return std::ranges::all_of(grounds, [&](const FootprintBounds& ground) { return ground.nearestOutside(at, clear) == at; });
		};
		const auto nearest = [&](bool offFloors, bool sameSideOfWalls) {
			std::optional<Candidate> best;
			for (const Candidate& candidate : candidates) {
				if (best.has_value() && candidate.meters >= best->meters) {
					break;
				}
				std::optional<world::WorldPoint> at = candidate.at;
				if (navigation != nullptr && !navigation->isValidPosition(*at)) {
					at = navigation->nearestPathablePoint(*at);
				}
				if (!at.has_value() || !offAll(outlines, *at) || (offFloors && !offAll(floors, *at))) {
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
		std::optional<world::WorldPoint> found = nearest(true, true);
		if (!found.has_value()) {
			found = nearest(true, false);
		}
		return found.has_value() ? found : nearest(false, false);
	}

} // namespace ecs
