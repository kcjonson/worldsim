#pragma once

// How a creature's facing sprite is drawn for its pose (ecs::creaturePose), for what must agree with
// DynamicEntityRenderSystem about a creature that is not walking: the click hit-test, the selection outline, and a
// marker over its head.

#include <assets/AssetRegistry.h>
#include <assets/MotionDef.h>
#include <assets/MotionEval.h>
#include <assets/placement/InstanceTransform.h>
#include <ecs/CreaturePose.h>
#include <ecs/World.h>
#include <ecs/components/FacingDirection.h>

#include <glm/mat2x2.hpp>
#include <glm/matrix.hpp>
#include <glm/vec2.hpp>

#include <string>
#include <string_view>

namespace worldview {

	struct PosedSprite {
		/// The def it draws: the base name plus its facing's suffix, the pose's facing first.
		std::string defName;
		ecs::CreaturePose pose;
		/// The def's motion, null for none.
		const assets::MotionDef* motion = nullptr;
		/// What its pose's clip does to the whole body (laid down to sleep); identity with no such clip.
		assets::PartTransform body;

		/// A point of the template drawn with the sprite at `position`, raised by the pose's lift.
		[[nodiscard]] glm::vec2 toWorld(glm::vec2 position, float scale, glm::vec2 local) const {
			return assets::InstanceTransform(position - glm::vec2{0.0F, pose.lift}, pose.rotation, scale).toWorld(body.apply(local));
		}
		/// The point of the template drawn at `drawn`, with the sprite at `position`.
		[[nodiscard]] glm::vec2 toLocal(glm::vec2 position, float scale, glm::vec2 drawn) const {
			return glm::inverse(body.linear) * (assets::InstanceTransform(position - glm::vec2{0.0F, pose.lift}, pose.rotation, scale).toLocal(drawn) - body.translate);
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
