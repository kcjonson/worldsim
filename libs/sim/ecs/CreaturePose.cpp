#include "CreaturePose.h"

#include "World.h"
#include "components/Action.h"
#include "components/Location.h"
#include "components/Task.h"
#include "systems/PlacedItemSystem.h"

#include <assets/AssetRegistry.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>

namespace ecs {

	namespace {

		/// Closer than this to what it works on, a creature has no direction to it.
		constexpr float kFacingMinimumMeters = 0.01F;
		/// A hand rests this far short of its surface's far edge.
		constexpr float kHandEdgeMarginMeters = 0.05F;

		glm::vec2 turned(glm::vec2 point, float radians) {
			const float cosine = std::cos(radians);
			const float sine = std::sin(radians);
			return {point.x * cosine - point.y * sine, point.x * sine + point.y * cosine};
		}

		/// How far from `from` along `direction` (unit) the ray last crosses `outline`; none when it never does.
		std::optional<float> farEdgeAlong(const std::vector<glm::vec2>& outline, glm::vec2 from, glm::vec2 direction) {
			std::optional<float> furthest;
			for (size_t i = 0; i < outline.size(); ++i) {
				const glm::vec2 start = outline[i] - from;
				const glm::vec2 edge = outline[(i + 1) % outline.size()] - outline[i];
				const float		cross = direction.x * edge.y - direction.y * edge.x;
				if (std::abs(cross) < 1e-6F) {
					continue;
				}
				const float along = (start.x * edge.y - start.y * edge.x) / cross;
				const float onEdge = (start.x * direction.y - start.y * direction.x) / cross;
				if (along > 0.0F && onEdge >= 0.0F && onEdge <= 1.0F) {
					furthest = std::max(furthest.value_or(along), along);
				}
			}
			return furthest;
		}

		/// The pose of `entity` at what its chain's step is on, playing `motion` unless the item there names its own.
		[[nodiscard]] CreaturePose poseAtTarget(const World& world, EntityID entity, const Task& task, std::string_view motion) {
			CreaturePose pose{.motion = motion};

			const ChainTarget&		target = task.chain.stepTarget;
			const ChainTarget::Kind kind = target.kind();
			if (kind != ChainTarget::Kind::Thing && kind != ChainTarget::Kind::Entity) {
				return pose;
			}
			const auto*		location = world.getComponent<Location>(entity);
			const glm::vec2 toTarget = location != nullptr ? world::offset(location->point, target.position) : glm::vec2{0.0F};
			const bool		apart = glm::length(toTarget) > kFacingMinimumMeters;
			// He faces what he works on, whichever way he walked up to it.
			if (!pose.motion.empty() && apart) {
				pose.turnRadians = turnToward(toTarget);
			}

			// The item installed there says what it is: a goal's target (a craft at its station) names what the goal is
			// for, which need not be the item.
			const auto*					  items = world.tryGetSystem<PlacedItemSystem>();
			const PlacedItemIndex::Entry* item = items != nullptr ? items->items().installedAt(target.position) : nullptr;
			if (item == nullptr) {
				return pose;
			}
			const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
			const uint32_t				   defNameId = registry.getDefNameId(item->defName);
			const assets::AssetDefinition* def = registry.getDefinitionById(defNameId);
			if (def == nullptr || !def->usePose.has_value()) {
				return pose;
			}
			const assets::UsePose& use = *def->usePose;
			pose.motion = use.motion;
			if (use.point.has_value()) {
				pose.point = item->position + turned(*use.point, item->turnRadians);
			}
			if (use.facingRadians.has_value()) {
				pose.turnRadians = item->turnRadians + *use.facingRadians;
			} else if (apart) {
				pose.turnRadians = turnToward(toTarget);
			}
			if (use.restTopMeters.has_value()) {
				pose.restsOn = CreaturePose::RestsOn{
					.defNameId = defNameId,
					.position = item->position,
					.turnRadians = item->turnRadians,
					.topMeters = *use.restTopMeters,
					.cover = use.cover.has_value() ? &*use.cover : nullptr,
				};
			}
			if (use.hands.has_value()) {
				pose.handSurfaceMeters = use.hands->topMeters;
				pose.handForwardMeters = kHandReachMeters;
				if (pose.turnRadians.has_value() && location != nullptr) {
					// In the item's frame: where he stands, and the way he faces.
					const glm::vec2 standing = turned(world::offset(item->position, pose.point.value_or(location->point)), -item->turnRadians);
					const glm::vec2 ahead = turned({0.0F, 1.0F}, *pose.turnRadians - item->turnRadians);
					pose.handForwardMeters = handForwardMeters(use.hands->outline, standing, ahead);
				}
			}
			return pose;
		}

	} // namespace

	float turnToward(glm::vec2 direction) {
		return std::atan2(-direction.x, direction.y);
	}

	float handForwardMeters(const std::vector<glm::vec2>& outline, glm::vec2 standing, glm::vec2 ahead) {
		const std::optional<float> edge = farEdgeAlong(outline, standing, ahead);
		return edge.has_value() ? std::clamp(*edge - kHandEdgeMarginMeters, 0.0F, kHandReachMeters) : kHandReachMeters;
	}

	CreaturePose creaturePose(const World& world, EntityID entity) {
		const auto* action = world.getComponent<Action>(entity);
		const auto* task = world.getComponent<Task>(entity);
		if (action == nullptr || !action->isActive() || task == nullptr || task->state != TaskState::Arrived) {
			return {};
		}
		if (const WorkedStrip* till = action->workedStrip()) {
			CreaturePose pose;
			if (till->isAtStart && !action->values->motion.empty()) {
				pose.motion = action->values->motion;
				pose.turnRadians = turnToward(till->ahead);
			}
			return pose;
		}
		return poseAtTarget(world, entity, *task, action->values->motion);
	}

	CreaturePose poseToSleepIn(const World& world, EntityID entity) {
		const auto* task = world.getComponent<Task>(entity);
		return task != nullptr ? poseAtTarget(world, entity, *task, {}) : CreaturePose{};
	}

} // namespace ecs
