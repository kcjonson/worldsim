#pragma once

// How a creature's facing sprite is drawn for its pose (ecs::creaturePose), for what must agree with
// DynamicEntityRenderSystem about a creature that is not walking: the click hit-test, the selection outline, and a
// marker over its head.

#include <assets/AssetRegistry.h>
#include <assets/ViewConfig.h>
#include <assets/MotionDef.h>
#include <assets/MotionEval.h>
#include <assets/TurnQuanta.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/WorldDepthSort.h>
#include <ecs/CreaturePose.h>
#include <ecs/World.h>
#include <ecs/components/FacingDirection.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/mat2x2.hpp>
#include <glm/matrix.hpp>
#include <glm/vec2.hpp>

#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace worldview {

	/// Metres up the screen a pose's resting height (a mattress top) is drawn: by the view's heightRatio, as a
	/// furniture part's height is.
	[[nodiscard]] inline float poseRise(const ecs::CreaturePose& pose) {
		return pose.height * assets::GameViewConfig::Get().config().heightRatio;
	}

	/// The depth key of a creature resting on an item (lying on a mattress), with positions measured from `origin`:
	/// just in front of the item's front-most depth strip at any turn, since of two solids one above the other the
	/// higher is nearer the viewer. None when it rests on nothing, or the item has no layout.
	[[nodiscard]] inline std::optional<float> restingDrawKey(const ecs::CreaturePose& pose, const world::WorldPoint& origin) {
		if (!pose.restsOn.has_value()) {
			return std::nullopt;
		}
		assets::AssetRegistry&		   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinitionById(pose.restsOn->defNameId);
		if (def == nullptr) {
			return std::nullopt;
		}
		const assets::ItemLayout* layout = registry.stripLayout(registry.templateId(def->defName, {}), assets::turnQuantaFromRadians(pose.restsOn->turnRadians));
		if (layout == nullptr || layout->layout.strips.empty()) {
			return std::nullopt;
		}
		// Strips ascend by anchor, so the last is the front-most.
		const float front = assets::computeAnchorY(world::offset(origin, pose.restsOn->position).y, layout->layout.strips.back().anchorLocalY, 1.0F);
		return std::nextafter(front, std::numeric_limits<float>::infinity());
	}

	struct PosedSprite {
		/// The def it draws: the base name plus its facing's suffix, the pose's facing first.
		std::string defName;
		ecs::CreaturePose pose;
		/// The def's motion, null for none.
		const assets::MotionDef* motion = nullptr;
		/// What its pose's clip does to the whole body (laid down to sleep); identity with no such clip.
		assets::PartTransform body;

		/// Where the sprite's pivot is drawn with the creature at `position` on the ground.
		[[nodiscard]] glm::vec2 pivotAt(glm::vec2 position) const { return position - glm::vec2{0.0F, poseRise(pose)}; }
		/// A point of the template drawn with the creature at `position`.
		[[nodiscard]] glm::vec2 toWorld(glm::vec2 position, float scale, glm::vec2 local) const {
			return assets::InstanceTransform(pivotAt(position), pose.rotation, scale).toWorld(body.apply(local));
		}
		/// The point of the template drawn at `drawn`, with the creature at `position`.
		[[nodiscard]] glm::vec2 toLocal(glm::vec2 position, float scale, glm::vec2 drawn) const {
			return glm::inverse(body.linear) * (assets::InstanceTransform(pivotAt(position), pose.rotation, scale).toLocal(drawn) - body.translate);
		}
	};

	[[nodiscard]] inline PosedSprite posedSprite(const ecs::World& world, ecs::EntityID entity, const std::string& baseDefName) {
		PosedSprite		 sprite{.defName = baseDefName, .pose = ecs::creaturePose(world, entity)};
		std::string_view side;
		if (const auto* facing = world.getComponent<ecs::FacingDirection>(entity)) {
			side = ecs::directionSuffix(sprite.pose.facing.value_or(facing->direction));
			sprite.defName += side;
		}
		sprite.motion = assets::AssetRegistry::Get().getMotion(sprite.defName);
		if (sprite.motion != nullptr && !sprite.pose.motion.empty()) {
			if (const assets::MotionClip* clip = sprite.motion->findClip(sprite.pose.motion, side)) {
				sprite.body = assets::evaluateBody(*clip, 0.0F);
			}
		}
		return sprite;
	}

} // namespace worldview
