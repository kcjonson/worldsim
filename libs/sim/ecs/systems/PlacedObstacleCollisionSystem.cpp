#include "PlacedObstacleCollisionSystem.h"

#include "FarAnimalSystem.h"
#include "NavigationSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>

#include <nav/NavInputBuilder.h>
#include <nav/PlacedObstacle.h>

#include <core/Vec2i64.h>

#include <cedar/utils/Log.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace ecs {

namespace {

	// The least step outward while looking for a landing, a few of which clear the 0.87 mm that rounding to a place can move it.
	constexpr double kLandingStepMeters = 0.00025;
	constexpr int	 kLandingStepsMax	= 16;
	// Millimetres each side of the boundary point the fallback grid searches.
	constexpr int kLandingGridHalfSize = 4;
	// Nearer the outline than this, which side of it a place is on is the doubles' rounding.
	constexpr double kOnOutlineMeters = 1e-6;

	// A corner of the ring and the centre can each be rounded this far or less.
	constexpr float kReachSlackMeters = 0.002F;

	struct NearestOnOutline {
		glm::dvec2 point{0.0};
		double	   meters = std::numeric_limits<double>::max();
	};

	// Ties go to the first edge in ring order.
	NearestOnOutline nearestOnOutline(const glm::dvec2& center, std::span<const glm::dvec2> outline) {
		NearestOnOutline nearest;
		for (std::size_t i = 0; i < outline.size(); ++i) {
			const glm::dvec2 from	 = outline[i];
			const glm::dvec2 along	 = outline[(i + 1) % outline.size()] - from;
			const double	 length2 = glm::dot(along, along);
			const double	 share	 = length2 > 0.0 ? std::clamp(glm::dot(center - from, along) / length2, 0.0, 1.0) : 0.0;
			const glm::dvec2 point	 = from + along * share;
			const double	 meters	 = glm::distance(center, point);
			if (meters < nearest.meters) {
				nearest = {point, meters};
			}
		}
		return nearest;
	}

	bool isInside(const glm::dvec2& point, std::span<const glm::dvec2> outline) {
		bool inside = false;
		for (std::size_t i = 0; i < outline.size(); ++i) {
			const glm::dvec2 from = outline[i];
			const glm::dvec2 to	  = outline[(i + 1) % outline.size()];
			if ((from.y > point.y) != (to.y > point.y) && point.x < from.x + (to.x - from.x) * (point.y - from.y) / (to.y - from.y)) {
				inside = !inside;
			}
		}
		return inside;
	}

} // namespace

std::optional<world::WorldPoint>
landOutside(const world::Frame& frame, const glm::dvec2& boundary, const glm::dvec2& outward, std::span<const glm::dvec2> outline) {
	const auto isClear = [&](world::WorldPoint landing) {
		const glm::dvec2 stands = frame.metersExact(landing);
		return !isInside(stands, outline) && nearestOnOutline(stands, outline).meters > kOnOutlineMeters;
	};

	for (int index = 0; index <= kLandingStepsMax; ++index) {
		const world::WorldPoint landing = frame.point(boundary + outward * (kLandingStepMeters * static_cast<double>(index)));
		if (isClear(landing)) {
			return landing;
		}
	}

	// The walk can miss in a slot a few mm wide (out of a corner at its bottom every rounded step lands
	// on a wall). The grid's nearest outside point need not be in the same pocket of a concave shape.
	std::optional<world::WorldPoint> closest;
	double							 closestDistance = std::numeric_limits<double>::max();
	for (int across = -kLandingGridHalfSize; across <= kLandingGridHalfSize; ++across) {
		for (int down = -kLandingGridHalfSize; down <= kLandingGridHalfSize; ++down) {
			const glm::dvec2		offset	 = glm::dvec2{across, down} / static_cast<double>(geometry::kMillimetersPerMeter);
			const world::WorldPoint landing	 = frame.point(boundary + offset);
			const double			distance = glm::length(offset);
			if (distance < closestDistance && isClear(landing)) {
				closestDistance = distance;
				closest			= landing;
			}
		}
	}
	// Nothing outside in reach: better the mover stays put than lands inside; the forward snap owns it.
	return closest;
}

std::optional<world::WorldPoint> resolveCenterAgainstOutline(const world::Frame& frame, world::WorldPoint center, const world::PointRing& outline) {
	std::vector<glm::dvec2> corners;
	corners.reserve(outline.size());
	for (const world::WorldPoint& corner : outline) {
		corners.push_back(frame.metersExact(corner));
	}
	const glm::dvec2 from = frame.metersExact(center);
	if (corners.size() < 3 || !isInside(from, corners)) {
		return std::nullopt;
	}
	const NearestOnOutline nearest = nearestOnOutline(from, corners);
	if (nearest.meters <= kOnOutlineMeters) {
		return std::nullopt;
	}
	return landOutside(frame, nearest.point, (nearest.point - from) / nearest.meters, corners);
}

