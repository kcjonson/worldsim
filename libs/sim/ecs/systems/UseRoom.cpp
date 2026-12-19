#include "UseRoom.h"

#include "../EntityPosition.h"
#include "NavigationSystem.h"
#include "PlayerVisibilitySystem.h"

#include <glm/common.hpp>

#include <algorithm>

namespace ecs {

	UseVerdict judgeUse(const UseInputs& inputs, const ItemOutlines& outlines, glm::vec2 position, float turnRadians) {
		UseVerdict verdict;
		if (outlines.useAreas.empty()) {
			return verdict;
		}
		glm::vec2			   lower = position;
		glm::vec2			   upper = position;
		std::vector<glm::vec2> seeds{position};
		for (const std::vector<assets::AreaPolygon>& area : outlines.useAreas) {
			for (const assets::AreaPolygon& polygon : area) {
				for (const glm::vec2 point : polygon.outer) {
					lower = glm::min(lower, point);
					upper = glm::max(upper, point);
				}
				seeds.insert(seeds.end(), polygon.outer.begin(), polygon.outer.end());
				verdict.reachesUnexplored = verdict.reachesUnexplored || (inputs.visibility != nullptr && !inputs.visibility->covers(playFramePoints(polygon.outer)));
			}
		}
		const glm::vec2 reach{assets::kLargestColonistRadiusMeters, assets::kLargestColonistRadiusMeters};

		// The item's own body always, whether or not the mesh has it yet; a pending target, or an installed item whose
		// rings haven't reached the mesh, from the index.
		std::vector<std::vector<glm::vec2>> obstacles = inputs.extraObstacles;
		obstacles.insert(obstacles.end(), outlines.collider.begin(), outlines.collider.end());
		std::vector<const PlacedItemIndex::Entry*> near;
		inputs.items.query(lower - reach, upper + reach, near);
		for (const PlacedItemIndex::Entry* other : near) {
			const bool itself = other->entity != kInvalidEntity && (other->entity == inputs.self || other->entity == inputs.ignore);
			const bool unmeshed = other->pending || (other->entity != kInvalidEntity && !inputs.navigation.placedObstacleInNavMesh(other->entity));
			if (!itself && unmeshed) {
				obstacles.insert(obstacles.end(), other->world.collider.begin(), other->world.collider.end());
			}
		}

		const std::vector<EntityID> openUnder{inputs.self, inputs.ignore};
		NavigationSystem::GroundNear meshed = inputs.navigation.groundNear(lower - reach, upper + reach, seeds, openUnder);
		verdict.reachesUnexplored = verdict.reachesUnexplored || meshed.reachesUnmeshed;
		assets::OpenGround ground{
			.faces = std::move(meshed.open), .blocked = std::move(meshed.blocked), .edges = std::move(meshed.blockedEdges), .meshEdges = std::move(meshed.meshEdges)
		};
		if (inputs.visibility != nullptr) {
			inputs.visibility->appendSeenEdges(playFramePoint(lower - reach), glm::dvec2(upper - lower + 2.0F * reach), ground.seenEdges);
		}

		// Each area as eroded on its own when its def loaded, put where the item stands: only the world is subtracted here.
		for (const assets::StandingRegion& area : outlines.erodedAreas) {
			assets::StandingRegion region = assets::standingRegion(
				area, obstacles, &ground, assets::GroundReading::Explored, assets::kLargestColonistRadiusMeters, turnRadians
			);
			for (geometry::RegionPolygon& piece : region.pieces) {
				// Cut at the seen edge, a piece lies all on seen ground or all off it.
				if (inputs.visibility == nullptr || inputs.visibility->isSeen(playFramePoint(assets::pointInside(piece)))) {
					verdict.standing.pieces.push_back(std::move(piece));
				}
			}
		}
		if (!verdict.standing.empty()) {
			return verdict;
		}
		verdict.use = UseState::Blocked;
		if (verdict.reachesUnexplored) {
			const bool roomIfExplored = std::ranges::any_of(outlines.erodedAreas, [&](const assets::StandingRegion& area) {
				return !assets::standingRegion(area, obstacles, &ground, assets::GroundReading::Whole, assets::kLargestColonistRadiusMeters, turnRadians)
							.empty();
			});
			verdict.use = roomIfExplored ? UseState::Unexplored : UseState::Blocked;
		}
		return verdict;
	}

	std::optional<glm::vec2>
	standPointIn(const NavigationSystem& navigation, const assets::StandingRegion& region, glm::vec2 from, geometry::nav::ComponentLabel label) {
		std::optional<glm::vec2> best;
		float					 bestDistance = 0.0F;
		for (const geometry::RegionPolygon& piece : region.pieces) {
			if (label != geometry::nav::kNoComponent && navigation.componentAt(assets::pointInside(piece)) != label) {
				continue;
			}
			const glm::vec2 point = assets::nearestPointIn(piece, from, NavigationSystem::kStandMarginMeters);
			const glm::vec2 offset = point - from;
			const float		distance = offset.x * offset.x + offset.y * offset.y;
			if (!best.has_value() || distance < bestDistance) {
				best = point;
				bestDistance = distance;
			}
		}
		return best;
	}

	std::optional<world::WorldPoint> routeEndAt(const NavigationSystem& navigation, const PlacedItemIndex::Entry* usedItem, world::WorldPoint from,
												geometry::nav::ComponentLabel his, float radius, world::WorldPoint target) {
		if (usedItem != nullptr) {
			// A standing region is in the play frame until placed items hold points (world coordinates step 5).
			const std::optional<glm::vec2> stand =
				his != geometry::nav::kNoComponent ? standPointIn(navigation, usedItem->standing, playFrameMeters(from), his) : std::nullopt;
			return stand.has_value() ? std::optional<world::WorldPoint>(playFramePoint(*stand)) : std::nullopt;
		}
		if (his == geometry::nav::kNoComponent) {
			return std::nullopt;
		}
		// Ground labelled for another component is no known way; with no label it may still be stood beside.
		const geometry::nav::ComponentLabel label = navigation.componentAt(target);
		if ((label != geometry::nav::kNoComponent && label != his) || !navigation.isOnMesh(target)) {
			return std::nullopt;
		}
		const std::optional<world::WorldPoint> stand = navigation.standPointsBeside(target, from, radius).nearest();
		return stand.has_value() && navigation.componentAt(*stand) == his ? stand : std::nullopt;
	}

} // namespace ecs
