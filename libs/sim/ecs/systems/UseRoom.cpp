#include "UseRoom.h"

#include "NavigationSystem.h"
#include "PlayerVisibilitySystem.h"

#include <nav/NavCoords.h>

#include <glm/common.hpp>

#include <algorithm>

namespace ecs {

	namespace {
		using MillimeterEdge = std::pair<geometry::Vec2i64, geometry::Vec2i64>;

		// Sheet millimetres (the nav mesh's and sight's) as millimetres in `frame`.
		struct FrameMillimeters {
			geometry::Vec2i64 anchor;
			std::int64_t	  period = 0;

			explicit FrameMillimeters(const world::Frame& frame) {
				const world::WorldPoint corner = frame.point(glm::dvec2(0.0));
				anchor = nav::sheetMillimeters(corner);
				period = nav::sheetPeriodMillimeters(corner.sheet());
			}
			[[nodiscard]] geometry::Vec2i64 of(geometry::Vec2i64 sheet) const { return geometry::relative(sheet, anchor, period); }
			void							 shift(std::vector<geometry::Ring>& rings) const {
				for (geometry::Ring& ring : rings) {
					for (geometry::Vec2i64& vertex : ring) {
						vertex = of(vertex);
					}
				}
			}
			void shift(std::vector<MillimeterEdge>& edges) const {
				for (MillimeterEdge& edge : edges) {
					edge = {of(edge.first), of(edge.second)};
				}
			}
		};

		std::vector<world::WorldPoint> pointsOf(const world::Frame& frame, const std::vector<glm::vec2>& meters) {
			std::vector<world::WorldPoint> points;
			points.reserve(meters.size());
			for (const glm::vec2 point : meters) {
				points.push_back(frame.point(point));
			}
			return points;
		}
	} // namespace

	UseVerdict judgeUse(const UseInputs& inputs, const ItemOutlines& outlines, const world::Frame& frame, world::WorldPoint position, float turnRadians) {
		UseVerdict verdict;
		if (outlines.useAreas.empty()) {
			return verdict;
		}
		const glm::vec2		   at = frame.meters(position);
		glm::vec2			   lower = at;
		glm::vec2			   upper = at;
		std::vector<glm::vec2> seeds{at};
		for (const std::vector<assets::AreaPolygon>& area : outlines.useAreas) {
			for (const assets::AreaPolygon& polygon : area) {
				for (const glm::vec2 point : polygon.outer) {
					lower = glm::min(lower, point);
					upper = glm::max(upper, point);
				}
				seeds.insert(seeds.end(), polygon.outer.begin(), polygon.outer.end());
				verdict.reachesUnexplored =
					verdict.reachesUnexplored || (inputs.visibility != nullptr && !inputs.visibility->covers(pointsOf(frame, polygon.outer)));
			}
		}
		const glm::vec2			reach{assets::kLargestColonistRadiusMeters, assets::kLargestColonistRadiusMeters};
		const world::WorldPoint low = frame.point(lower - reach);
		const world::WorldPoint high = frame.point(upper + reach);

		// The item's own body always, whether or not the mesh has it yet; a pending target, or an installed item whose
		// rings haven't reached the mesh, from the index, read into this frame.
		std::vector<std::vector<glm::vec2>> obstacles = inputs.extraObstacles;
		obstacles.insert(obstacles.end(), outlines.collider.begin(), outlines.collider.end());
		std::vector<const PlacedItemIndex::Entry*> near;
		inputs.items.query(low, high, near);
		for (const PlacedItemIndex::Entry* other : near) {
			const bool itself = other->entity != kInvalidEntity && (other->entity == inputs.self || other->entity == inputs.ignore);
			const bool unmeshed = other->pending || (other->entity != kInvalidEntity && !inputs.navigation.placedObstacleInNavMesh(other->entity));
			if (!itself && unmeshed) {
				for (const std::vector<glm::vec2>& ring : other->world.collider) {
					std::vector<glm::vec2>& moved = obstacles.emplace_back();
					moved.reserve(ring.size());
					for (const glm::vec2 vertex : ring) {
						moved.push_back(frame.meters(other->frame.point(vertex)));
					}
				}
			}
		}

		const std::vector<EntityID>	 openUnder{inputs.self, inputs.ignore};
		NavigationSystem::GroundNear meshed = inputs.navigation.groundNear(low, high, pointsOf(frame, seeds), openUnder);
		const FrameMillimeters		 inFrame{frame};
		inFrame.shift(meshed.open);
		inFrame.shift(meshed.blocked);
		inFrame.shift(meshed.blockedEdges);
		inFrame.shift(meshed.meshEdges);
		verdict.reachesUnexplored = verdict.reachesUnexplored || meshed.reachesUnmeshed;
		assets::OpenGround ground{
			.faces = std::move(meshed.open), .blocked = std::move(meshed.blocked), .edges = std::move(meshed.blockedEdges), .meshEdges = std::move(meshed.meshEdges)
		};
		if (inputs.visibility != nullptr) {
			inputs.visibility->appendSeenEdges(low, glm::dvec2(upper - lower + 2.0F * reach), ground.seenEdges);
			inFrame.shift(ground.seenEdges);
		}

		// Each area as eroded on its own when its def loaded, put where the item stands: only the world is subtracted here.
		for (const assets::StandingRegion& area : outlines.erodedAreas) {
			assets::StandingRegion region = assets::standingRegion(
				area, obstacles, &ground, assets::GroundReading::Explored, assets::kLargestColonistRadiusMeters, turnRadians
			);
			for (geometry::RegionPolygon& piece : region.pieces) {
				// Cut at the seen edge, a piece lies all on seen ground or all off it.
				if (inputs.visibility == nullptr || inputs.visibility->isSeen(frame.point(assets::pointInside(piece)))) {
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

	std::optional<world::WorldPoint> standPointIn(const NavigationSystem& navigation, const world::Frame& frame, const assets::StandingRegion& region,
												  world::WorldPoint from, geometry::nav::ComponentLabel label) {
		const glm::vec2			 fromMeters = frame.meters(from);
		std::optional<glm::vec2> best;
		float					 bestDistance = 0.0F;
		for (const geometry::RegionPolygon& piece : region.pieces) {
			if (label != geometry::nav::kNoComponent && navigation.componentAt(frame.point(assets::pointInside(piece))) != label) {
				continue;
			}
			const glm::vec2 point = assets::nearestPointIn(piece, fromMeters, NavigationSystem::kStandMarginMeters);
			const glm::vec2 offset = point - fromMeters;
			const float		distance = offset.x * offset.x + offset.y * offset.y;
			if (!best.has_value() || distance < bestDistance) {
				best = point;
				bestDistance = distance;
			}
		}
		return best.has_value() ? std::optional<world::WorldPoint>(frame.point(*best)) : std::nullopt;
	}

	std::optional<world::WorldPoint> routeEndAt(const NavigationSystem& navigation, const PlacedItemIndex::Entry* usedItem, world::WorldPoint from,
												geometry::nav::ComponentLabel his, float radius, world::WorldPoint target) {
		if (usedItem != nullptr) {
			return his != geometry::nav::kNoComponent ? standPointIn(navigation, usedItem->frame, usedItem->standing, from, his) : std::nullopt;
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