void PlacedObstacleCollisionSystem::update(float /*deltaTime*/) {
	if (placement == nullptr || detail == nullptr) {
		return; // not wired (e.g. headless tests, early init): nothing to collide with
	}

	const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	// Any placed entity whose padded collider can reach the agent has its position this close.
	const float queryMeters = nav::placedObstacleReachMeters(registry);

	struct Obstacle {
		world::WorldPoint			  point; // where `entity` stands
		const assets::PlacedEntity*	  entity	= nullptr;
		const assets::CollisionShape* collision = nullptr;
		glm::vec2					  position{0.0F, 0.0F}; // the entity's, in the frame at the agent
		EntityID					  owner		= kInvalidEntity; // the ECS entity, for one of the collider entity index's
		std::uint32_t				  ring		= 0;			  // which of its colliders
	};
	std::vector<Obstacle>							 obstacles;		   // reused per agent
	std::vector<const ColliderEntityIndex::Entry*> colliderEntities; // reused per agent

	// This collider's own reach, not the largest any def has: most of what the query finds is trees
	// whose trunk is nowhere near the agent. The slack covers their rounding to places.
	const auto near = [](const assets::PlacedEntity& placed, glm::vec2 position, const assets::CollisionShape& collision, glm::vec2 center) {
		const float		reach  = nav::placedObstacleLocalReachMeters(collision) * std::abs(placed.scale) + kReachSlackMeters;
		const glm::vec2 offset = center - position;
		return glm::dot(offset, offset) <= reach * reach;
	};
	const auto collisionNear = [&registry, &near](const assets::PlacedEntity& placed, glm::vec2 position, glm::vec2 center) -> const assets::CollisionShape* {
		const assets::AssetDefinition* def = registry.getDefinition(placed.defName);
		if (def == nullptr) {
			return nullptr;
		}
		const assets::CollisionShape& collision = def->collisionFor(placed.traits.ageClass);
		return collision.blocks() && near(placed, position, collision, center) ? &collision : nullptr;
	};

	// Two relaxation iterations so an agent wedged between two adjacent obstacles
	// settles against both (iteration 1 clears the deepest, iteration 2 re-projects
	// the moved position against the other). Same pattern as WallCollisionSystem.
	// One clear of them all in the first is clear in the second.
	std::vector<EntityID> pushed; // in the view's order
	for (int iteration = 0; iteration < 2; ++iteration) {
		auto next = pushed.cbegin();
		// AgentRadius only picks out agents; the push is the centre's.
		for (auto [entity, location, agentRadius] : world->view<Location, AgentRadius>()) {
			if (iteration > 0) {
				if (next == pushed.cend()) {
					break;
				}
				if (entity != *next) {
					continue;
				}
				++next;
			}
			if (isFarAnimal(*world, entity)) {
				continue;
			}
			const MoverTimer timer = world->moverTimer(entity);
			if (detail->snapHolds(entity)) {
				continue;
			}
			const world::Frame		frame = world::Frame::at(location.point);
			const glm::vec2			center = frame.meters(location.point);

			// --- Gather the nearby obstacles: every placed one whose position is within the padded collision reach ---
			obstacles.clear();
			for (const assets::PlacementExecutor::PlacedHit& hit : placement->placedNear(location.point, queryMeters)) {
				const assets::PlacedEntity&	  placed	= *hit.entity;
				const glm::vec2				  position	= frame.meters(hit.point);
				const assets::CollisionShape* collision = collisionNear(placed, position, center);
				if (collision == nullptr || !detail->placedObstacleInNavMesh(hit.point, placed)) {
					continue;
				}
				if (registry.maxCollisionReachMeters() == 0.0F && !warnedZeroReach) {
					warnedZeroReach = true;
					LOG_WARNING(Engine, "[PlacedObstacleCollision] %s blocks but no collider reach is recorded: colliders off their position are not pushed against",
								placed.defName.c_str());
				}
				obstacles.push_back({hit.point, &placed, collision, position});
			}

			colliderEntities.clear();
			detail->colliderEntities().queryNear(location.point, queryMeters, colliderEntities);
			for (const ColliderEntityIndex::Entry* entry : colliderEntities) {
				const assets::AssetDefinition* def = registry.getDefinition(entry->placed.defName);
				if (def == nullptr || !detail->placedObstacleInNavMesh(entry->entity)) {
					continue;
				}
				const std::span<const assets::CollisionShape> colliders = nav::placedObstacleColliders(*def, entry->placed.traits.ageClass);
				const glm::vec2								  position	= frame.meters(entry->point);
				for (std::uint32_t ring = 0; ring < colliders.size(); ++ring) {
					if (near(entry->placed, position, colliders[ring], center)) {
						obstacles.push_back({entry->point, &entry->placed, &colliders[ring], position, entry->entity, ring});
					}
				}
			}

			if (obstacles.empty()) {
				continue;
			}

			// Deterministic ordering: resolve in a fixed (position x, then y in the frame, then def, then
			// entity) order so the accumulated push-out is independent of the placed index's cell and chunk layout.
			std::sort(obstacles.begin(), obstacles.end(), [](const Obstacle& left, const Obstacle& right) {
				if (left.position.x != right.position.x) {
					return left.position.x < right.position.x;
				}
				if (left.position.y != right.position.y) {
					return left.position.y < right.position.y;
				}
				if (left.entity->defName != right.entity->defName) {
					return left.entity->defName < right.entity->defName;
				}
				if (left.owner != right.owner) {
					return left.owner < right.owner;
				}
				return left.ring < right.ring;
			});

			world::WorldPoint pushedTo = location.point;
			for (const Obstacle& obstacle : obstacles) {
				const world::PointRing outline = nav::placedObstacleRing(obstacle.point, *obstacle.entity, *obstacle.collision);
				if (const std::optional<world::WorldPoint> corrected = resolveCenterAgainstOutline(frame, pushedTo, outline)) {
					pushedTo = *corrected;
				}
			}

			if (pushedTo != location.point) {
				setPosition(*world, entity, pushedTo);
				if (iteration == 0) {
					pushed.push_back(entity);
				}
			}
		}
	}
}

} // namespace ecs
